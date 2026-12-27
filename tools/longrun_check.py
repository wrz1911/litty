#!/usr/bin/env python3
"""Longer-running resource check for a running litty instance.

Start litty with --agency-auto-allow SOCKET, then run:

    python3 tools/longrun_check.py --socket SOCKET --pid "$(pgrep -x litty)"

Phases:
  1. sustained output in the user's tab for --seconds seconds;
  2. repeated Agent tab open/exit churn (leak check for sessions, PTYs, World
     nodes and AT-SPI objects);
  3. sustained output in two background Agent tabs;
  4. idle CPU after the run.

Samples /proc/<pid> RSS, VmHWM, fd count, thread count and (when the kernel
exposes it) DRM client memory from /proc/<pid>/fdinfo.
"""

from __future__ import annotations

import argparse
import json
import os
import socket
import time

HELLO = {"protocol": "libliui-agency/0.1", "profile": "agent"}


class Conn:
    def __init__(self, path: str) -> None:
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(15)
        self.sock.connect(path)
        self.stream = self.sock.makefile("rwb", buffering=0)
        self.counter = 0

    def call(self, method: str, params: dict):
        self.counter += 1
        rid = self.counter
        self.stream.write(
            (json.dumps({"jsonrpc": "2.0", "id": rid, "method": method,
                         "params": params}) + "\n").encode()
        )
        while True:
            line = self.stream.readline()
            if not line:
                raise RuntimeError(f"connection closed in {method}")
            msg = json.loads(line)
            if msg.get("id") != rid:
                continue
            if "error" in msg:
                raise RuntimeError(f"{method}: {msg['error']}")
            return msg.get("result", {})


def proc_status(pid: int) -> str:
    with open(f"/proc/{pid}/status", encoding="ascii") as handle:
        return handle.read()


def int_field(status: str, name: str) -> int:
    for line in status.splitlines():
        if line.startswith(name + ":"):
            return int(line.split()[1])
    return 0


def thread_count(pid: int) -> int:
    try:
        return len(os.listdir(f"/proc/{pid}/task"))
    except OSError:
        return 0


def fd_count(pid: int) -> int:
    try:
        return len(os.listdir(f"/proc/{pid}/fd"))
    except OSError:
        return 0


def drm_memory_kb(pid: int) -> tuple[int, dict[str, int]]:
    """Sum DRM client memory counters exposed in fdinfo, if any."""
    totals: dict[str, int] = {}
    try:
        fds = os.listdir(f"/proc/{pid}/fd")
    except OSError:
        return 0, totals
    for fd in fds:
        try:
            target = os.readlink(f"/proc/{pid}/fd/{fd}")
        except OSError:
            continue
        if not target.startswith("/dev/dri/"):
            continue
        try:
            with open(f"/proc/{pid}/fdinfo/{fd}", encoding="ascii") as handle:
                for line in handle:
                    key, _, value = line.partition(":")
                    if not key.startswith(("drm-memory", "drm-total")):
                        continue
                    try:
                        amount = int(value.strip().split()[0])
                    except (ValueError, IndexError):
                        continue
                    totals[key] = totals.get(key, 0) + amount
        except OSError:
            continue
    # Counters are normally KiB on i915/xe; treat them as KiB for reporting.
    return sum(totals.values()), totals


def sample(pid: int) -> dict:
    status = proc_status(pid)
    rss = int_field(status, "VmRSS")
    hwm = int_field(status, "VmHWM")
    drm, drm_detail = drm_memory_kb(pid)
    return {
        "rss_kb": rss,
        "hwm_kb": hwm,
        "fds": fd_count(pid),
        "threads": thread_count(pid),
        "drm_kb": drm,
        "drm_detail": drm_detail,
    }


def fmt(stats: dict) -> str:
    return (f"rss={stats['rss_kb']}kB hwm={stats['hwm_kb']}kB "
            f"fds={stats['fds']} threads={stats['threads']} "
            f"drm={stats['drm_kb']}kB")


