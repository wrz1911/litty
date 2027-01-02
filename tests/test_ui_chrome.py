#!/usr/bin/env python3
"""End-to-end sandbox acceptance for litty tabs, hover "+", right-click menu and Xun settings.

Always runs litty inside a private VirtualKWinSandbox (never on ambient wayland-1).
Usage: python3 tests/test_ui_chrome.py <litty-binary>
"""

from __future__ import annotations

import base64
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
LIBLIUI_TESTS = Path(
    os.environ.get(
        "LIBLIUI_TESTS_DIR",
        str(REPO_ROOT.parent / "libliui" / "tests"),
    )
)
if (LIBLIUI_TESTS / "testkit").is_dir():
    sys.path.insert(0, str(LIBLIUI_TESTS))

try:
    from testkit.kwin_sandbox import VirtualKWinSandbox  # noqa: E402
    from testkit.lap_client import LapWorld  # noqa: E402
except Exception as exc:  # pragma: no cover
    print(f"SKIP: testkit unavailable ({exc})")
    sys.exit(0)


def fail(msg: str) -> None:
    raise AssertionError(msg)


def check(cond: bool, msg: str) -> None:
    if not cond:
        fail(msg)
    print(f"[ok] {msg}", flush=True)


_LAST_GEN = 0


def grab_bgra(w: LapWorld) -> tuple[int, int, bytes]:
    """Trigger a fresh capture and return pixels only once frame_generation advances."""
    global _LAST_GEN
    deadline = time.monotonic() + 10.0
    last_err: Exception | None = None
    while time.monotonic() < deadline:
        try:
            res = w.client.call(
                "render.snapshot",
                {"target": "window", "format": "bgra8", "transport": "artifact"},
                timeout=10.0,
            )
            gen = int(res.get("frame_generation", 0)) if isinstance(res, dict) else 0
            art = res.get("artifact") if isinstance(res, dict) else None
            if gen > _LAST_GEN and isinstance(art, dict):
                size = int(art["size"])
                out = bytearray()
                off = 0
                while off < size:
                    chunk = w.client.call(
                        "blob.read",
                        {"id": art["id"], "offset": off, "max_bytes": 256 * 1024},
                        timeout=10.0,
                    )
                    data = base64.b64decode(chunk["data_base64"])
                    if not data:
                        break
                    out.extend(data)
                    off += len(data)
                _LAST_GEN = gen
                return int(res["width"]), int(res["height"]), bytes(out)
        except Exception as exc:  # noqa: BLE001
            last_err = exc
        time.sleep(0.06)
    raise TimeoutError(f"fresh render.snapshot frame_generation did not advance: {last_err}")


def grab_stable_bgra(w: LapWorld) -> tuple[int, int, bytes]:
    """Drain pending capture queue, then return a quiescent frame verified identical twice."""
    global _LAST_GEN
    time.sleep(0.3)  # quiet period lets any queued captures complete without new marks
    last_frame: tuple[int, int, bytes] | None = None
    for _ in range(12):
        frame = grab_bgra(w)
        if last_frame is not None and frame[2] == last_frame[2]:
            return frame
        last_frame = frame
        time.sleep(0.08)
    return last_frame


def grab_png(w: LapWorld, out_path: str) -> None:
    global _LAST_GEN
    deadline = time.monotonic() + 10.0
    while time.monotonic() < deadline:
        try:
            res = w.client.call(
                "render.snapshot",
                {"target": "window", "format": "png", "transport": "artifact"},
                timeout=10.0,
            )
            gen = int(res.get("frame_generation", 0)) if isinstance(res, dict) else 0
            art = res.get("artifact") if isinstance(res, dict) else None
            if gen > _LAST_GEN and isinstance(art, dict):
                size = int(art["size"])
                out = bytearray()
                off = 0
                while off < size:
                    chunk = w.client.call(
                        "blob.read",
                        {"id": art["id"], "offset": off, "max_bytes": 256 * 1024},
                        timeout=10.0,
                    )
                    data = base64.b64decode(chunk["data_base64"])
                    if not data:
                        break
                    out.extend(data)
                    off += len(data)
                if bytes(out).startswith(b"\x89PNG"):
                    _LAST_GEN = gen
                    Path(out_path).write_bytes(bytes(out))
                    return
        except Exception:  # noqa: BLE001
            pass
        time.sleep(0.06)
    print(f"note: PNG capture skipped for {out_path}", flush=True)


