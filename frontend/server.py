#!/usr/bin/env python3
"""Mehta OS desktop front-end bridge.

Serves the Mehta OS desktop UI and bridges HTTP API calls to a live
Mehta OS kernel running inside qemu-system-i386, speaking the NDJSON
v1.3 front-end ABI over the kernel's COM1 serial console.

Python 3 standard library only.
"""

import argparse
import collections
import json
import os
import re
import select
import signal
import subprocess
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

ROOT = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(ROOT)
KERNEL = os.path.join(PROJECT, "build", "mehta-os.elf")
DISK = os.path.join(PROJECT, "build", "mehta-disk.img")
PROMPT = "mehta> "
MAX_BODY_BYTES = 64 * 1024
ANSI_RE = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]|\x1bc|\x1b[()][0-9A-B]")

STATIC = {
    "/": ("index.html", "text/html; charset=utf-8"),
    "/index.html": ("index.html", "text/html; charset=utf-8"),
    "/style.css": ("style.css", "text/css; charset=utf-8"),
    "/app.js": ("app.js", "application/javascript; charset=utf-8"),
    "/m2-wm.css": ("m2-wm.css", "text/css; charset=utf-8"),
    "/m2-wm.js": ("m2-wm.js", "application/javascript; charset=utf-8"),
    "/m2-apps.css": ("m2-apps.css", "text/css; charset=utf-8"),
    "/m2-apps.js": ("m2-apps.js", "application/javascript; charset=utf-8"),
    "/m2-polish.css": ("m2-polish.css", "text/css; charset=utf-8"),
    "/m2-polish.js": ("m2-polish.js", "application/javascript; charset=utf-8"),
}

STATIC_PREFIXES = (
    ("/js/", ".js", "application/javascript; charset=utf-8"),
    ("/css/", ".css", "text/css; charset=utf-8"),
)


class KernelError(Exception):
    pass


class KernelBridge:
    """Owns the QEMU process and serializes all serial traffic with a lock."""

    def __init__(self, kernel=KERNEL, traffic_max=500, disk=DISK):
        self.kernel = kernel
        self.disk = disk
        self.lock = threading.RLock()
        self.proc = None
        self.buf = ""
        self.boot_log = ""
        self.started_at = None
        self.boots = 0
        self.traffic = collections.deque(maxlen=traffic_max)
        self.traffic_seq = 0
        self.commands = 0

    # ---------- lifecycle ----------
    def _log(self, direction, text):
        self.traffic_seq += 1
        self.traffic.append({
            "seq": self.traffic_seq,
            "t": round(time.time(), 3),
            "dir": direction,
            "text": text,
        })

    def start(self):
        with self.lock:
            self._start_locked()

    def _start_locked(self):
        if not os.path.exists(self.kernel):
            raise KernelError("kernel image not found: %s (run 'make')" % self.kernel)
        cmd = [
            "qemu-system-i386", "-kernel", self.kernel, "-m", "64M",
            "-display", "none", "-serial", "stdio", "-monitor", "none",
            "-no-reboot",
        ]
        if self.disk:
            disk_dir = os.path.dirname(self.disk)
            if disk_dir:
                os.makedirs(disk_dir, exist_ok=True)
            if not os.path.exists(self.disk):
                with open(self.disk, "wb") as df:
                    df.truncate(1024 * 1024)
            cmd.extend([
                "-drive",
                "file=%s,format=raw,index=0,media=disk" % self.disk,
            ])
        self.proc = subprocess.Popen(
            cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, bufsize=0, start_new_session=True,
        )
        self.buf = ""
        self.started_at = time.time()
        self.boots += 1
        self._log("sys", "QEMU started (pid %d), booting Mehta OS kernel" % self.proc.pid)
        out = self._read_until_prompt(timeout=15.0)
        self.boot_log = out
        self._log("sys", "Kernel booted, shell prompt ready")

    def stop(self):
        with self.lock:
            self._stop_locked()

    def _stop_locked(self):
        p = self.proc
        self.proc = None
        if p and p.poll() is None:
            try:
                p.stdin.write(b"halt\n")
                p.stdin.flush()
                p.wait(timeout=3)
            except Exception:
                try:
                    p.terminate()
                    p.wait(timeout=2)
                except Exception:
                    p.kill()
        if p:
            self._log("sys", "QEMU stopped")

    def alive(self):
        return self.proc is not None and self.proc.poll() is None

    def _ensure_locked(self):
        if not self.alive():
            if self.proc is not None:
                self._log("sys", "Kernel process exited; restarting QEMU")
            self._start_locked()

    # ---------- serial I/O ----------
    def _read_until_prompt(self, timeout=6.0):
        fd = self.proc.stdout.fileno()
        deadline = time.time() + timeout
        while True:
            clean = self._clean(self.buf)
            if clean.endswith(PROMPT):
                out, self.buf = self.buf, ""
                return self._clean(out)
            remaining = deadline - time.time()
            if remaining <= 0:
                raise KernelError("timed out waiting for kernel prompt; got: %r" % clean[-400:])
            r, _, _ = select.select([fd], [], [], min(remaining, 0.25))
            if r:
                chunk = os.read(fd, 65536)
                if not chunk:
                    raise KernelError("kernel serial closed (QEMU exited)")
                self.buf += chunk.decode("utf-8", errors="replace")
            elif self.proc.poll() is not None:
                raise KernelError("QEMU exited while waiting for output")

    @staticmethod
    def _clean(text):
        text = ANSI_RE.sub("", text)
        return text.replace("\r\n", "\n").replace("\r", "\n")

    def transact(self, line, timeout=6.0):
        """Send one line to the kernel shell and return its output text
        (echo and trailing prompt stripped)."""
        if "\n" in line or "\r" in line:
            raise KernelError("command must be a single line")
        with self.lock:
            self._ensure_locked()
            self._log("tx", line)
            try:
                self.proc.stdin.write((line + "\n").encode("utf-8"))
                self.proc.stdin.flush()
                raw = self._read_until_prompt(timeout=timeout)
            except (KernelError, OSError, BrokenPipeError) as e:
                self._log("sys", "serial error: %s" % e)
                raise KernelError(str(e))
            self.commands += 1
            body = raw
            if body.endswith(PROMPT):
                body = body[: -len(PROMPT)]
            # strip the echoed command line
            lines = body.split("\n")
            if lines and lines[0].strip() == line.strip():
                lines = lines[1:]
            body = "\n".join(lines).strip("\n")
            for ln in body.split("\n"):
                if ln.strip():
                    self._log("rx", ln)
            return body

    def abi(self, cmdline):
        """Run 'abi <cmdline>' and parse the NDJSON response envelope."""
        out = self.transact("abi " + cmdline)
        payload = None
        for ln in out.split("\n"):
            s = ln.strip()
            if s.startswith("{"):
                try:
                    payload = json.loads(s)
                except ValueError:
                    payload = None
        if payload is None:
            raise KernelError("no NDJSON response from kernel: %r" % out[-300:])
        return payload

    def shell(self, line):
        return self.transact(line)

    def traffic_since(self, since=0):
        with self.lock:
            return [e for e in self.traffic if e["seq"] > since]


