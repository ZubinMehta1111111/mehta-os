#!/usr/bin/env python3
"""End-to-end tests for the Mehta OS desktop front end.

Starts frontend/server.py on a free local port (which boots a fresh Mehta OS
kernel in QEMU), then exercises the desktop UI and every live kernel API
endpoint over HTTP. Python 3 standard library only.
"""

import json
import os
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
SERVER = os.path.join(PROJECT, "frontend", "server.py")
KERNEL = os.path.join(PROJECT, "build", "mehta-os.elf")

passed = 0
failed = 0


def check(name, cond, detail=""):
    global passed, failed
    if cond:
        passed += 1
        print("[PASS] %s" % name)
    else:
        failed += 1
        print("[FAIL] %s %s" % (name, detail))


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def req(base, path, body=None, timeout=15):
    data = None
    headers = {}
    method = "GET"
    if body is not None:
        data = json.dumps(body).encode()
        headers["Content-Type"] = "application/json"
        method = "POST"
    r = urllib.request.Request(base + path, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(r, timeout=timeout) as resp:
            raw = resp.read()
            ctype = resp.headers.get("Content-Type", "")
            return resp.status, (json.loads(raw) if "json" in ctype else raw.decode("utf-8", "replace"))
    except urllib.error.HTTPError as e:
        raw = e.read()
        try:
            return e.code, json.loads(raw)
        except ValueError:
            return e.code, raw.decode("utf-8", "replace")


def main():
    if not os.path.exists(KERNEL):
        subprocess.check_call(["make", "-C", PROJECT])
    port = free_port()
    base = "http://127.0.0.1:%d" % port
    disk = tempfile.NamedTemporaryFile(prefix="mehta-e2e-", suffix=".img", delete=False)
    disk.truncate(1024 * 1024)
    disk.close()
    proc = subprocess.Popen([sys.executable, SERVER, "--port", str(port), "--disk", disk.name],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            start_new_session=True)
    try:
        # wait for server
        deadline = time.time() + 25
        up = False
        while time.time() < deadline:
            if proc.poll() is not None:
                break
            try:
                st, _ = req(base, "/api/health", timeout=5)
                up = True
                break
            except Exception:
                time.sleep(0.3)
        if not up:
            out = proc.stdout.read().decode(errors="replace") if proc.poll() is not None else ""
            check("front-end server started", False, out)
            return 1

        # 1. Desktop UI
        st, html = req(base, "/")
        check("GET / serves desktop UI (200, Mehta OS title)",
              st == 200 and isinstance(html, str) and "<title>Mehta OS 0.2.0" in html,
              "status=%s" % st)
        for asset, needle in (("/style.css", ".window"), ("/app.js", "/api/shell")):
            st, body = req(base, asset)
            check("GET %s served" % asset, st == 200 and needle in body, "status=%s" % st)
        check("UI contains Terminal, Files, System Monitor, ABI Inspector",
              all(x in html for x in ("Terminal", "Files", "System Monitor", "ABI Inspector")))

        # 2. Health
        st, h = req(base, "/api/health")
        check("/api/health kernel connected", st == 200 and h.get("connected") is True and h.get("os") == "Mehta OS",
              "%s %s" % (st, h))
        check("/api/health reports uptime", isinstance(h.get("uptime_ms"), int) and h["uptime_ms"] > 0, str(h))
        st, bl = req(base, "/api/bootlog")
        bl_text = bl.get("boot_log", "") if isinstance(bl, dict) else str(bl)
        check("/api/bootlog includes [ OK ] x86 Paging", st == 200 and "[ OK ] x86 Paging" in bl_text, bl_text[:200])

        # 3. Status / mem / ps
        st, s = req(base, "/api/status")
        d = s.get("data", {}) if isinstance(s, dict) else {}
        check("/api/status (abi status) Mehta OS 0.2.0",
              st == 200 and s.get("ok") and d.get("os") == "Mehta OS" and d.get("version") == "0.2.0" and d.get("abi", s.get("abi")) in ("1.0", "1.1", "1.2", "1.3"),
              str(s))
        st, m = req(base, "/api/mem")
        check("/api/mem (abi mem) 256 KB heap", st == 200 and m.get("ok") and m["data"]["total"] == 262144, str(m))
        st, p = req(base, "/api/ps")
        names = [x["name"] for x in p.get("data", [])] if isinstance(p, dict) else []
        check("/api/ps (abi ps) init/shell/sysmon", st == 200 and {"init", "shell", "sysmon"} <= set(names), str(p))

        # 4. ls / stat / cat
        st, ls = req(base, "/api/ls?path=/")
        paths = [x["path"] for x in ls.get("data", [])] if isinstance(ls, dict) else []
        check("/api/ls / lists /etc /home /tmp", st == 200 and {"/etc", "/home", "/tmp"} <= set(paths), str(ls))
        st, ls = req(base, "/api/ls?path=/etc")
        paths = [x["path"] for x in ls.get("data", [])] if isinstance(ls, dict) else []
        check("/api/ls /etc lists motd + version", {"/etc/motd", "/etc/version"} <= set(paths), str(ls))
        st, c = req(base, "/api/cat?path=/etc/version")
        check("/api/cat /etc/version", st == 200 and "Mehta OS 0.2.0" in c["data"]["content"], str(c))
        st, c = req(base, "/api/cat?path=/etc/motd")
        check("/api/cat /etc/motd", st == 200 and "Welcome to Mehta OS v0.2.0" in c["data"]["content"], str(c))

        # 5. mkdir / write / read-back / rm
        st, r = req(base, "/api/mkdir", {"path": "/tmp/e2e"})
        check("/api/mkdir /tmp/e2e", st == 200 and r.get("ok"), str(r))
        marker = "mehta desktop e2e %d" % int(time.time())
        st, r = req(base, "/api/write", {"path": "/tmp/e2e/note.txt", "content": marker})
        check("/api/write /tmp/e2e/note.txt", st == 200 and r.get("ok") and r["data"]["bytes"] == len(marker), str(r))
        st, c = req(base, "/api/cat?path=/tmp/e2e/note.txt")
        check("written file immediately readable via /api/cat", st == 200 and c["data"]["content"] == marker, str(c))
        st, sh = req(base, "/api/shell", {"cmd": "cat /tmp/e2e/note.txt"})
        check("written file immediately readable via shell cat (/api/shell)",
              st == 200 and sh.get("ok") and marker in sh.get("output", ""), str(sh))
        st, ls = req(base, "/api/ls?path=/tmp/e2e")
        check("/api/ls /tmp/e2e shows note.txt", any(x["path"] == "/tmp/e2e/note.txt" for x in ls.get("data", [])), str(ls))
        st, r = req(base, "/api/rm", {"path": "/tmp/e2e/note.txt"})
        check("/api/rm file", st == 200 and r.get("ok"), str(r))
        st, c = req(base, "/api/cat?path=/tmp/e2e/note.txt")
        check("cat after rm returns ENOENT", st == 400 and c.get("ok") is False and c["error"]["code"] == "ENOENT", str(c))
        st, r = req(base, "/api/rm", {"path": "/tmp/e2e"})
        check("/api/rm directory", st == 200 and r.get("ok"), str(r))

        # 6. shell
        st, sh = req(base, "/api/shell", {"cmd": "selftest"})
        check("/api/shell selftest passes 4/4",
              st == 200 and "SELFTEST SUMMARY: 4 passed, 0 failed (ALL PASS)" in sh.get("output", ""), str(sh))
        st, sh = req(base, "/api/shell", {"cmd": "uname"})
        check("/api/shell uname", st == 200 and "Mehta OS 0.2.0" in sh.get("output", ""), str(sh))
        st, sh = req(base, "/api/shell", {"cmd": "help"})
        check("/api/shell help", st == 200 and "selftest" in sh.get("output", "") and "abi <cmd>" in sh.get("output", ""), str(sh))
        st, sh = req(base, "/api/shell", {"cmd": "abi status"})
        check("/api/shell abi status returns NDJSON", st == 200 and sh.get("abi_response", {}).get("data", {}).get("os") == "Mehta OS", str(sh))

        # 7. error handling + events + traffic
        st, c = req(base, "/api/cat?path=/etc/../etc/motd")
        check("path traversal rejected with EINVAL", st == 400 and c["error"]["code"] == "EINVAL", str(c))
        st, ev = req(base, "/api/events")
        kinds = [e["kind"] for e in ev.get("data", [])] if isinstance(ev, dict) else []
        check("/api/events includes boot + vfs.write", "boot" in kinds and "vfs.write" in kinds, str(ev))
        st, tr = req(base, "/api/traffic")
        texts = [e["text"] for e in tr.get("events", [])]
        check("/api/traffic records NDJSON TX/RX", "abi status" in texts and any(t.startswith('{"ok":true') for t in texts), "")

        # 8. concurrency: parallel requests are serialized safely
        import concurrent.futures
        with concurrent.futures.ThreadPoolExecutor(8) as ex:
            results = list(ex.map(lambda i: req(base, "/api/status" if i % 2 else "/api/ps"), range(16)))
        check("16 concurrent API requests all succeed", all(st == 200 and b.get("ok") for st, b in results))

        st, h = req(base, "/api/health")
        check("/api/health still 200 after suite", st == 200 and h.get("connected") is True)
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=8)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
        try:
            os.unlink(disk.name)
        except OSError:
            pass

    total = passed + failed
    print("=== FRONTEND E2E: %d/%d passed, %d failed ===" % (passed, total, failed))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