def cpu_seconds(pid: int) -> float:
    with open(f"/proc/{pid}/stat", encoding="ascii") as handle:
        fields = handle.read().split()
    return (int(fields[13]) + int(fields[14])) / 100.0


def measure_cpu(pid: int, seconds: float) -> float:
    start_cpu = cpu_seconds(pid)
    start = time.monotonic()
    time.sleep(seconds)
    elapsed = time.monotonic() - start
    return (cpu_seconds(pid) - start_cpu) / elapsed * 100.0


def node(snapshot: dict, node_id: str) -> dict | None:
    for item in snapshot.get("nodes", []):
        if item.get("id") == node_id:
            return item
    return None


def terminal_snapshot(conn: Conn, node_id: str) -> dict | None:
    return node(conn.call("observe.snapshot", {}), node_id)


def wait_visible(conn: Conn, node_id: str, needle: str,
                 timeout: float = 60.0) -> float:
    start = time.monotonic()
    while time.monotonic() - start < timeout:
        current = terminal_snapshot(conn, node_id)
        if current is not None and needle in current["value"]:
            return time.monotonic() - start
        time.sleep(0.05)
    raise RuntimeError(f"timed out waiting for {needle!r} in {node_id}")


def wait_node_gone(conn: Conn, node_id: str, timeout: float = 6.0) -> None:
    start = time.monotonic()
    while time.monotonic() - start < timeout:
        if terminal_snapshot(conn, node_id) is None:
            return
        time.sleep(0.05)
    raise RuntimeError(f"node {node_id} did not disappear")