BRIDGE = None


def _path_arg(qs, default=None):
    vals = qs.get("path")
    if not vals or not vals[0]:
        return default
    return vals[0]


def _check_token(value, name):
    if not isinstance(value, str) or not value:
        raise ValueError("%s required" % name)
    if any(c in value for c in " \t\r\n"):
        raise ValueError("%s must not contain whitespace" % name)
    if len(value) >= 64:
        raise ValueError("%s too long (max 63 chars)" % name)
    return value


def _check_content(value):
    if value is None:
        value = ""
    if not isinstance(value, str):
        raise ValueError("content must be a string")
    if len(value.encode("utf-8")) > 1023:
        raise ValueError("content exceeds VFS_DATA_MAX (1023 bytes)")
    escaped = (
        value.replace("\\", "\\\\")
        .replace("\n", "\\n")
        .replace("\r", "\\r")
        .replace("\t", "\\t")
        .replace('"', '\\"')
    )
    if len(escaped.encode("utf-8")) > 1960:
        raise ValueError("escaped content too long for one serial command")
    return escaped


def _parse_int(value, name):
    if isinstance(value, bool):
        raise ValueError("%s must be an integer" % name)
    if isinstance(value, int):
        return value
    if isinstance(value, str) and value.strip().lstrip("-").isdigit():
        return int(value.strip())
    raise ValueError("%s must be an integer" % name)


