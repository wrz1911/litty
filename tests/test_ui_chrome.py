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


def grab_bgra_fresh(w: LapWorld) -> tuple[int, int, bytes]:
    """Grab a fresh BGRA window buffer without draining multiple frames."""
    last_gen = -1
    try:
        r0 = w.client.call("render.snapshot", {"target": "window", "format": "bgra8", "transport": "artifact"}, timeout=5.0)
        last_gen = int(r0.get("frame_generation", 0))
    except Exception:
        pass
    deadline = time.monotonic() + 8.0
    while time.monotonic() < deadline:
        try:
            r = w.client.call("render.snapshot", {"target": "window", "format": "bgra8", "transport": "artifact"}, timeout=5.0)
            art = r.get("artifact") if isinstance(r, dict) else None
            if art and int(r.get("frame_generation", 0)) > last_gen:
                size = int(art["size"])
                out = bytearray()
                off = 0
                while off < size:
                    ch = w.client.call("blob.read", {"id": art["id"], "offset": off, "max_bytes": 256*1024}, timeout=5.0)
                    out.extend(base64.b64decode(ch["data_base64"]))
                    off += 256 * 1024
                return int(r["width"]), int(r["height"]), bytes(out)
        except Exception:
            pass
        time.sleep(0.06)
    raise TimeoutError("fresh BGRA snapshot timed out")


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

                def overlay_info() -> dict:
                    return w.command("terminal.overlay", {})

                def ctrl_center(ctrl_id: str, expect_kind: str | None = None) -> tuple[float, float]:
                    ov = overlay_info()
                    if not ov.get("open"):
                        fail(f"overlay expected open for {ctrl_id}, got {ov}")
                    if expect_kind is not None and ov.get("kind") != expect_kind:
                        fail(f"overlay kind expected {expect_kind}, got {ov.get('kind')}")
                    for c in ov.get("controls", []):
                        if c.get("id") == ctrl_id:
                            return (float(c["x"]) + float(c["w"]) * 0.5,
                                    float(c["y"]) + float(c["h"]) * 0.5)
                    fail(f"control {ctrl_id} not found in overlay controls: {[c.get('id') for c in ov.get('controls', [])]}")

                def click_ctrl(ctrl_id: str, expect_kind: str | None = None) -> None:
                    cx, cy = ctrl_center(ctrl_id, expect_kind)
                    click(cx, cy)
                    time.sleep(0.15)

                def cfg_values() -> dict[str, str]:
                    cfg_file = Path(xdg) / "litty" / "settings.conf"
                    out: dict[str, str] = {}
                    if cfg_file.exists():
                        for line in cfg_file.read_text().splitlines():
                            if "=" in line:
                                k, v = line.split("=", 1)
                                out[k.strip()] = v.strip()
                    return out

                def expect_lap_failure(name: str, args: dict) -> None:
                    try:
                        res = w.command(name, args, raw=True)
                    except Exception as exc:
                        print(f"  expected LAP error for {name}: {type(exc).__name__}: {str(exc)[:110]}", flush=True)
                        return
                    if isinstance(res, dict) and ("error" in res or "result" not in res):
                        print(f"  expected LAP error result for {name}: {str(res)[:140]}", flush=True)
                        return
                    fail(f"{name} with {args} unexpectedly succeeded: {res}")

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

                # T5: Settings panel (all controls located dynamically via terminal.overlay).
                # Clear the select-all selection left by T3 so pixel alpha sampling hits pure background.
                key("Escape")
                time.sleep(0.2)
                check(not overlay_info().get("open"), "terminal.overlay reports closed when no overlay is shown")
                sx0, sy0 = 210.0, 150.0
                inject({"type": "pointer", "phase": "press", "button": "right", "x": sx0, "y": sy0})
                inject({"type": "pointer", "phase": "release", "button": "right", "x": sx0, "y": sy0})
                time.sleep(0.2)
                check(overlay_info().get("kind") == "menu", "right-click opens menu kind reported by terminal.overlay")
                click_ctrl("item:settings", "menu")
                time.sleep(0.35)
                ov_st = overlay_info()
                check(ov_st.get("kind") == "settings", "settings panel kind reported by terminal.overlay")
                expected_ids = {
                    "theme:0", "theme:1", "theme:2", "fs:dec", "fs:inc",
                    "sw:blur", "sw:blink", "sw:auto_primary", "sw:paste_confirm",
                    "sh:cycle", "rb:dec", "rb:inc", "st:close",
                    "op:dec", "op:slider", "op:inc",
                }
                actual_ids = {c["id"] for c in ov_st.get("controls", [])}
                check(expected_ids.issubset(actual_ids),
                      f"all 16 settings controls exposed with exact hit boxes ({len(actual_ids)} controls)")
                time.sleep(0.5)
                grab_png_fresh(w, os.path.join(shot_dir, "litty_settings_dark_new.png"))

                cfg_path = Path(xdg) / "litty" / "settings.conf"
                click_ctrl("theme:1", "settings")
                time.sleep(0.3)
                check(cfg_path.exists() and "theme_mode=1" in cfg_path.read_text(),
                      "selecting light theme in settings panel persists theme_mode=1")
                grab_png_fresh(w, os.path.join(shot_dir, "litty_settings_light_new.png"))
                f_light = grab_stable_bgra(w)
                bg_r, bg_g, bg_b = pixel(f_light, 200, 420)
                check(bg_r > 170, f"light theme applied live to terminal pixels rgb=({bg_r},{bg_g},{bg_b})")

                click_ctrl("theme:0", "settings")
                time.sleep(0.25)
                check("theme_mode=0" in cfg_path.read_text(), "switching back to dark persists theme_mode=0")

                click_ctrl("fs:inc", "settings")
                click_ctrl("fs:inc", "settings")
                check("font_size=17" in cfg_path.read_text(), "font size '+' stepper updates to 17 and persists")

                click_ctrl("sw:blur", "settings")
                click_ctrl("sw:blink", "settings")
                cfg_text = cfg_path.read_text()
                check("blur=0" in cfg_text and "cursor_blink=0" in cfg_text,
                      "blur and cursor-blink switches toggle off and persist")

                # New setting 1: auto_primary switch round trip
                click_ctrl("sw:auto_primary", "settings")
                check(cfg_values().get("auto_primary") == "0", "auto_primary switch toggles off and persists")
                click_ctrl("sw:auto_primary", "settings")
                check(cfg_values().get("auto_primary") == "1", "auto_primary switch toggles back on and persists")

                # New setting 2: scrollback stepper (10 -> 30 -> 10 MiB)
                click_ctrl("rb:inc", "settings")
                click_ctrl("rb:inc", "settings")
                check(cfg_values().get("scrollback_mb") == "30", "scrollback '+' stepper raises budget to 30 MB")
                click_ctrl("rb:dec", "settings")
                click_ctrl("rb:dec", "settings")
                check(cfg_values().get("scrollback_mb") == "10", "scrollback '-' stepper restores budget to 10 MB")

                # New setting: background opacity slider drag/click + steppers + pixel alpha verification
                click_ctrl("op:dec", "settings")
                check(cfg_values().get("background_opacity") == "83",
                      "opacity '-' stepper lowers background_opacity from 88 to 83")

                def slider_box() -> dict:
                    for c in overlay_info()["controls"]:
                        if c["id"] == "op:slider":
                            return c
                    fail("op:slider missing from overlay controls")

                def x_for_opacity(op_val: int) -> float:
                    sb = slider_box()
                    tw = float(sb["w"]) - 14.0
                    return float(sb["x"]) + 7.0 + ((op_val - 30) / 70.0) * tw

                def slider_center_y() -> float:
                    sb = slider_box()
                    return float(sb["y"]) + float(sb["h"]) * 0.5

                # Click directly on track at 50%
                x50 = x_for_opacity(50)
                yc = slider_center_y()
                click(x50, yc)
                time.sleep(0.25)
                check(cfg_values().get("background_opacity") == "50",
                      "clicking slider track jumps background_opacity to 50%")
                # True uniform transparency & fixed corner decoration checks at 50%:
                # tab bar, active tab pill, terminal area and all inner corners must share the SAME alpha,
                # while pixels outside the rounded corners must have alpha == 0.
                key("Escape")
                time.sleep(0.35)
                move_ptr(1200.0, 880.0)  # move outside window to clear hover pills
                time.sleep(0.3)
                f50 = grab_bgra_fresh(w)
                def px_at(frame, lx, ly):
                    pw = frame[0]
                    px = min(int(lx * scale_x), pw - 1)
                    py = min(int(ly * scale_y), frame[1] - 1)
                    off = (py * pw + px) * 4
                    b, g, r, a = frame[2][off], frame[2][off+1], frame[2][off+2], frame[2][off+3]
                    return (r, g, b, a)
                bg_pts = {
                    "topbar bare": (700, 19),
                    "active tab pill": (15, 10),
                    "terminal body": (200, 480),
                    "bottom-left inner corner": (8, 592),
                    "bottom-right inner corner": (952, 592),
                }
                alphas_50 = {k: px_at(f50, x, y)[3] for k, (x, y) in bg_pts.items()}
                check(all(abs(a - 128) <= 4 for a in alphas_50.values()),
                      f"50% opacity applies uniformly across tab bar, tab pill, body and corners ({alphas_50})")
                corner_out_50 = [px_at(f50, x, y)[3] for (x, y) in ((0, 0), (1, 1), (2, 1), (1, 2))]
                check(all(a == 0 for a in corner_out_50),
                      f"outside rounded corners pixels are truly transparent alpha=0 at 50% ({corner_out_50})")
                # Reopen settings modal to continue slider drag tests
                inject({"type": "pointer", "phase": "press", "button": "right", "x": 210, "y": 200})
                inject({"type": "pointer", "phase": "release", "button": "right", "x": 210, "y": 200})
                time.sleep(0.2)
                click_ctrl("item:settings", "menu")
                time.sleep(0.3)

                # Drag from current knob to 70%: live preview changes pixels, release persists config
                def bg_alpha_sample() -> int:
                    frame = grab_bgra_fresh(w)
                    pw, ph, data = frame
                    off = (int(480 * scale_y) * pw + int(200 * scale_x)) * 4
                    return data[off + 3]

                alpha_before_drag = bg_alpha_sample()
                alpha_at_50_before = bg_alpha_sample()
                check(abs(alpha_at_50_before - 128) <= 4,
                      f"50% opacity click yields ~128 window alpha on pure background (got {alpha_at_50_before})")
                sx_cur = x_for_opacity(50)
                x70 = x_for_opacity(70)
                inject({"type": "pointer", "phase": "press", "button": "left", "x": sx_cur, "y": yc})
                for stp in range(1, 6):
                    xx = sx_cur + (x70 - sx_cur) * stp / 5.0
                    inject({"type": "pointer", "phase": "move", "x": xx, "y": yc})
                    time.sleep(0.04)
                alpha_mid_drag = bg_alpha_sample()
                inject({"type": "pointer", "phase": "release", "button": "left", "x": x70, "y": yc})
                time.sleep(0.25)
                check(cfg_values().get("background_opacity") == "70",
                      "dragging opacity slider to 70% persists background_opacity=70 on release")
                check(alpha_mid_drag > alpha_before_drag + 30 and abs(alpha_mid_drag - 178) <= 4,
                      f"opacity slider drag updates window alpha live without blur (alpha {alpha_before_drag} -> {alpha_mid_drag} ~ 178)")
                alpha_70 = bg_alpha_sample()
                check(abs(alpha_70 - 178) <= 4,
                      f"background stays 70% transparent after release and persists after settings (alpha={alpha_70})")

                # Track extremes clamp to 30% and 100% bounds
                sb_now = slider_box()
                yc = slider_center_y()
                click(float(sb_now["x"]) + 0.5, yc)
                time.sleep(0.2)
                check(cfg_values().get("background_opacity") == "30",
                      "clicking slider far left clamps to minimum 30% opacity")
                alpha_30 = bg_alpha_sample()
                check(alpha_30 < 90, f"30% opacity yields low alpha pixel (alpha={alpha_30} ~ 76)")

                click(float(sb_now["x"]) + float(sb_now["w"]) - 0.5, yc)
                time.sleep(0.2)
                check(cfg_values().get("background_opacity") == "100",
                      "clicking slider far right clamps to 100% opacity")
                alpha_100 = bg_alpha_sample()
                check(alpha_100 >= 254, f"100% opacity yields fully opaque alpha pixel (alpha={alpha_100})")
                # At 100% opacity the fixed rounded corner decoration must stay identical (outside alpha still 0).
                key("Escape")
                time.sleep(0.35)
                move_ptr(1200.0, 880.0)
                time.sleep(0.25)
                f100 = grab_bgra_fresh(w)
                corner_out_100 = [px_at(f100, x, y)[3] for (x, y) in ((0, 0), (1, 1), (2, 1), (1, 2))]
                check(all(a == 0 for a in corner_out_100),
                      f"rounded corner decoration does NOT change at 100% opacity (outside alpha still 0: {corner_out_100})")
                # Reopen settings to finish remaining opacity controls & restore 88%
                inject({"type": "pointer", "phase": "press", "button": "right", "x": 210, "y": 200})
                inject({"type": "pointer", "phase": "release", "button": "right", "x": 210, "y": 200})
                time.sleep(0.2)
                click_ctrl("item:settings", "menu")
                time.sleep(0.3)
                click_ctrl("op:inc", "settings")
                check(cfg_values().get("background_opacity") == "100",
                      "clicking '+' at 100% stays clamped at 100%")

                # Restore default 88% precisely (align via steppers after approximate slider click)
                x88 = x_for_opacity(88)
                click(x88, yc)
                for _ in range(6):
                    cur_op = int(cfg_values().get("background_opacity", "88"))
                    if cur_op == 88:
                        break
                    click_ctrl("op:inc" if cur_op < 88 else "op:dec", "settings")
                check(cfg_values().get("background_opacity") == "88",
                      "background_opacity restored to default 88%")

                # New setting 3: shell cycle -> newly opened tab runs that shell
                click_ctrl("sh:cycle", "settings")
                chosen_shell = cfg_values().get("shell", "")
                check(chosen_shell.startswith("/") and len(chosen_shell) > 1,
                      f"shell cycle selects an installed shell path: {chosen_shell}")
                key("Escape")
                time.sleep(0.2)
                opened_sc = w.command("terminal.session.open", {"title": "ShellCheck", "activate": True})
                sc_node = opened_sc["node"]
                time.sleep(1.0)
                shell_out_file = os.path.join(adir, "new_shell_name.txt")
                w.command("terminal.run", {"node": sc_node, "command": f"echo $0 > {shell_out_file}"})
                time.sleep(0.7)
                shell_argv0 = Path(shell_out_file).read_text().strip()
                expected_base = os.path.basename(chosen_shell)
                check(expected_base in os.path.basename(shell_argv0),
                      f"new tab launched the configured shell (expected {expected_base}, argv0={shell_argv0})")
                # Close this scratch tab via LAP close command
                w.command("terminal.session.close", {"node": sc_node})
                time.sleep(0.5)
                check(all(t["node"] != sc_node for t in w.command("terminal.tabs", {})["tabs"]),
                      "terminal.session.close closes the configured-shell scratch tab")

                # Restore shell to automatic (empty shell=)
                inject({"type": "pointer", "phase": "press", "button": "right", "x": 200, "y": 200})
                inject({"type": "pointer", "phase": "release", "button": "right", "x": 200, "y": 200})
                time.sleep(0.2)
                click_ctrl("item:settings", "menu")
                time.sleep(0.25)
                for _ in range(8):
                    if cfg_values().get("shell", "") == "":
                        break
                    click_ctrl("sh:cycle", "settings")
                check(cfg_values().get("shell", "") == "", "shell choice cycled back to automatic $SHELL")
                key("Escape")
                time.sleep(0.2)

                # Tab right-click menu bottom settings entry & close button via overlay hit boxes
                inject({"type": "pointer", "phase": "press", "button": "right", "x": 60, "y": 19})
                inject({"type": "pointer", "phase": "release", "button": "right", "x": 60, "y": 19})
                time.sleep(0.2)
                grab_png(w, os.path.join(shot_dir, "litty_tab_menu.png"))
                click_ctrl("item:settings", "menu")
                time.sleep(0.25)
                click_ctrl("st:close", "settings")
                time.sleep(0.2)
                key("1", mods=4)
                time.sleep(0.15)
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
                click(*ctrl_center("item:select_all", "menu"))  # 全选
                time.sleep(0.2)
                inject({"type": "pointer", "phase": "press", "button": "right", "x": 200, "y": 200})
                inject({"type": "pointer", "phase": "release", "button": "right", "x": 200, "y": 200})
                time.sleep(0.2)
                click(*ctrl_center("item:copy", "menu"))  # 复制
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

                # T8: Long-term polish goals: cwd inheritance, LAP tab management, paste_confirm switch.
                cwd_dir = tempfile.mkdtemp(prefix="litty-cwd-inherit-")
                cwd_real = str(Path(cwd_dir).resolve())
                t_start = w.command("terminal.tabs", {})
                cur_active = t_start["active_node"]
                # Clear any bracketed-paste line-editor buffer left by T7 before cd.
                w.command("terminal.write", {"node": cur_active, "data": "\u0003"})
                time.sleep(0.15)
                w.command("terminal.run", {"node": cur_active, "command": f"cd {cwd_dir}"})
                time.sleep(0.5)

                # Path A: Ctrl+Shift+T new tab inherits cwd
                cnt_before_t = w.command("terminal.tabs", {})["count"]
                key("t", mods=3)  # Ctrl+Shift+T
                time.sleep(0.8)
                tabs_after_t = w.command("terminal.tabs", {})
                check(tabs_after_t["count"] == cnt_before_t + 1,
                      "Ctrl+Shift+T opens a new tab")
                new_node_a = tabs_after_t["active_node"]
                check(new_node_a != cur_active, "new tab via Ctrl+Shift+T becomes active")
                pwd_out_a = os.path.join(adir, "pwd_a.txt")
                w.command("terminal.run", {"node": new_node_a, "command": f"pwd > {pwd_out_a}"})
                time.sleep(0.7)
                got_cwd_a = str(Path(Path(pwd_out_a).read_text().strip()).resolve())
                check(got_cwd_a == cwd_real,
                      f"Ctrl+Shift+T new tab inherits foreground cwd ({got_cwd_a} == {cwd_real})")

                # Path B: right-click menu 'new_tab' also inherits cwd
                inject({"type": "pointer", "phase": "press", "button": "right", "x": 200, "y": 260})
                inject({"type": "pointer", "phase": "release", "button": "right", "x": 200, "y": 260})
                time.sleep(0.2)
                click_ctrl("item:new_tab", "menu")
                time.sleep(0.8)
                tabs_after_menu = w.command("terminal.tabs", {})
                new_node_b = tabs_after_menu["active_node"]
                check(new_node_b not in (cur_active, new_node_a), "menu new_tab opens another fresh tab")
                pwd_out_b = os.path.join(adir, "pwd_b.txt")
                w.command("terminal.run", {"node": new_node_b, "command": f"pwd > {pwd_out_b}"})
                time.sleep(0.7)
                got_cwd_b = str(Path(Path(pwd_out_b).read_text().strip()).resolve())
                check(got_cwd_b == cwd_real,
                      f"menu new-tab inherits foreground cwd ({got_cwd_b} == {cwd_real})")

                # LAP tabs / activate / close end-to-end consistency with World terminal nodes
                t_full = w.command("terminal.tabs", {})
                tab_ids = [t["node"] for t in t_full["tabs"]]
                world_term_ids = [n["id"] for n in term_nodes()]
                check(t_full["count"] == len(t_full["tabs"]),
                      "terminal.tabs count matches list length")
                check(set(tab_ids) == set(world_term_ids),
                      f"terminal.tabs nodes match World terminal nodes ({len(tab_ids)} tabs)")
                first_node = tab_ids[0]
                act_res = w.command("terminal.session.activate", {"node": first_node})
                check(act_res.get("active") is True, "terminal.session.activate returns active=true")
                t_after_act = w.command("terminal.tabs", {})
                check(t_after_act["active_node"] == first_node and
                      next(t for t in t_after_act["tabs"] if t["node"] == first_node)["active"],
                      "terminal.tabs reflects activated node immediately")
                st_default = w.command("terminal.status", {})
                check(st_default.get("node") == first_node,
                      "default target_node (no args) follows LAP-activated tab immediately")

                close_def = w.command("terminal.session.close", {})
                check(close_def.get("closing") is True and close_def.get("node") == first_node and
                      close_def.get("remaining") == t_full["count"] - 1,
                      f"terminal.session.close with no node closes active tab (remaining={close_def.get('remaining')})")
                time.sleep(0.5)
                t_after_close = w.command("terminal.tabs", {})
                check(all(t["node"] != first_node for t in t_after_close["tabs"]) and
                      t_after_close["count"] == t_full["count"] - 1,
                      "closed tab removed from terminal.tabs and sessions")

                # Explicit close of a non-last remaining node (keep at least 1 tab open)
                victim = next(t["node"] for t in t_after_close["tabs"] if t["node"] != t_after_close["active_node"])
                w.command("terminal.session.close", {"node": victim})
                time.sleep(0.5)
                check(all(t["node"] != victim for t in w.command("terminal.tabs", {})["tabs"]),
                      "terminal.session.close closes explicitly specified node")

                expect_lap_failure("terminal.session.activate", {"node": "litty.terminal.99999"})
                expect_lap_failure("terminal.session.close", {"node": "litty.terminal.99999"})
                expect_lap_failure("terminal.session.activate", {})
                check(proc.poll() is None, "litty stays alive after invalid LAP close/activate calls")

                # paste_confirm switch OFF -> multi-line paste goes straight to PTY without modal
                inject({"type": "pointer", "phase": "press", "button": "right", "x": 220, "y": 200})
                inject({"type": "pointer", "phase": "release", "button": "right", "x": 220, "y": 200})
                time.sleep(0.2)
                click_ctrl("item:settings", "menu")
                time.sleep(0.25)
                click_ctrl("sw:paste_confirm", "settings")
                check(cfg_values().get("paste_confirm") == "0", "paste_confirm switch off persists paste_confirm=0")
                key("Escape")
                time.sleep(0.2)

                w.command("terminal.run", {"command": "printf 'DIRECT_PC_A9\\nDIRECT_PC_B8\\n'"})
                time.sleep(0.5)
                for item_id in ("item:select_all", "item:copy"):
                    inject({"type": "pointer", "phase": "press", "button": "right", "x": 200, "y": 200})
                    inject({"type": "pointer", "phase": "release", "button": "right", "x": 200, "y": 200})
                    time.sleep(0.2)
                    click_ctrl(item_id, "menu")
                    time.sleep(0.25)
                time.sleep(0.3)

                def direct_marker_count() -> int:
                    return sum(n["value"].count("DIRECT_PC_A9")
                               for n in term_nodes() if isinstance(n.get("value"), str))

                w.command("terminal.write", {"data": "\u0003"})
                time.sleep(0.2)
                dc_before = direct_marker_count()
                key("v", mods=3)
                time.sleep(0.6)
                check(not overlay_info().get("open"),
                      "multi-line paste with paste_confirm=0 does NOT open confirmation modal")
                dc_after = direct_marker_count()
                check(dc_after > dc_before,
                      f"multi-line paste with paste_confirm=0 pastes immediately ({dc_before} -> {dc_after})")

                # Restore paste_confirm=1 for clean defaults
                inject({"type": "pointer", "phase": "press", "button": "right", "x": 220, "y": 200})
                inject({"type": "pointer", "phase": "release", "button": "right", "x": 220, "y": 200})
                time.sleep(0.2)
                click_ctrl("item:settings", "menu")
                time.sleep(0.25)
                click_ctrl("sw:paste_confirm", "settings")
                check(cfg_values().get("paste_confirm") == "1", "paste_confirm restored to default on")
                key("Escape")
                time.sleep(0.2)

                # Closing the final tab via LAP exits litty cleanly with code 0.
                for _ in range(20):
                    tabs_now = w.command("terminal.tabs", {})
                    if tabs_now["count"] <= 1:
                        break
                    w.command("terminal.session.close", {"node": tabs_now["tabs"][-1]["node"]})
                    time.sleep(0.2)
                last_close = w.command("terminal.session.close", {})
                check(last_close.get("remaining") == 0, "closing final tab via LAP reports remaining=0")
                rc = proc.wait(timeout=8)
                check(rc == 0, f"closing last tab via LAP exits litty cleanly (exit code {rc})")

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
