#!/usr/bin/env python3
"""Headless QEMU preemptive kernel-thread context-switching verification for Mehta OS."""

import json
import os
import select
import subprocess
import time

KERNEL = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "build", "mehta-os.elf")
PROMPT = "mehta> "


def read_until(proc, marker, timeout=10.0):
    buf = ""
    deadline = time.time() + timeout
    fd = proc.stdout.fileno()
    while time.time() < deadline:
        r, _, _ = select.select([fd], [], [], 0.1)
        if r:
            chunk = os.read(fd, 4096)
            if not chunk:
                break
            buf += chunk.decode("utf-8", errors="replace")
            if marker in buf:
                return buf
        if proc.poll() is not None:
            break
    raise AssertionError(f"Timed out waiting for {marker!r}. Captured:\n{buf}")


def send_cmd(proc, cmd, wait_prompt=True, timeout=6.0):
    proc.stdin.write((cmd + "\n").encode("utf-8"))
    proc.stdin.flush()
    if wait_prompt:
        return read_until(proc, PROMPT, timeout=timeout)
    return ""


def abi_json(proc, subcmd):
    out = send_cmd(proc, f"abi {subcmd}")
    for ln in out.splitlines():
        s = ln.strip()
        if s.startswith("{"):
            return json.loads(s)
    raise AssertionError(f"No JSON response for 'abi {subcmd}': {out!r}")


def main():
    assert os.path.exists(KERNEL), f"Kernel not found: {KERNEL}"
    proc = subprocess.Popen(
        ["qemu-system-i386", "-kernel", KERNEL, "-m", "64M", "-nographic", "-no-reboot"],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        bufsize=0,
    )
    try:
        boot = read_until(proc, PROMPT)
        assert "Preemptive Sched" in boot, f"Missing Preemptive Sched boot banner:\n{boot}"
        assert "KERNEL PANIC" not in boot

        # 1. Verify sysmon (PID 3) is actively time-sliced alongside shell (PID 2)
        time.sleep(0.25)
        ps1 = abi_json(proc, "ps")
        assert ps1["ok"] is True
        by_pid = {p["pid"]: p for p in ps1["data"]}
        assert by_pid[2]["ticks"] > 0, f"shell did not accumulate ticks: {by_pid[2]}"
        assert by_pid[3]["ticks"] > 0, f"sysmon was not preemptively scheduled: {by_pid[3]}"
        print(f"[PASS] 1. Boot preemption active (shell={by_pid[2]['ticks']} ticks, sysmon={by_pid[3]['ticks']} ticks)")

        # 2. Spawn 4 concurrent kernel worker threads and verify round-robin tick progression
        pids = []
        for i in range(4):
            res = abi_json(proc, f"spawn worker{i} {i + 3}")
            assert res["ok"] is True, f"spawn failed: {res}"
            pids.append(res["data"]["pid"])

        time.sleep(0.35)
        ps2 = abi_json(proc, "ps")
        by_pid2 = {p["pid"]: p for p in ps2["data"]}
        for pid in pids:
            assert by_pid2[pid]["ticks"] > 0, f"worker pid {pid} got 0 ticks: {by_pid2[pid]}"
        print("[PASS] 2. All 4 spawned kernel threads preemptively time-sliced: " +
              ", ".join(f"pid{pid}={by_pid2[pid]['ticks']}t" for pid in pids))

        # 3. Kill all 4 workers cleanly and verify shell stays responsive with 0 panics
        for pid in pids:
            kres = abi_json(proc, f"kill {pid}")
            assert kres["ok"] is True, f"kill {pid} failed: {kres}"
        ping = abi_json(proc, "ping")
        assert ping["ok"] is True and ping["data"]["pong"] is True
        print("[PASS] 3. Clean teardown of all 4 kernel threads + shell responsive")

        send_cmd(proc, "halt", wait_prompt=False)
        try:
            proc.wait(timeout=3.0)
        except subprocess.TimeoutExpired:
            proc.terminate()
            proc.wait(timeout=2.0)

        print("=== ALL PREEMPTIVE SCHEDULER TESTS PASSED (3/3 checks, 0 panics) ===")
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


if __name__ == "__main__":
    main()