def status_latency(conn: Conn, node_id: str | None = None,
                   count: int = 15) -> float:
    args = {} if node_id is None else {"node": node_id}
    samples = []
    for _ in range(count):
        start = time.monotonic()
        conn.call("command", {"name": "terminal.status", "args": args})
        samples.append((time.monotonic() - start) * 1000.0)
    samples.sort()
    return samples[len(samples) // 2]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--socket", required=True)
    parser.add_argument("--pid", type=int, required=True)
    parser.add_argument("--seconds", type=float, default=30.0,
                        help="sustained-output duration per phase")
    parser.add_argument("--churn", type=int, default=25,
                        help="open/exit tab iterations")
    args = parser.parse_args()
    pid = args.pid
    conn = Conn(args.socket)
    conn.call("session.hello", HELLO)
    time.sleep(0.3)

    base = sample(pid)
    print(f"baseline: {fmt(base)}")
    if base["drm_detail"]:
        print(f"baseline_drm_detail: {base['drm_detail']}")
    conn.call("command", {"name": "terminal.run", "args": {
        "command": "echo LONGRUN-READY-1", "node": "litty.terminal"}})
    wait_visible(conn, "litty.terminal", "LONGRUN-READY-1")
    print(f"latency_idle_status_ms={status_latency(conn):.1f}")

    # Phase 1: sustained output in the user tab.
    iterations = max(1, int(args.seconds * 10))
    marker = "LONGRUN-77"
    conn.call("command", {"name": "terminal.run", "args": {
        "node": "litty.terminal",
        "command": f"for i in $(seq 1 {iterations}); do seq 1 1000; "
                   f"sleep 0.1; done; echo LONGRUN-$((76 + 1))"}})
    start = time.monotonic()
    max_rss = base["rss_kb"]
    max_fd = base["fds"]
    max_threads = base["threads"]
    latencies = []
    peak_drm = base["drm_kb"]
    done = False
    while time.monotonic() - start < args.seconds * 3 + 30:
        st = sample(pid)
        max_rss = max(max_rss, st["rss_kb"])
        max_fd = max(max_fd, st["fds"])
        max_threads = max(max_threads, st["threads"])
        peak_drm = max(peak_drm, st["drm_kb"])
        current = terminal_snapshot(conn, "litty.terminal")
        if current is not None and marker in current["value"]:
            done = True
            break
        latencies.append(status_latency(conn, "litty.terminal", 1))
        time.sleep(1.0)
    if not done:
        raise RuntimeError("sustained output did not finish")
    elapsed = time.monotonic() - start
    settle_start = time.monotonic()
    while time.monotonic() - settle_start < 2.0:
        st = sample(pid)
        max_rss = max(max_rss, st["rss_kb"])
        peak_drm = max(peak_drm, st["drm_kb"])
        time.sleep(0.5)
    after = sample(pid)
    print(f"phase1_output: iterations={iterations} elapsed={elapsed:.1f}s "
          f"max_rss={max_rss}kB peak_drm={peak_drm}kB "
          f"max_fds={max_fd} max_threads={max_threads} after: {fmt(after)}")
    if latencies:
        latencies.sort()
        print(f"phase1_latency_status_ms: p50={latencies[len(latencies)//2]:.1f} "
              f"max={max(latencies):.1f} samples={len(latencies)}")

    # Phase 2: open/exit tab churn.
    churn_start = sample(pid)
    opened_nodes = []
    for index in range(args.churn):
        result = conn.call("command", {"name": "terminal.session.open", "args": {
            "title": f"Churn {index}", "activate": False}})["result"]
        node_id = result["node"]
        opened_nodes.append(node_id)
        wait_start = time.monotonic()
        while time.monotonic() - wait_start < 4.0:
            if terminal_snapshot(conn, node_id) is not None:
                break
            time.sleep(0.05)
        conn.call("command", {"name": "terminal.run", "args": {
            "node": node_id, "command": "exit"}})
        wait_node_gone(conn, node_id)
    churn_end = sample(pid)
    print(f"phase2_churn: iterations={args.churn} "
          f"rss={churn_start['rss_kb']}->{churn_end['rss_kb']}kB "
          f"fds={churn_start['fds']}->{churn_end['fds']} "
          f"threads={churn_start['threads']}->{churn_end['threads']} "
          f"drm={churn_start['drm_kb']}->{churn_end['drm_kb']}kB")

    # Phase 3: two background Agent tabs with sustained output.
    background = []
    for label in ("Long A", "Long B"):
        result = conn.call("command", {"name": "terminal.session.open", "args": {
            "title": label, "activate": False}})["result"]
        background.append(result["node"])
    half = max(1, int(args.seconds / 2 * 10))
    for index, node_id in enumerate(background):
        conn.call("command", {"name": "terminal.run", "args": {
            "node": node_id,
            "command": f"for i in $(seq 1 {half}); do seq 1 1000; "
                       f"sleep 0.1; done; echo BGTAB-$(({1000 + index} + 0))"}})
    multi_start = sample(pid)
    max_rss = multi_start["rss_kb"]
    max_fd = multi_start["fds"]
    end = time.monotonic() + args.seconds + 20
    pending = set(background)
    while time.monotonic() < end and pending:
        st = sample(pid)
        max_rss = max(max_rss, st["rss_kb"])
        max_fd = max(max_fd, st["fds"])
        snapshot = conn.call("observe.snapshot", {})
        for node_id in list(pending):
            current = node(snapshot, node_id)
            if current is None:
                pending.remove(node_id)
                continue
            index = background.index(node_id)
            if f"BGTAB-{index + 1000}" in current["value"]:
                pending.remove(node_id)
        time.sleep(1.0)
    if pending:
        raise RuntimeError(f"background tabs did not finish: {pending}")
    multi_end = sample(pid)
    print(f"phase3_multitab: tabs={len(background)} "
          f"max_rss={max_rss}kB max_fds={max_fd} after: {fmt(multi_end)}")
    for node_id in background:
        conn.call("command", {"name": "terminal.run", "args": {
            "node": node_id, "command": "exit"}})
        wait_node_gone(conn, node_id)
    final = sample(pid)
    print(f"after_close_agent_tabs: {fmt(final)}")
    print(f"latency_after_status_ms={status_latency(conn):.1f}")
    print(f"idle_cpu_after={measure_cpu(pid, 3.0):.2f}%")
    print("longrun check done")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
