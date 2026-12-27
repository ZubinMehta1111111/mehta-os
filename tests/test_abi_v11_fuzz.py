#!/usr/bin/env python3
"""Mehta OS NDJSON ABI v1.0/v1.1 Contract, Edge-Case & Fuzz Test Suite.

Modes:
  --mode qemu   : Boots build/mehta-os.elf in isolated headless QEMU.
  --mode bridge : Runs against a live frontend/server.py HTTP bridge (default http://127.0.0.1:8080).

Flags:
  --require-v11 : Fail if ABI v1.1 capabilities are not advertised by `abi status`.
"""

import argparse
import json
import os
import select
import subprocess
import sys
import time
import urllib.error
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_KERNEL = os.path.join(ROOT, "build", "mehta-os.elf")
DEFAULT_BRIDGE = "http://127.0.0.1:8080"
PROMPT = "mehta> "


class QemuTransport:
    name = "qemu"

    def __init__(self, kernel_path):
        self.kernel_path = kernel_path
        self.proc = None
        self.all_output = ""

    def __enter__(self):
        assert os.path.exists(self.kernel_path), f"Kernel not found: {self.kernel_path}"
        cmd = [
            "qemu-system-i386",
            "-kernel", self.kernel_path,
            "-m", "64M",
            "-nographic",
            "-no-reboot",
        ]
        self.proc = subprocess.Popen(
            cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            bufsize=0,
        )
        boot = self._read_until(PROMPT, timeout=10.0)
        self.all_output += boot
        assert "KERNEL PANIC" not in boot, "Kernel panic during boot"
        return self

    def __exit__(self, exc_type, exc, tb):
        if self.proc and self.proc.poll() is None:
            try:
                self.proc.stdin.write(b"halt\n")
                self.proc.stdin.flush()
                self.proc.wait(timeout=2.0)
            except Exception:
                self.proc.kill()
                self.proc.wait()

    def _read_until(self, marker, timeout=5.0):
        buf = ""
        deadline = time.time() + timeout
        fd = self.proc.stdout.fileno()
        while time.time() < deadline:
            r, _, _ = select.select([fd], [], [], 0.05)
            if r:
                chunk = os.read(fd, 8192)
                if not chunk:
                    break
                buf += chunk.decode("utf-8", errors="replace")
                if marker in buf:
                    return buf
            if self.proc.poll() is not None:
                break
        raise TimeoutError(f"Timed out waiting for {marker!r}. Last output:\n{buf[-400:]}")

    def abi(self, cmd_str):
        self.proc.stdin.write((f"abi {cmd_str}\n").encode("utf-8"))
        self.proc.stdin.flush()
        out = self._read_until(PROMPT, timeout=5.0)
        self.all_output += out
        assert "KERNEL PANIC" not in out, f"Kernel panic on `abi {cmd_str}`"
        lines = [ln.strip() for ln in out.splitlines() if ln.strip().startswith("{")]
        if not lines:
            return None, f"no JSON line in output: {out!r}"
        raw = lines[0]
        try:
            obj = json.loads(raw)
        except json.JSONDecodeError as e:
            return None, f"invalid JSON ({e}): {raw!r}"
        return obj, raw