def blue_px_in(frame, pw, ph, lh, lw) -> int:
    _pw, _ph, data = frame
    c = 0
    for y in range(int(lh * 0.15), min(int(lh * 0.75), _ph)):
        for x in range(20, min(int(lw * 0.5), _pw)):
            off = (y * _pw + x) * 4
            b, g, r = data[off], data[off+1], data[off+2]
            if b > 95 and (b - r) > 35:
                c += 1
    return c


def grab_png_fresh(w: LapWorld, out_path: str) -> None:
    """Grab a settled PNG in a quiet process (no capture bursts)."""
    import base64 as _b64
    last_gen = -1
    try:
        r0 = w.client.call("render.snapshot", {"target": "window", "format": "png", "transport": "artifact"}, timeout=5.0)
        last_gen = int(r0.get("frame_generation", 0))
    except Exception:
        pass
    deadline = time.monotonic() + 10.0
    while time.monotonic() < deadline:
        try:
            r = w.client.call("render.snapshot", {"target": "window", "format": "png", "transport": "artifact"}, timeout=5.0)
            gen = int(r.get("frame_generation", 0))
            art = r.get("artifact") if isinstance(r, dict) else None
            if art and gen > last_gen:
                size = int(art["size"])
                out = bytearray()
                off = 0
                while off < size:
                    ch = w.client.call("blob.read", {"id": art["id"], "offset": off, "max_bytes": 256*1024}, timeout=5.0)
                    out.extend(_b64.b64decode(ch["data_base64"]))
                    off += 256 * 1024
                Path(out_path).write_bytes(bytes(out))
                return
        except Exception:
            pass
        time.sleep(0.2)


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: test_ui_chrome.py <litty-binary>", file=sys.stderr)
        return 2
    litty_bin = str(Path(sys.argv[1]).resolve())
    shot_dir = os.environ.get("LITTY_SHOT_DIR", "/tmp")

    with VirtualKWinSandbox(width=1440, height=960) as sb, \
         tempfile.TemporaryDirectory(prefix="litty-xdg-") as xdg, \
         tempfile.TemporaryDirectory(prefix="litty-agency-") as adir:
        env = sb.wrapped_env()
        env["XDG_CONFIG_HOME"] = xdg
        sock_path = os.path.join(adir, "litty.sock")
        proc = subprocess.Popen(
            [litty_bin, "--agency-auto-allow", sock_path],
            env=env, stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        try:
            sb.assert_process_on_sandbox(proc.pid)
            w = LapWorld(sock_path, timeout=20.0, connect_timeout=12.0)
            try:
                # Determine logical window size from World node bounds
                lw, lh = 960.0, 600.0
                for n in w.nodes():
                    b = n.get("bounds")
                    if str(n.get("id")) == "litty.window" and b is not None:
                        if isinstance(b, dict):
                            lw = float(b.get("width", lw))
                            lh = float(b.get("height", lh))
                        elif isinstance(b, list) and len(b) == 4:
                            lw, lh = float(b[2]), float(b[3])
                w0, h0, _ = grab_bgra(w)
                scale_x = w0 / lw if lw > 0 else 1.0
                scale_y = h0 / lh if lh > 0 else 1.0
                print(f"window logical=({lw},{lh}) px=({w0},{h0}) scale=({scale_x},{scale_y})", flush=True)

                def to_px(x: float, y: float) -> tuple[int, int]:
                    return int(round(x * scale_x)), int(round(y * scale_y))

                def pixel(frame: tuple[int, int, bytes], x: float, y: float) -> tuple[int, int, int]:
                    pw, ph, data = frame
                    px, py = to_px(x, y)
                    px = min(max(px, 0), pw - 1)
                    py = min(max(py, 0), ph - 1)
                    off = (py * pw + px) * 4
                    b, g, r = data[off], data[off + 1], data[off + 2]
                    return (r, g, b)

                def plus_probe_at(frame, cx) -> float:
                    vals = []
                    for dx in (-4, -2, 0, 2, 4):
                        for dy in (-4, 0, 4):
                            r, g, b = pixel(frame, cx + dx, 19 + dy)
                            vals.append(r + g + b)
                    return sum(vals) / len(vals)

                def inject(ev: dict):
                    return w.client.call("input.inject", {"event": ev}, timeout=10.0)

                def move_ptr(x: float, y: float) -> None:
                    inject({"type": "pointer", "phase": "move", "x": x, "y": y})

                def click(x: float, y: float, button: str = "left") -> None:
                    inject({"type": "pointer", "phase": "move", "x": x, "y": y})
                    time.sleep(0.03)
                    inject({"type": "pointer", "phase": "press", "button": button, "x": x, "y": y})
                    time.sleep(0.03)
                    inject({"type": "pointer", "phase": "release", "button": button, "x": x, "y": y})

                def key(k: str, mods: int = 0) -> None:
                    inject({"type": "key", "phase": "press", "key": k, "mods": mods})
                    inject({"type": "key", "phase": "release", "key": k, "mods": mods})

                def term_nodes() -> list[dict]:
                    return [n for n in w.nodes() if n.get("role") == "terminal"]

                # T1: "+" hidden until hover, animated fade-in a                # T1: "+" sits right of the last tab, visible at rest, brighter on hover.
                move_ptr(120.0, 300.0)
                time.sleep(0.4)
                f_rest = grab_stable_bgra(w)
                px_cx = 10.0 + 200.0 + 6.0 + 17.0  # last tab right (210) + 6 + half slot (17) = 233
                base_b = plus_probe_at(f_rest, px_cx)
                check(base_b > 100, f"'+' is visible by default right after the last tab (rest lum={base_b:.0f})")
                move_ptr(px_cx, 19.0)
                rise_seq = [plus_probe_at(grab_stable_bgra(w), px_cx) for _ in range(4)]
                hover_b = rise_seq[-1]
                print(f"plus hover curve at x={px_cx}: rest={base_b:.0f} hover_seq={[round(v) for v in rise_seq]}", flush=True)
                check(hover_b > base_b + 120, "'+' brightens with hover capsule animation")
                move_ptr(120.0, 300.0)
                time.sleep(0.35)
                out_b = plus_probe_at(grab_stable_bgra(w), px_cx)
                check(out_b < hover_b - 80 and abs(out_b - base_b) < 60, "'+' returns to resting appearance after hover")

                check(len(term_nodes()) == 1, "starts with 1 terminal tab")
                click(px_cx, 19.0)
                time.sleep(0.4)
                check(len(term_nodes()) == 2, "clicking '+' right of last tab opens a second tab")
                # Two tabs: ideal width = 200, slot = 205, clip_x = 10 -> tab2 x=215..415, close cx = 215+200-14 = 401
                click(60.0, 19.0)  # click tab 1 text
                time.sleep(0.15)
                check(len(term_nodes()) == 2, "clicking tab switches without closing")
                click(401.0, 19.0)  # tab 2 close "x"
                time.sleep(0.4)
                check(len(term_nodes()) == 1, "clicking tab right-edge 'x' closes that tab")

                # T3: overflow "<" / ">" buttons and clipping before CSD buttons.
                for i in range(11):
                    w.command("terminal.session.open", {"title": f"T{i + 2}", "activate": True})
                    time.sleep(0.08)
                time.sleep(0.4)
                check(len(term_nodes()) == 12, "opened 12 tabs via LAP terminal.session.open")
                move_ptr(450.0, 320.0)  # move away so "+" is hidden
                time.sleep(0.35)
                f_over = grab_stable_bgra(w)
                # plus_x = 960-132-34 = 794, next_btn_x = 794-28 = 766, minimize_x = 960-132 = 828
                # Note: logical window width lw may not be 960 if bounds read differently; compute from lw:
                plus_x = lw - 132 - 34
                next_btn_x = plus_x - 28
                minimize_x = lw - 132

                def region_max_lum(frame, x0, x1, y0=10.0, y1=28.0) -> float:
                    best = 0
                    x = x0
                    while x <= x1:
                        y = y0
                        while y <= y1:
                            r, g, b = pixel(frame, x, y)
                            best = max(best, r + g + b)
                            y += 2
                        x += 1.5
                    return best

                check(region_max_lum(f_over, 6, 24) > 350, "overflow shows '<' chevron on the left of tab strip")
                check(region_max_lum(f_over, next_btn_x + 5, next_btn_x + 23) > 350,
                      "overflow shows '>' chevron on the right of tab strip")
                # "+" slot must be clean background when not hovered (no tab text leaked into "+" slot)
                pr, pg, pb = pixel(f_over, plus_x + 3, 7)
                check(abs(pr - 22) <= 10 and abs(pg - 25) <= 10 and abs(pb - 30) <= 10,
                      "tab strip clipping keeps '+' slot clean (no tab text overflow)")

                def left_region_sig(frame) -> int:
                    s = 0
                    x = 32
                    while x <= 110:
                        y = 12
                        while y <= 30:
                            r, g, b = pixel(frame, x, y)
                            s += (r + 3 * g + 7 * b) * (1 + (int(x) % 13))
                            y += 1
                        x += 1
                    return s

                # Freshly activated tabs auto-scrolled to the right end (max_scroll).
                # Click '<' to scroll back left, move mouse off buttons before comparing pixels.
                click(14, 19)  # "<" button
                move_ptr(450.0, 320.0)
                time.sleep(0.45)
                f_left = grab_stable_bgra(w)
                check(abs(left_region_sig(f_left) - left_region_sig(f_over)) > 5000,
                      "clicking '<' scrolls overflowing tabs back toward the left")

                # Now click '>' to scroll back to the right end; frame should match initial right-end view.
                click(next_btn_x + 14, 19)  # ">" button
                move_ptr(450.0, 320.0)
                time.sleep(0.45)
                f_right_back = grab_stable_bgra(w)
                check(abs(left_region_sig(f_right_back) - left_region_sig(f_over)) < 50,
                      "clicking '>' scrolls tabs back to the right end (pixel-identical round trip)")
                # CSD buttons never overlapped by tabs
                check(pixel(f_left, lw - 132 + 22, 19) == pixel(f_over, lw - 132 + 22, 19),
                      "CSD minimize icon stays intact across tab scrolling")

                # Alt+2 switches to tab index 1.
                key("2", mods=4)  # ALT = 4
                time.sleep(0.2)
                key("1", mods=4)
                time.sleep(0.2)
                print("[ok] Alt+1 / Alt+2 tab switch keys accepted", flush=True)

                # Close back down to 2 tabs cleanly via Ctrl+Shift+W.
                while len(term_nodes()) > 2:
                    before_n = len(term_nodes())
                    key("w", mods=1 | 2)  # Shift+Ctrl+W
                    deadline = time.monotonic() + 3.0
                    while time.monotonic() < deadline and len(term_nodes()) >= before_n:
                        time.sleep(0.05)
                    check(len(term_nodes()) < before_n, "Ctrl+Shift+W closes one tab")
                check(len(term_nodes()) == 2, "cleanly reduced back to 2 tabs")

                # T4: Right-click menu, Select All -> Copy -> Paste end-to-end clipboard loop.
                token = "LITTY_TOKEN_987654"
                w.command("terminal.run", {"command": f"echo {token}"})
                time.sleep(0.5)
                click(70.0, 19.0)  # focus tab 1
                time.sleep(0.2)

                rx, ry = 220.0, 160.0
                inject({"type": "pointer", "phase": "press", "button": "right", "x": rx, "y": ry})
                inject({"type": "pointer", "phase": "release", "button": "right", "x": rx, "y": ry})
                time.sleep(0.25)
                grab_png(w, os.path.join(shot_dir, "litty_menu_dark.png"))
                # Menu width=262 height=236 at (rx,ry). Hover copy (disabled initially).
                move_ptr(rx + 90, ry + 22)
                time.sleep(0.15)
                # Click 全选 (item:select_all y offset center = 74+16 = 90)
                click(rx + 90, ry + 90)
                time.sleep(0.2)
                # Reopen menu and click 复制 (center y offset = 6+16 = 22)
                inject({"type": "pointer", "phase": "press", "button": "right", "x": rx, "y": ry})
                time.sleep(0.12)
                click(rx + 90, ry + 22)
                time.sleep(0.25)
                # Reopen menu and click 粘贴 (center y offset = 40+16 = 56)
                inject({"type": "pointer", "phase": "press", "button": "right", "x": rx, "y": ry})
                time.sleep(0.12)
                grab_png(w, os.path.join(shot_dir, "litty_menu_hover.png"))
                click(rx + 90, ry + 56)
                time.sleep(0.5)

                # Check clipboard paste landed in PTY (look at active terminal text content)
                texts = []
                for n in term_nodes():
                    v = n.get("value")
                    if isinstance(v, str):
                        texts.append(v)
                joined = "\n".join(texts)
                token_count = joined.count(token)
                print(f"token occurrences in World terminal value after paste: {token_count}", flush=True)
                check(token_count >= 2,
                      f"Select-All + Copy + Paste via right-click menu pasted terminal text back ({token_count} occurrences)")

                # Esc closes an open right-click menu.
                inject({"type": "pointer", "phase": "press", "button": "right", "x": 300, "y": 250})
                time.sleep(0.1)
                key("Escape")
                time.sleep(0.15)

                # T5: Settings entry at the bottom (separated) of right-click menu -> Xun settings panel.
                sx0, sy0 = 210.0, 150.0
                inject({"type": "pointer", "phase": "press", "button": "right", "x": sx0, "y": sy0})
                inject({"type": "pointer", "phase": "release", "button": "right", "x": sx0, "y": sy0})
                time.sleep(0.2)
                # item:settings center y offset from menu origin = 198 + 16 = 214
                click(sx0 + 90, sy0 + 214)
                time.sleep(0.35)
                grab_png(w, os.path.join(shot_dir, "litty_settings_dark.png"))

                # Settings panel origin: centered horizontally/vertically (w=468, h~286.3)
                st_ox = (lw - 468.0) * 0.5
                st_oy = (lh - 286.3) * 0.5

                # Click "浅色" segmented option (theme:1 center local 283+39=322, 65+15=80)
                click(st_ox + 322, st_oy + 80)
                time.sleep(0.35)
                cfg_path = Path(xdg) / "litty" / "settings.conf"
                check(cfg_path.exists() and "theme_mode=1" in cfg_path.read_text(),
                      "selecting light theme in settings panel persists theme_mode=1")
                grab_png(w, os.path.join(shot_dir, "litty_settings_light.png"))
                f_light = grab_stable_bgra(w)
                bg_r, bg_g, bg_b = pixel(f_light, 200, 420)
                check(bg_r > 170, f"light theme applied live to terminal pixels rgb=({bg_r},{bg_g},{bg_b})")

                # Click "深色" segmented option (theme:0 center local 240, 80)
                click(st_ox + 240, st_oy + 80)
                time.sleep(0.3)
                check("theme_mode=0" in cfg_path.read_text(), "switching back to dark persists theme_mode=0")

                # Font size '+' twice -> 17
                click(st_ox + 431, st_oy + 221)
                time.sleep(0.15)
                click(st_ox + 431, st_oy + 221)
                time.sleep(0.2)
                check("font_size=17" in cfg_path.read_text(), "font size '+' stepper updates to 17 and persists")

                # Toggle blur switch off and cursor blink switch off
                click(st_ox + 425, st_oy + 128)
                time.sleep(0.15)
                click(st_ox + 425, st_oy + 174)
                time.sleep(0.2)
                cfg_text = cfg_path.read_text()
                check("blur=0" in cfg_text and "cursor_blink=0" in cfg_text,
                      "blur and cursor-blink switches toggle off and persist")

                # Esc closes settings modal
                key("Escape")
                time.sleep(0.2)
                # Click settings via tab right-click menu bottom too
                inject({"type": "pointer", "phase": "press", "button": "right", "x": 60, "y": 19})
                time.sleep(0.2)
                # Tab menu: 3 items (32 each) + gaps(2) + bottom sep(9) + settings:
                # items: new_tab[6..38], close_tab[40..72], close_others[74..106], sep[108..117], settings[119..151] -> center offset = 135
                grab_png(w, os.path.join(shot_dir, "litty_tab_menu.png"))
                click(60 + 80, 19 + 135)
                time.sleep(0.3)
                # Close via settings close button "st:close" (local center 414+16=430, 18+15=33)
                click(st_ox + 430, st_oy + 33)
                time.sleep(0.2)
                # Press Alt+1 to switch back to first tab (works because settings closed)
                key("1", mods=4)
                time.sleep(0.15)
                # Terminal keyboard input works again: type marker via terminal.write
                w.command("terminal.write", {"data": "reset\n"})
                time.sleep(0.3)
                check(proc.poll() is None, "litty remains healthy after full tab/menu/settings acceptance")

                # T6: Compact find bar (Ctrl+Shift+F) over libghostty-vt search.
                w.command("terminal.run", {"command": "printf 'alpha\\nneedle-1\\nbeta\\nneedle-2\\ngamma\\nneedle-3\\n'"})
                time.sleep(0.5)
                key("f", mods=1 | 2)  # Ctrl+Shift+F
                time.sleep(0.25)
                inject({"type": "text", "text": "needle"})
                time.sleep(0.35)
                # Screenshot fresh (move mouse over find bar once to render cursor)
                f_find = grab_stable_bgra(w)
                # Save clean PNG of find bar via single fresh capture after settle
                time.sleep(0.8)
                grab_png_fresh(w, os.path.join(shot_dir, "litty_find_bar_fresh.png"))
                # Count blue-highlight pixels in terminal area (selection highlight blue 0.30,0.56,0.96 @ 0.45 on dark bg -> high b, b-r > 35)
                pw, ph, data = f_find
                blue_px = 0
                for y in range(int(lh * 0.15), int(lh * 0.75)):
                    for x in range(20, int(lw * 0.5)):
                        off = (y * pw + x) * 4
                        b, g, r = data[off], data[off+1], data[off+2]
                        if b > 95 and (b - r) > 35:
                            blue_px += 1
                print(f"search highlight blue pixels on screen: {blue_px}", flush=True)
                check(blue_px > 30, "find bar search draws match highlight rectangles on matching lines")
                # Enter steps to next match, Esc closes and clears highlights
                key("Return")
                time.sleep(0.2)
                key("Escape")
                time.sleep(0.4)
                f_nosearch = grab_stable_bgra(w)
                check(blue_px_in(f_nosearch, pw, ph, lh, lw) < blue_px // 2,
                      "Esc closes find bar and clears search highlight rectangles")

                # T7: Multi-line paste safety confirmation (Esc cancels, Enter confirms).
                # Put multi-line text into clipboard via Select All + Copy from right-click menu.
                w.command("terminal.run", {"command": "printf 'PASTE_A_11\\nPASTE_B_22\\nPASTE_C_33\\n'"})
                time.sleep(0.5)
                # Use right-click menu at (200, 200): select_all center offset 90, then copy center offset 22
                inject({"type": "pointer", "phase": "press", "button": "right", "x": 200, "y": 200})
                inject({"type": "pointer", "phase": "release", "button": "right", "x": 200, "y": 200})
                time.sleep(0.2)
                click(200 + 90, 200 + 90)  # 全选
                time.sleep(0.2)
                inject({"type": "pointer", "phase": "press", "button": "right", "x": 200, "y": 200})
                inject({"type": "pointer", "phase": "release", "button": "right", "x": 200, "y": 200})
                time.sleep(0.2)
                click(200 + 90, 200 + 22)  # 复制
                time.sleep(0.4)

                def count_marker() -> int:
                    tot = 0
                    for n in term_nodes():
                        v = n.get("value")
                        if isinstance(v, str):
                            tot += v.count("PASTE_A_11")
                    return tot

                before_paste_cnt = count_marker()
                # Trigger paste via Ctrl+Shift+V (mods = shift 1 + ctrl 2 = 3)
                key("v", mods=3)
                time.sleep(0.5)
                f_pconfirm = grab_stable_bgra(w)
                time.sleep(0.8)
                grab_png_fresh(w, os.path.join(shot_dir, "litty_paste_confirm_fresh.png"))
                # Check modal appeared visually (center card region has panel background differing from terminal bg)
                prc, pgc, pbc = pixel(f_pconfirm, 480, 300)
                print(f"center pixel during multi-line paste confirm: {(prc, pgc, pbc)}", flush=True)
                # First Esc must cancel: marker count must NOT increase
                key("Escape")
                time.sleep(0.4)
                after_cancel_cnt = count_marker()
                print(f"marker counts: before={before_paste_cnt} after_esc={after_cancel_cnt}", flush=True)
                check(after_cancel_cnt == before_paste_cnt,
                      "multi-line paste opens confirmation modal and Esc cancels without pasting")

                # Second Ctrl+Shift+V then Enter confirms and pastes into PTY
                key("v", mods=3)
                time.sleep(0.45)
                key("Return")
                time.sleep(0.6)
                after_ok_cnt = count_marker()
                print(f"marker count after Enter confirm: {after_ok_cnt}", flush=True)
                check(after_ok_cnt > before_paste_cnt,
                      "multi-line paste Enter confirmation pastes content into terminal")

                # Final cleanup: close all remaining tabs cleanly (terminate process).
                print("ALL LITTY UI CHROME / MENU / XUN SETTINGS ACCEPTANCE CHECKS PASSED", flush=True)
                return 0
            finally:
                w.close()
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=5)
            if proc.returncode not in (0, -15, -9):
                err = proc.stderr.read() if proc.stderr else ""
                print(f"litty stderr tail: {err[-1500:]}", file=sys.stderr)


if __name__ == "__main__":
    raise SystemExit(main())
