#!/usr/bin/env python3
"""End-to-end QEMU ATA PIO persistence, cold-reboot, power-loss & corruption tests for Mehta OS."""

import json
import os
import select
import subprocess
import tempfile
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


def launch_qemu(disk_path=None):
    cmd = [
        "qemu-system-i386",
        "-kernel", KERNEL,
        "-m", "64M",
        "-nographic",
        "-no-reboot",
    ]
    if disk_path is not None:
        cmd.extend(["-drive", f"file={disk_path},format=raw,index=0,media=disk"])
    return subprocess.Popen(
        cmd,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        bufsize=0,
    )


def halt_qemu(proc):
    if proc.poll() is not None:
        return
    try:
        send_cmd(proc, "halt", wait_prompt=False)
        proc.wait(timeout=3.0)
    except (subprocess.TimeoutExpired, BrokenPipeError, OSError):
        proc.terminate()
        try:
            proc.wait(timeout=2.0)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()


def flip_byte(path, offset):
    with open(path, "r+b") as f:
        f.seek(offset)
        b = f.read(1)
        assert len(b) == 1
        f.seek(offset)
        f.write(bytes([b[0] ^ 0xFF]))
        f.flush()


def main():
    assert os.path.exists(KERNEL), f"Kernel not found: {KERNEL}"

    with tempfile.NamedTemporaryFile(prefix="mehta-ata-", suffix=".img", delete=False) as tf:
        disk_path = tf.name
        tf.truncate(1024 * 1024)  # 1 MiB raw disk (2048 sectors)

    max_payload = "M" * 1023
    ml_wire = r'hello\nmehta\t"ata"\\ok'
    ml_expected = 'hello\nmehta\t"ata"\\ok'

    try:
        # --- Boot 1: Format blank ATA disk & persist mutations (incl. 1023B max file & overwrite) ---
        proc = launch_qemu(disk_path)
        try:
            boot1 = read_until(proc, PROMPT)
            assert "ATA PIO Disk" in boot1 and "Persistent VFS" in boot1, f"Missing ATA boot markers:\n{boot1}"
            assert "KERNEL PANIC" not in boot1

            sto1 = abi_json(proc, "storage")
            assert sto1["ok"] is True
            assert sto1["data"]["backend"] == "ata", f"Expected ata: {sto1}"
            assert sto1["data"]["persistent"] is True, f"Expected persistent=true: {sto1}"
            assert sto1["data"]["writable"] is True

            assert abi_json(proc, "mkdir /home/m3")["ok"] is True
            assert abi_json(proc, f"write /home/m3/note.txt {ml_wire}")["ok"] is True
            assert abi_json(proc, f"write /home/m3/max.txt {max_payload}")["ok"] is True
            assert abi_json(proc, "write /home/m3/over.txt v1")["ok"] is True
            assert abi_json(proc, "write /home/m3/over.txt v2_updated")["ok"] is True
            assert abi_json(proc, "write /tmp/delete_me.txt bye")["ok"] is True
            assert abi_json(proc, "rm /tmp/delete_me.txt")["ok"] is True

            before = abi_json(proc, "storage")
            assert before["abi"] == "1.3"
            assert before["data"]["fs"] == "mehtafs-v1"
            assert before["data"]["sectors_total"] == 145
            synced = abi_json(proc, "sync")
            assert synced["ok"] is True and synced["abi"] == "1.3", synced
            assert synced["data"]["backend"] == "ata" and synced["data"]["flushed"] is True
            assert synced["data"]["sectors_written"] == 145
            assert synced["data"]["generation"] == before["data"]["generation"] + 1
            after = abi_json(proc, "storage")["data"]
            assert after["generation"] == synced["data"]["generation"]
            assert after["last_sync_ms"] == synced["data"]["sync_ms"]
            assert after["dirty"] is False and after["last_error"] == ""
            assert abi_json(proc, "status")["data"]["storage"] == {
                "backend": "ata", "persistent": True, "dirty": False
            }
            events = abi_json(proc, "events")["data"]
            assert any(e["kind"] == "vfs.sync" and e["detail"] == "ata" for e in events)
            sync_generation = synced["data"]["generation"]
            print("[PASS] 1. Boot #1: ATA PIO detected, MehtaFS v1 formatted, multiline + 1023B + overwrite + rm persisted")
        finally:
            halt_qemu(proc)

        # --- Boot 2: Cold reboot with SAME disk image & verify byte-for-byte survival ---
        proc = launch_qemu(disk_path)
        try:
            boot2 = read_until(proc, PROMPT)
            assert "ATA PIO Disk" in boot2 and "Persistent VFS" in boot2, f"Missing ATA boot markers on reboot:\n{boot2}"
            assert "KERNEL PANIC" not in boot2

            sto2 = abi_json(proc, "storage")
            assert sto2["data"]["generation"] == sync_generation
            assert sto2["data"]["last_sync_ms"] == 0
            assert sto2["ok"] is True and sto2["data"]["backend"] == "ata" and sto2["data"]["persistent"] is True

            c_ml = abi_json(proc, "cat /home/m3/note.txt")
            assert c_ml["ok"] is True and c_ml["data"]["content"] == ml_expected, f"Multiline mismatch: {c_ml}"

            c_max = abi_json(proc, "cat /home/m3/max.txt")
            assert c_max["ok"] is True and c_max["data"]["content"] == max_payload, f"1023B mismatch: len={len(c_max.get('data',{}).get('content',''))}"

            c_over = abi_json(proc, "cat /home/m3/over.txt")
            assert c_over["ok"] is True and c_over["data"]["content"] == "v2_updated", f"Overwrite mismatch: {c_over}"

            rm_res = abi_json(proc, "cat /tmp/delete_me.txt")
            assert rm_res["ok"] is False and rm_res["error"]["code"] == "ENOENT"

            # Write a file then simulate hard power loss (SIGKILL without halt)
            assert abi_json(proc, "write /home/m3/crash.txt survived_sigkill")["ok"] is True
            proc.kill()
            proc.wait(timeout=3.0)
            print("[PASS] 2. Boot #2 (cold reboot): multiline + 1023B + overwrite + rm survived; hard SIGKILL power-loss injected")
        finally:
            halt_qemu(proc)

        # --- Boot 3: Post-SIGKILL power-loss survival check ---
        proc = launch_qemu(disk_path)
        try:
            boot3 = read_until(proc, PROMPT)
            assert "ATA PIO Disk" in boot3 and "Persistent VFS" in boot3
            assert "KERNEL PANIC" not in boot3

            c_crash = abi_json(proc, "cat /home/m3/crash.txt")
            assert c_crash["ok"] is True and c_crash["data"]["content"] == "survived_sigkill", f"Power-loss file missing: {c_crash}"
            c_ml2 = abi_json(proc, "cat /home/m3/note.txt")
            assert c_ml2["ok"] is True and c_ml2["data"]["content"] == ml_expected
            print("[PASS] 3. Boot #3 (post-SIGKILL power loss): /home/m3/crash.txt & prior state survived cleanly")
        finally:
            halt_qemu(proc)

        # --- Boot 4: Corrupt superblock (LBA 0) -> graceful auto-reformat, 0 panics ---
        flip_byte(disk_path, 0)  # corrupt MehtaFS magic at byte 0 of LBA 0
        proc = launch_qemu(disk_path)
        try:
            boot4 = read_until(proc, PROMPT)
            assert "ATA PIO Disk" in boot4 and "Persistent VFS" in boot4
            assert "KERNEL PANIC" not in boot4

            sto4 = abi_json(proc, "storage")
            assert sto4["ok"] is True and sto4["data"]["backend"] == "ata" and sto4["data"]["persistent"] is True
            ver4 = abi_json(proc, "cat /etc/version")
            assert ver4["ok"] is True and "Mehta OS" in ver4["data"]["content"]
            # Old pre-corruption file should be gone after clean reformat, and new writes must work
            old4 = abi_json(proc, "cat /home/m3/note.txt")
            assert old4["ok"] is False and old4["error"]["code"] == "ENOENT"
            assert abi_json(proc, "write /tmp/post_corrupt.txt fresh")["ok"] is True
            print("[PASS] 4. Boot #4 (corrupt superblock LBA 0): 0 panics, clean reformat + writable ATA restored")
        finally:
            halt_qemu(proc)

        # --- Boot 5: Corrupt node sector (LBA 1) -> graceful CRC rejection/recovery, 0 panics ---
        flip_byte(disk_path, 512 + 16)  # flip byte inside node table (LBA 1)
        proc = launch_qemu(disk_path)
        try:
            boot5 = read_until(proc, PROMPT)
            assert "ATA PIO Disk" in boot5 and "Persistent VFS" in boot5
            assert "KERNEL PANIC" not in boot5

            sto5 = abi_json(proc, "storage")
            assert sto5["ok"] is True and sto5["data"]["backend"] == "ata" and sto5["data"]["persistent"] is True
            ver5 = abi_json(proc, "cat /etc/version")
            assert ver5["ok"] is True and "Mehta OS" in ver5["data"]["content"]
            print("[PASS] 5. Boot #5 (corrupt node sector LBA 1): 0 panics, CRC mismatch handled cleanly")
        finally:
            halt_qemu(proc)

        # --- Boot 6: No disk attached -> clean fallback to ramfs ---
        proc = launch_qemu(disk_path=None)
        try:
            boot6 = read_until(proc, PROMPT)
            assert "In-Memory VFS" in boot6, f"Expected ramfs fallback banner:\n{boot6}"
            assert "KERNEL PANIC" not in boot6

            sto6 = abi_json(proc, "storage")
            assert sto6["ok"] is True
            assert sto6["data"]["backend"] == "ramfs", f"Expected ramfs fallback: {sto6}"
            assert sto6["data"]["persistent"] is False
            assert sto6["data"]["fs"] == "ramfs"
            assert sto6["data"]["generation"] == 0 and sto6["data"]["sectors_total"] == 0
            assert sto6["data"]["dirty"] is False and sto6["data"]["last_error"] == ""
            assert sto6["data"]["last_sync_ms"] == 0
            assert abi_json(proc, "status")["data"]["storage"] == {
                "backend": "ramfs", "persistent": False, "dirty": False
            }
            synced6 = abi_json(proc, "sync")
            assert synced6["ok"] is True
            assert synced6["data"] == {
                "backend": "ramfs", "flushed": False, "generation": 0,
                "sectors_written": 0, "sync_ms": 0
            }
            events6 = abi_json(proc, "events")["data"]
            assert any(e["kind"] == "vfs.sync" and e["detail"] == "ramfs" for e in events6)
            print("[PASS] 6. Boot #6 (no disk): clean fallback to ramfs (persistent=false)")
        finally:
            halt_qemu(proc)

        print("=== ALL ATA PIO PERSISTENCE TESTS PASSED (6/6 boots, 0 panics) ===")
    finally:
        if os.path.exists(disk_path):
            os.unlink(disk_path)


if __name__ == "__main__":
    main()