class BridgeTransport:
    name = "bridge"

    def __init__(self, base_url):
        self.base_url = base_url.rstrip("/")

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        pass

    def abi(self, cmd_str):
        req = urllib.request.Request(
            f"{self.base_url}/api/abi",
            data=json.dumps({"cmd": cmd_str}).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        try:
            with urllib.request.urlopen(req, timeout=5.0) as resp:
                raw = resp.read().decode("utf-8", errors="replace")
        except urllib.error.HTTPError as e:
            raw = e.read().decode("utf-8", errors="replace")
        try:
            obj = json.loads(raw)
        except json.JSONDecodeError as e:
            return None, f"invalid JSON ({e}): {raw!r}"
        return obj, raw


def check_envelope(obj):
    if not isinstance(obj, dict):
        return "response is not a JSON object"
    for k in ("ok", "abi", "cmd"):
        if k not in obj:
            return f"missing envelope key {k!r}"
    if obj["ok"] is True and "data" not in obj:
        return "ok:true missing 'data'"
    if obj["ok"] is False:
        err = obj.get("error")
        if not isinstance(err, dict) or "code" not in err or "message" not in err:
            return "ok:false missing error.code/message"
    return None


def run_suite(tr, require_v11=False):
    passed, failed, skipped = [], [], []

    def record(name, ok, detail=""):
        if ok:
            passed.append((name, detail))
            print(f"[PASS] {name}" + (f" ({detail})" if detail else ""))
        else:
            failed.append((name, detail))
            print(f"[FAIL] {name}: {detail}")

    # 1. Status & capability detection
    st, raw = tr.abi("status")
    err = None if st is None else check_envelope(st)
    record("status_envelope", st is not None and err is None and st["ok"], err or f"abi={st['abi']}")
    abi_ver = st["abi"] if st else "unknown"
    caps = set(st.get("data", {}).get("capabilities", [])) if (st and st.get("ok")) else set()
    is_v11 = (abi_ver in ("1.1", "1.2", "1.3")) or bool(caps)
    print(f"[INFO] Transport={tr.name} ABI={abi_ver} capabilities={sorted(caps)}")

    # 2. Strict NDJSON fuzz & parser-hardening corpus
    fuzz_cases = [
        ("fuzz_empty", "", "EINVAL"),
        ("fuzz_spaces", "    ", "EINVAL"),
        ("fuzz_unknown_cmd", "no_such_cmd_xyz", "EINVAL"),
        ("fuzz_quote_in_cmd", 'bad"cmd', "EINVAL"),
        ("fuzz_backslash_in_cmd", r'bad\cmd', "EINVAL"),
        ("fuzz_overlong_cmd", "x" * 64, "EINVAL"),
        ("fuzz_traversal_cat", "cat /etc/../etc/motd", "EINVAL"),
        ("fuzz_dot_cat", "cat /etc/./motd", "EINVAL"),
        ("fuzz_double_slash", "cat /etc//motd", "EINVAL"),
        ("fuzz_no_leading_slash", "cat etc/motd", "EINVAL"),
        ("fuzz_overlong_path_stat", "stat /" + "a" * 80, "EINVAL"),
        ("fuzz_overlong_path_write", "write /" + "b" * 80 + " hi", "EINVAL"),
        ("fuzz_missing_arg_cat", "cat", "EINVAL"),
        ("fuzz_missing_arg_stat", "stat", "EINVAL"),
        ("fuzz_missing_arg_mkdir", "mkdir", "EINVAL"),
        ("fuzz_missing_arg_rm", "rm", "EINVAL"),
        ("fuzz_rm_root", "rm /", "EINVAL"),
        ("fuzz_cat_dir", "cat /etc", "EISDIR"),
        ("fuzz_write_dir", "write /etc nope", "EISDIR"),
        ("fuzz_ls_file", "ls /etc/version", "ENOTDIR"),
        ("fuzz_rm_nonempty", "rm /etc", "ENOTEMPTY"),
        ("fuzz_enoent_cat", "cat /tmp/does_not_exist_999", "ENOENT"),
    ]
    for name, cmd_str, exp_code in fuzz_cases:
        obj, raw = tr.abi(cmd_str)
        if obj is None:
            record(name, False, raw)
            continue
        env_err = check_envelope(obj)
        if env_err:
            record(name, False, f"{env_err} | {raw}")
            continue
        got_code = obj.get("error", {}).get("code") if not obj["ok"] else "OK"
        # Clean up if buggy v1.0 write created a truncated file
        if name == "fuzz_overlong_path_write" and obj["ok"]:
            created_path = obj.get("data", {}).get("path")
            if created_path:
                tr.abi(f"rm {created_path}")
        record(name, (not obj["ok"]) and (got_code == exp_code), f"expected {exp_code}, got {got_code}")

    # 3. Event ring-buffer wraparound (burst > ABI_MAX_EVENTS=16)
    burst_ok, burst_err = True, ""
    for i in range(24):
        o, r = tr.abi(f"write /tmp/ev_{i % 4}.txt v{i}")
        if o is None or not o.get("ok"):
            burst_ok, burst_err = False, f"iter {i}: {r}"
            break
    if burst_ok:
        ev, r = tr.abi("events")
        if ev is None or not ev.get("ok") or not isinstance(ev.get("data"), list) or not ev["data"]:
            burst_ok, burst_err = False, f"bad events: {r}"
        else:
            seqs = [e["seq"] for e in ev["data"]]
            if seqs != sorted(seqs) or len(set(seqs)) != len(seqs):
                burst_ok, burst_err = False, f"non-monotonic seqs: {seqs[:10]}"
    for i in range(4):
        tr.abi(f"rm /tmp/ev_{i}.txt")
    record("events_ring_wraparound", burst_ok, burst_err or "24 writes + monotonic seqs")

    # 4. VFS ENOSPC exhaustion & recovery (QEMU-only so live bridge state stays clean)
    if tr.name == "qemu":
        created = []
        hit_enospc = False
        enospc_err = ""
        for i in range(64):
            p = f"/tmp/fill_{i}.txt"
            o, r = tr.abi(f"write {p} x")
            if o is None:
                enospc_err = r
                break
            if o.get("ok"):
                created.append(p)
            else:
                code = o.get("error", {}).get("code")
                if code == "ENOSPC":
                    hit_enospc = True
                else:
                    enospc_err = f"unexpected error {code}: {r}"
                break
        for p in created:
            tr.abi(f"rm {p}")
        re_ok, re_raw = tr.abi("write /tmp/after_enospc.txt ok")
        tr.abi("rm /tmp/after_enospc.txt")
        record(
            "vfs_enospc_and_recovery",
            hit_enospc and bool(re_ok and re_ok.get("ok")),
            enospc_err or f"created={len(created)}, recovered=True",
        )

    # 5. ABI v1.1 contract tests
    if not is_v11:
        if require_v11:
            record("v11_required", False, f"expected ABI 1.1, got {abi_ver}")
        else:
            for s in (
                "v11_capabilities",
                "v11_spawn_kill_and_protected",
                "v11_multiline_write_cat_1023",
                "v11_cat_1023_worst_case_escape",
                "v11_storage_status",
            ):
                skipped.append(s)
                print(f"[SKIP] {s} (ABI v1.0 baseline)")
    else:
        exp_caps = {"spawn", "kill", "write_unescape", "cat_1024", "storage"}
        record("v11_capabilities", exp_caps.issubset(caps), f"caps={sorted(caps)}")

        # 5a. ps protected flags + kill EPERM on PID 1 & 2
        ps, r = tr.abi("ps")
        if ps and ps.get("ok"):
            by_pid = {p["pid"]: p for p in ps["data"]}
            prot_ok = (by_pid.get(1, {}).get("protected") is True) and (by_pid.get(2, {}).get("protected") is True)
            record("v11_ps_protected_flags", prot_ok, f"pid1={by_pid.get(1)}, pid2={by_pid.get(2)}")
        else:
            record("v11_ps_protected_flags", False, r)

        for pid_i in (1, 2):
            k, rk = tr.abi(f"kill {pid_i}")
            record(
                f"v11_kill_pid{pid_i}_eperm",
                k is not None and (not k["ok"]) and k["error"]["code"] == "EPERM",
                rk,
            )

        kbad, rkbad = tr.abi("kill not_a_pid")
        record("v11_kill_invalid_pid", kbad is not None and (not kbad["ok"]) and kbad["error"]["code"] == "EINVAL", rkbad)

        # 5b. spawn / kill lifecycle + invalid spawn names + PROC_MAX_TASKS ENOSPC (QEMU)
        sbad, rsbad = tr.abi('spawn bad"name 2')
        record("v11_spawn_quote_valid_json", sbad is not None and check_envelope(sbad) is None, rsbad)
        if sbad and sbad.get("ok") and sbad["data"].get("pid"):
            tr.abi(f"kill {sbad['data']['pid']}")

        sp, rs = tr.abi("spawn fuzz_worker 3")
        if sp and sp.get("ok") and isinstance(sp["data"].get("pid"), int):
            pid = sp["data"]["pid"]
            record("v11_spawn_ok", pid > 3, f"pid={pid}")
            kl, rk = tr.abi(f"kill {pid}")
            record("v11_kill_spawned", kl is not None and kl.get("ok") is True, rk)
            kl2, rk2 = tr.abi(f"kill {pid}")
            record("v11_double_kill_enoent", kl2 is not None and (not kl2["ok"]) and kl2["error"]["code"] == "ENOENT", rk2)
        else:
            record("v11_spawn_ok", False, rs)

        if tr.name == "qemu":
            pids = []
            hit_proc_full = False
            proc_err = ""
            for i in range(20):
                o, r = tr.abi(f"spawn w{i} 4")
                if o is None:
                    proc_err = r
                    break
                if o.get("ok"):
                    pids.append(o["data"]["pid"])
                else:
                    code = o.get("error", {}).get("code")
                    if code in ("ENOSPC", "ENOMEM"):
                        hit_proc_full = True
                    else:
                        proc_err = f"unexpected {code}: {r}"
                    break
            for p in pids:
                tr.abi(f"kill {p}")
            record("v11_spawn_table_full", hit_proc_full, proc_err or f"spawned={len(pids)}")

        # 5c. Multiline write + 1023 B cat + 1024 B EFBIG + worst-case 1023 B escaped
        ml_wire = r'line1\nline2\t"quoted"\\end'
        ml_expected = 'line1\nline2\t"quoted"\\end'
        w, rw = tr.abi(f"write /tmp/ml.txt {ml_wire}")
        c, rc = tr.abi("cat /tmp/ml.txt")
        record(
            "v11_multiline_write_cat",
            bool(w and w.get("ok") and c and c.get("ok") and c["data"].get("content") == ml_expected),
            f"got={c['data'].get('content')!r}" if (c and c.get("ok")) else rc,
        )
        tr.abi("rm /tmp/ml.txt")

        big1023 = "A" * 1023
        w1023, _ = tr.abi(f"write /tmp/b1023.txt {big1023}")
        c1023, rc1023 = tr.abi("cat /tmp/b1023.txt")
        record(
            "v11_cat_1023_bytes",
            bool(w1023 and w1023.get("ok") and c1023 and c1023.get("ok") and len(c1023["data"].get("content", "")) == 1023),
            f"len={len(c1023['data'].get('content', ''))}" if (c1023 and c1023.get("ok")) else rc1023,
        )
        tr.abi("rm /tmp/b1023.txt")

        # Worst-case escaping: 512 \" sequences (= 512 literal quotes, 1024 escaped bytes in JSON)
        # Keep wire command within 2048 B shell line buffer
        esc_wire = r'\"' * 512
        we, rwe = tr.abi(f"write /tmp/esc.txt {esc_wire}")
        ce, rce = tr.abi("cat /tmp/esc.txt")
        record(
            "v11_cat_worst_case_escape",
            bool(we and we.get("ok") and ce and ce.get("ok") and ce["data"].get("content") == ('"' * 512)),
            f"len={len(ce['data'].get('content', ''))}" if (ce and ce.get("ok")) else (rce or rwe),
        )
        tr.abi("rm /tmp/esc.txt")

        w1024, rw1024 = tr.abi("write /tmp/b1024.txt " + ("B" * 1024))
        record(
            "v11_write_1024_efbig",
            bool(w1024 is not None and (not w1024["ok"]) and w1024["error"]["code"] == "EFBIG"),
            rw1024,
        )

        # 5d. storage status
        sto, rsto = tr.abi("storage")
        req_keys = ("backend", "persistent", "writable", "nodes_used", "nodes_max", "bytes_used", "max_file_bytes")
        sto_ok = bool(sto and sto.get("ok") and all(k in sto["data"] for k in req_keys))
        record("v11_storage_status", sto_ok, rsto[:160])

        # 5e. ABI v1.2 persistence contract (auto-runs when abi=="1.2" or "sync" in caps)
        if abi_ver in ("1.2", "1.3") or "sync" in caps:
            st_sto = st.get("data", {}).get("storage") if st else None
            st_sto_ok = isinstance(st_sto, dict) and all(k in st_sto for k in ("backend", "persistent", "dirty"))
            record("v12_status_inline_storage", st_sto_ok, str(st_sto))

            ext_keys = ("fs", "generation", "dirty", "last_sync_ms", "sectors_total", "last_error")
            ext_ok = bool(sto and sto.get("ok") and all(k in sto["data"] for k in ext_keys))
            record("v12_storage_extended_fields", ext_ok, rsto[:200])

            sy, rsy = tr.abi("sync")
            sy_ok = bool(
                sy and sy.get("ok")
                and all(k in sy["data"] for k in ("flushed", "generation", "sectors_written"))
                and (("sync_ms" in sy["data"]) or ("ts_ms" in sy["data"]))
            )
            if sy_ok and sto and sto.get("ok") and sto["data"].get("backend") == "ramfs":
                sy_ok = (sy["data"]["flushed"] is False) and (sy["data"]["sectors_written"] == 0)
            record("v12_abi_sync", sy_ok, rsy[:180])

            ev2, rev2 = tr.abi("events")
            has_sync_ev = bool(ev2 and ev2.get("ok") and any(e.get("kind") == "vfs.sync" for e in ev2.get("data", [])))
            record("v12_sync_event_emitted", has_sync_ev, rev2[:160])
        else:
            skipped.append("v12_persistence_contract")
            print("[SKIP] v12_persistence_contract (ABI < 1.2)")


    print(f"\n=== SUMMARY ({tr.name}): {len(passed)} passed, {len(failed)} failed, {len(skipped)} skipped ===")
    return 0 if not failed else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=("qemu", "bridge"), default="qemu")
    ap.add_argument("--kernel", default=DEFAULT_KERNEL)
    ap.add_argument("--url", default=DEFAULT_BRIDGE)
    ap.add_argument("--require-v11", action="store_true")
    args = ap.parse_args()

    transport = QemuTransport(args.kernel) if args.mode == "qemu" else BridgeTransport(args.url)
    with transport as tr:
        sys.exit(run_suite(tr, require_v11=args.require_v11))


if __name__ == "__main__":
    main()
