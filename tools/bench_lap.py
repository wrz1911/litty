#!/usr/bin/env python3
"""LAP baseline benchmark for a running litty instance.

Start litty with --agency-auto-allow SOCKET, then run:

    python3 tools/bench_lap.py --socket SOCKET --pid "$(pgrep -x litty)"

The script measures idle CPU (before/after connecting), terminal.status
round-trip, key echo latency (inject -> visible in observe.snapshot), output
throughput for `seq 1 N`, RSS growth and scrollback retention after large and
long output. It only uses the public LAP JSON-RPC surface over the Unix
socket plus /proc for process CPU/RSS.
"""

from __future__ import annotations

import argparse
import json
import socket
import time

HELLO = {"protocol": "libliui-agency/0.3", "profile": "agent"}


class Conn:
    def __init__(self, path: str) -> None:
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(20)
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


def proc_cpu_seconds(pid: int) -> float:
    with open(f"/proc/{pid}/stat", encoding="ascii") as handle:
        fields = handle.read().split()
    return (int(fields[13]) + int(fields[14])) / 100.0


def proc_rss_kb(pid: int) -> int:
    with open(f"/proc/{pid}/status", encoding="ascii") as handle:
        for line in handle:
            if line.startswith("VmRSS:"):
                return int(line.split()[1])
    return 0


def proc_hwm_kb(pid: int) -> int:
    with open(f"/proc/{pid}/status", encoding="ascii") as handle:
        for line in handle:
            if line.startswith("VmHWM:"):
                return int(line.split()[1])
    return 0


def measure_cpu_percent(pid: int, seconds: float) -> float:
    start_cpu = proc_cpu_seconds(pid)
    start = time.monotonic()
    time.sleep(seconds)
    elapsed = time.monotonic() - start
    return (proc_cpu_seconds(pid) - start_cpu) / elapsed * 100.0


def status(conn: Conn) -> dict:
    return conn.call("command", {"name": "terminal.status", "args": {}})["result"]


def terminal_value(conn: Conn) -> str:
    for node in conn.call("observe.snapshot", {})["nodes"]:
        if node["id"] == "litty.terminal":
            return node["value"]
    raise RuntimeError("litty.terminal missing from snapshot")


def wait_visible(conn: Conn, marker: str, timeout: float = 120.0) -> float:
    start = time.monotonic()
    while time.monotonic() - start < timeout:
        if marker in terminal_value(conn):
            return time.monotonic() - start
        time.sleep(0.01)
    raise RuntimeError(f"timed out waiting for {marker!r}")


def last_line(value: str) -> str:
    lines = [line for line in value.split("\n") if line.strip()]
    return lines[-1] if lines else ""


def percentile(values: list[float], p: float) -> float:
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, max(0, round(p * (len(ordered) - 1))))]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--socket", required=True)
    parser.add_argument("--pid", type=int, default=0,
                        help="litty pid for CPU/RSS metrics (optional)")
    args = parser.parse_args()
    pid = args.pid

    print(f"# litty LAP benchmark ({time.strftime('%Y-%m-%d %H:%M:%S')})")
    if pid:
        print(f"rss_start_kb={proc_rss_kb(pid)}")
        print(f"idle_cpu_no_client={measure_cpu_percent(pid, 4.0):.2f}%")

    conn = Conn(args.socket)
    hello_start = time.monotonic()
    conn.call("session.hello", HELLO)
    print(f"hello_ms={(time.monotonic() - hello_start) * 1000:.1f}")
    time.sleep(0.3)
    if pid:
        print(f"idle_cpu_connected={measure_cpu_percent(pid, 3.0):.2f}%")

    status_latency: list[float] = []
    for _ in range(30):
        start = time.monotonic()
        status(conn)
        status_latency.append((time.monotonic() - start) * 1000.0)
    print("terminal_status_ms "
          f"p50={percentile(status_latency, 0.5):.1f} "
          f"p95={percentile(status_latency, 0.95):.1f} "
          f"max={max(status_latency):.1f}")

    baseline = terminal_value(conn)
    if "q" in last_line(baseline):
        raise RuntimeError("prompt contains q; key latency probe would be ambiguous")
    key_latency: list[float] = []
    for _ in range(15):
        for phase in ("press", "release"):
            conn.call("input.inject", {"event": {
                "type": "key", "phase": phase, "keysym": 0x71, "text": "q"}})
        start = time.monotonic()
        while time.monotonic() - start < 2.0:
            if "q" in last_line(terminal_value(conn)):
                break
        key_latency.append((time.monotonic() - start) * 1000.0)
        for phase in ("press", "release"):
            conn.call("input.inject", {"event": {
                "type": "key", "phase": phase, "keysym": 0xff08}})
        time.sleep(0.05)
    print("key_echo_ms "
          f"p50={percentile(key_latency, 0.5):.1f} "
          f"p95={percentile(key_latency, 0.95):.1f} "
          f"max={max(key_latency):.1f}")

    for lines in (100000, 500000):
        marker = f"SEQ-DONE-{lines + 1}"
        # The shell expands the arithmetic expression, so the echoed command
        # line does not contain the literal marker.
        command = f"seq 1 {lines}; echo SEQ-DONE-$(({lines} + 1))"
        before_rss = proc_rss_kb(pid) if pid else 0
        before_cpu = proc_cpu_seconds(pid) if pid else 0.0
        start = time.monotonic()
        conn.call("command", {"name": "terminal.run", "args": {"command": command}})
        wait_visible(conn, marker)
        elapsed = time.monotonic() - start
        st = status(conn)
        line = f"seq_lines={lines} elapsed={elapsed:.2f}s "
        line += f"lines_per_s={lines / elapsed:.0f} "
        line += f"scrollback={st['scrollback_rows']} total_rows={st['total_rows']} "
        if pid:
            line += (f"cpu={proc_cpu_seconds(pid) - before_cpu:.2f}s "
                     f"rss_kb={before_rss}->{proc_rss_kb(pid)}")
        print(line)

    # Long-ish continuous output for RSS stability and scrollback behaviour.
    before_rss = proc_rss_kb(pid) if pid else 0
    conn.call("command", {"name": "terminal.run", "args": {
        "command": "for i in $(seq 1 80); do seq 1 8000; sleep 0.05; done; "
                   "echo LONGRUN-$((76 + 1))"}})
    start = time.monotonic()
    max_rss = before_rss
    while True:
        if pid:
            max_rss = max(max_rss, proc_rss_kb(pid))
        if "LONGRUN-77" in terminal_value(conn):
            break
        if time.monotonic() - start > 120:
            raise RuntimeError("long output did not finish")
        time.sleep(0.25)
    elapsed = time.monotonic() - start
    time.sleep(1.0)
    st = status(conn)
    line = (f"longrun_lines=640000 elapsed={elapsed:.2f}s "
            f"scrollback={st['scrollback_rows']} total_rows={st['total_rows']} ")
    if pid:
        line += (f"rss_start_kb={before_rss} rss_max_kb={max_rss} "
                 f"rss_final_kb={proc_rss_kb(pid)} hwm_kb={proc_hwm_kb(pid)}")
    print(line)
    if pid:
        print(f"idle_cpu_after={measure_cpu_percent(pid, 3.0):.2f}%")
    print("done")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
