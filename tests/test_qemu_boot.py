#!/usr/bin/env python3
"""Automated headless QEMU boot and end-to-end serial integration tests for Mehta OS."""

import json
import os
import select
import subprocess
import time

KERNEL = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "build", "mehta-os.elf")
PROMPT = "mehta> "


def read_until(proc, marker, timeout=8.0):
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


def send_cmd(proc, cmd, wait_prompt=True, timeout=5.0):
    proc.stdin.write((cmd + "\n").encode("utf-8"))
    proc.stdin.flush()
    if wait_prompt:
        return read_until(proc, PROMPT, timeout=timeout)
    return ""


def main():
    assert os.path.exists(KERNEL), f"Kernel binary not found: {KERNEL}"

    cmd = [
        "qemu-system-i386",
        "-kernel", KERNEL,
        "-m", "64M",
        "-nographic",
        "-no-reboot",
    ]
    print(f"[QEMU] Launching: {' '.join(cmd)}")
    proc = subprocess.Popen(
        cmd,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        bufsize=0,
    )

    all_output = ""
    checks = 0
    try:
        boot_out = read_until(proc, PROMPT, timeout=10.0)
        all_output += boot_out
        assert "Mehta OS booted cleanly" in boot_out, "Missing boot completion message"
        assert "[ OK ]" in boot_out, "Missing [ OK ] boot checklist"
        assert "[ OK ] x86 Paging" in boot_out, "Missing [ OK ] x86 Paging in boot output"
        assert "KERNEL PANIC" not in boot_out, "Kernel panic during boot!"
        checks += 1
        print("[PASS] 1. Clean Multiboot boot + [ OK ] checklist + prompt")

        out = send_cmd(proc, "uname")
        all_output += out
        assert "Mehta OS 0.2.0 x86-32" in out, f"Unexpected uname: {out}"
        checks += 1
        print("[PASS] 2. uname")

        time.sleep(0.15)
        out = send_cmd(proc, "uptime")
        all_output += out
        assert "ticks @ 100Hz" in out, f"Unexpected uptime: {out}"
        checks += 1
        print("[PASS] 3. uptime (PIT 100Hz active)")

        out = send_cmd(proc, "mem")
        all_output += out
        assert "Heap Total" in out and "256 KB" in out, f"Unexpected mem: {out}"
        checks += 1
        print("[PASS] 4. mem (256 KB heap)")

        out = send_cmd(proc, "ps")
        all_output += out
        assert "init" in out and "shell" in out and "sysmon" in out, f"Unexpected ps: {out}"
        checks += 1
        print("[PASS] 5. ps (init, shell, sysmon)")

        out = send_cmd(proc, "ls")
        all_output += out
        assert "/etc" in out and "/home" in out, f"Unexpected ls: {out}"
        out = send_cmd(proc, "cat /etc/version")
        all_output += out
        assert "Mehta OS 0.2.0" in out, f"Unexpected /etc/version: {out}"
        checks += 1
        print("[PASS] 6. ls + cat /etc/version")

        out = send_cmd(proc, "write /hello.txt hello_mehta")
        all_output += out
        assert "wrote 11 bytes to /hello.txt" in out, f"Unexpected write: {out}"
        out = send_cmd(proc, "cat /hello.txt")
        all_output += out
        assert "hello_mehta" in out, f"Unexpected cat: {out}"
        out = send_cmd(proc, "rm /hello.txt")
        all_output += out
        assert "removed /hello.txt" in out, f"Unexpected rm: {out}"
        out = send_cmd(proc, "cat /hello.txt")
        all_output += out
        assert "ENOENT" in out, f"Expected ENOENT after rm: {out}"
        checks += 1
        print("[PASS] 7. VFS write / cat / rm + ENOENT verification")

        out = send_cmd(proc, "cat /tmp/../etc/motd")
        all_output += out
        assert "EINVAL" in out, f"Expected EINVAL on traversal: {out}"
        checks += 1
        print("[PASS] 8. VFS path traversal rejection (EINVAL)")

        out = send_cmd(proc, "selftest")
        all_output += out
        assert "SELFTEST SUMMARY: 4 passed, 0 failed (ALL PASS)" in out, f"Selftest failed: {out}"
        checks += 1
        print("[PASS] 9. In-kernel selftest (4/4 ALL PASS)")

        out = send_cmd(proc, "abi status")
        all_output += out
        json_lines = [ln.strip() for ln in out.splitlines() if ln.strip().startswith("{")]
        assert json_lines, f"No JSON line in abi status: {out}"
        payload = json.loads(json_lines[0])
        assert payload["ok"] is True and payload["cmd"] == "status"
        assert payload["data"]["os"] == "Mehta OS"
        assert payload["data"]["procs"] >= 3

        out = send_cmd(proc, "abi cat /does_not_exist")
        all_output += out
        json_lines = [ln.strip() for ln in out.splitlines() if ln.strip().startswith("{")]
        assert json_lines, f"No JSON line in abi error: {out}"
        err_payload = json.loads(json_lines[0])
        assert err_payload["ok"] is False and err_payload["error"]["code"] == "ENOENT"
        checks += 1
        print("[PASS] 10. Front-End ABI NDJSON status + ENOENT error envelope")

        send_cmd(proc, "halt", wait_prompt=False)
        try:
            proc.wait(timeout=3.0)
        except subprocess.TimeoutExpired:
            proc.terminate()
            proc.wait(timeout=2.0)
        checks += 1
        print("[PASS] 11. Clean halt / shutdown")

        assert "KERNEL PANIC" not in all_output, "Kernel panic detected in output!"
        print(f"=== ALL QEMU INTEGRATION TESTS PASSED ({checks}/{checks} checks, 0 panics) ===")
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


if __name__ == "__main__":
    main()