class Handler(BaseHTTPRequestHandler):
    server_version = "MehtaOSDesktop/0.2.0"
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        if os.environ.get("MEHTA_HTTP_LOG"):
            sys.stderr.write("%s - %s\n" % (self.address_string(), fmt % args))

    # ---------- helpers ----------
    def _send(self, code, body, ctype="application/json; charset=utf-8"):
        if isinstance(body, (dict, list)):
            data = json.dumps(body).encode("utf-8")
        elif isinstance(body, str):
            data = body.encode("utf-8")
        else:
            data = body
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header(
            "Content-Security-Policy",
            "default-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:",
        )
        self.end_headers()
        self.wfile.write(data)

    def _check_origin(self):
        origin = self.headers.get("Origin")
        if not origin:
            return
        parsed = urlparse(origin)
        if parsed.hostname not in ("127.0.0.1", "localhost"):
            raise PermissionError("cross-origin POST rejected")

    def _json_body(self):
        try:
            n = int(self.headers.get("Content-Length") or 0)
        except ValueError:
            raise ValueError("invalid Content-Length")
        if n < 0 or n > MAX_BODY_BYTES:
            raise ValueError("request body too large (max %d bytes)" % MAX_BODY_BYTES)
        if n == 0:
            return {}
        raw = self.rfile.read(n)
        try:
            obj = json.loads(raw.decode("utf-8"))
        except ValueError:
            raise ValueError("invalid JSON body")
        if not isinstance(obj, dict):
            raise ValueError("JSON body must be an object")
        return obj

    def _abi_reply(self, payload):
        self._send(200 if payload.get("ok") else 400, payload)

    def _handle_error(self, e):
        cmd_name = urlparse(self.path).path.rsplit("/", 1)[-1] or "bridge"
        if isinstance(e, PermissionError):
            self._send(403, {"ok": False, "abi": "1.3", "cmd": cmd_name, "error": {"code": "EPERM", "message": str(e)}})
        elif isinstance(e, ValueError):
            self._send(400, {"ok": False, "abi": "1.3", "cmd": cmd_name, "error": {"code": "EINVAL", "message": str(e)}})
        elif isinstance(e, KernelError):
            self._send(503, {"ok": False, "abi": "1.3", "cmd": cmd_name, "error": {"code": "EKERNEL", "message": str(e)}})
        else:
            self._send(500, {"ok": False, "abi": "1.3", "cmd": cmd_name, "error": {"code": "EINTERNAL", "message": str(e)}})

    # ---------- GET ----------
    def do_GET(self):
        u = urlparse(self.path)
        path, qs = u.path, parse_qs(u.query)
        try:
            if path in STATIC:
                fname, ctype = STATIC[path]
                with open(os.path.join(ROOT, fname), "rb") as f:
                    self._send(200, f.read(), ctype)
                return
            for prefix, ext, ctype in STATIC_PREFIXES:
                if path.startswith(prefix) and path.endswith(ext) and ".." not in path:
                    rel = path.lstrip("/")
                    full = os.path.realpath(os.path.join(ROOT, rel))
                    if full.startswith(os.path.realpath(ROOT) + os.sep) and os.path.isfile(full):
                        with open(full, "rb") as f:
                            self._send(200, f.read(), ctype)
                        return
            if path == "/favicon.ico":
                self._send(204, b"", "image/x-icon")
                return
            if not path.startswith("/api/"):
                self._send(404, {"ok": False, "error": {"code": "ENOENT", "message": "not found"}})
                return
            b = BRIDGE
            if path == "/api/health":
                connected = False
                uptime = None
                ping = None
                try:
                    ping = b.abi("ping")
                    connected = bool(ping.get("ok"))
                    uptime = ping.get("data", {}).get("uptime_ms")
                except KernelError:
                    connected = False
                self._send(200 if connected else 503, {
                    "ok": connected,
                    "connected": connected,
                    "kernel": "connected" if connected else "disconnected",
                    "os": "Mehta OS",
                    "version": "0.2.0",
                    "abi": (ping.get("abi") if isinstance(ping, dict) and ping.get("abi") else "1.3"),
                    "uptime_ms": uptime,
                    "qemu_pid": b.proc.pid if b.proc else None,
                    "server_pid": os.getpid(),
                    "boots": b.boots,
                    "commands": b.commands,
                    "transport": "qemu-system-i386 serial stdio pipe (NDJSON ABI v1.3)",
                })
            elif path == "/api/ping":
                self._abi_reply(b.abi("ping"))
            elif path == "/api/status":
                self._abi_reply(b.abi("status"))
            elif path == "/api/mem":
                self._abi_reply(b.abi("mem"))
            elif path == "/api/ps":
                self._abi_reply(b.abi("ps"))
            elif path == "/api/events":
                self._abi_reply(b.abi("events"))
            elif path == "/api/storage":
                self._abi_reply(b.abi("storage"))
            elif path == "/api/ai/status":
                self._abi_reply(b.abi("ai status"))
            elif path == "/api/ai/models":
                self._abi_reply(b.abi("ai models"))
            elif path == "/api/ls":
                p = _path_arg(qs, "/")
                _check_token(p, "path")
                self._abi_reply(b.abi("ls " + p))
            elif path == "/api/stat":
                p = _check_token(_path_arg(qs), "path")
                self._abi_reply(b.abi("stat " + p))
            elif path == "/api/cat":
                p = _check_token(_path_arg(qs), "path")
                self._abi_reply(b.abi("cat " + p))
            elif path == "/api/traffic":
                since = int((qs.get("since") or ["0"])[0])
                self._send(200, {"ok": True, "events": b.traffic_since(since)})
            elif path == "/api/bootlog":
                self._send(200, {"ok": True, "boot_log": b.boot_log})
            else:
                self._send(404, {"ok": False, "error": {"code": "ENOENT", "message": "unknown endpoint"}})
        except Exception as e:  # noqa
            self._handle_error(e)

    # ---------- POST ----------
    def do_POST(self):
        u = urlparse(self.path)
        path = u.path
        try:
            self._check_origin()
            body = self._json_body()
            b = BRIDGE
            if path == "/api/write":
                p = _check_token(body.get("path"), "path")
                content = _check_content(body.get("content"))
                cmd = "write " + p + ((" " + content) if content else "")
                if len(("abi " + cmd).encode("utf-8")) > 2046:
                    raise ValueError("command exceeds kernel serial line limit")
                self._abi_reply(b.abi(cmd))
            elif path == "/api/mkdir":
                p = _check_token(body.get("path"), "path")
                self._abi_reply(b.abi("mkdir " + p))
            elif path == "/api/rm":
                p = _check_token(body.get("path"), "path")
                self._abi_reply(b.abi("rm " + p))
            elif path == "/api/sync":
                self._abi_reply(b.abi("sync"))
            elif path == "/api/ai/run":
                model = _check_token(body.get("model"), "model")
                raw_inp = body.get("input", "")
                if not isinstance(raw_inp, str):
                    raise ValueError("input must be a string")
                inp = raw_inp.strip()
                if any(c in inp for c in ("\r", "\n", "\x00")):
                    raise ValueError("input contains forbidden control characters")
                cmd = "ai run " + model + ((" " + inp) if inp else "")
                if len(("abi " + cmd).encode("utf-8")) > 2046:
                    raise ValueError("command exceeds kernel serial line limit")
                self._abi_reply(b.abi(cmd))
            elif path == "/api/ai/bench":
                self._abi_reply(b.abi("ai bench"))
            elif path == "/api/spawn":
                name = _check_token(body.get("name"), "name")
                prio = body.get("prio")
                cmd = "spawn " + name + ((" " + str(_parse_int(prio, "prio"))) if prio is not None else "")
                self._abi_reply(b.abi(cmd))
            elif path == "/api/kill":
                pid = body.get("pid")
                if pid is None:
                    raise ValueError("pid required")
                self._abi_reply(b.abi("kill " + str(_parse_int(pid, "pid"))))
            elif path == "/api/abi":
                cmd = body.get("cmd", "")
                if not isinstance(cmd, str) or not cmd.strip():
                    raise ValueError("cmd required")
                self._abi_reply(b.abi(cmd.strip()))
            elif path == "/api/shell":
                cmd = body.get("cmd", body.get("command", ""))
                if not isinstance(cmd, str):
                    raise ValueError("cmd must be a string")
                cmd = cmd.strip()
                if not cmd:
                    raise ValueError("cmd required")
                if cmd.split()[0] == "halt":
                    raise ValueError("halt is disabled from the desktop (it would power off the kernel)")
                if cmd == "clear":
                    self._send(200, {"ok": True, "cmd": cmd, "output": "", "clear": True})
                    return
                out = b.shell(cmd)
                resp = {"ok": True, "cmd": cmd, "output": out}
                if cmd.startswith("abi"):
                    for ln in out.split("\n"):
                        if ln.strip().startswith("{"):
                            try:
                                resp["abi_response"] = json.loads(ln.strip())
                            except ValueError:
                                pass
                self._send(200, resp)
            elif path == "/api/reboot":
                with b.lock:
                    b._stop_locked()
                    b._start_locked()
                self._send(200, {"ok": True, "boots": b.boots})
            else:
                self._send(404, {"ok": False, "error": {"code": "ENOENT", "message": "unknown endpoint"}})
        except Exception as e:  # noqa
            self._handle_error(e)


def main():
    global BRIDGE
    ap = argparse.ArgumentParser(description="Mehta OS desktop front-end server")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--kernel", default=KERNEL)
    ap.add_argument("--disk", default=DISK, help="raw ATA disk image (created if missing)")
    ap.add_argument("--no-disk", action="store_true", help="boot without a disk (ramfs)")
    args = ap.parse_args()

    BRIDGE = KernelBridge(args.kernel, disk=None if args.no_disk else args.disk)
    BRIDGE.start()
    httpd = ThreadingHTTPServer((args.host, args.port), Handler)
    httpd.daemon_threads = True

    def shutdown(signum, frame):
        threading.Thread(target=httpd.shutdown, daemon=True).start()

    signal.signal(signal.SIGTERM, shutdown)
    signal.signal(signal.SIGINT, shutdown)
    print("Mehta OS desktop: http://%s:%d (server pid %d, qemu pid %d)" % (
        args.host, args.port, os.getpid(), BRIDGE.proc.pid), flush=True)
    try:
        httpd.serve_forever()
    finally:
        BRIDGE.stop()
        httpd.server_close()


if __name__ == "__main__":
    main()
