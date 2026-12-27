/* Mehta OS desktop front end — talks to frontend/server.py, which bridges
   to the live Mehta OS kernel over the NDJSON v1.3 ABI. */
(() => {
  "use strict";

  const $ = (sel, root = document) => root.querySelector(sel);
  const $$ = (sel, root = document) => Array.from(root.querySelectorAll(sel));

  // ---------------------------------------------------------------- API
  async function api(path, opts = {}) {
    const init = { method: opts.method || "GET", headers: {} };
    if (opts.body !== undefined) {
      init.method = "POST";
      init.headers["Content-Type"] = "application/json";
      init.body = JSON.stringify(opts.body);
    }
    const res = await fetch(path, init);
    let data = null;
    try { data = await res.json(); } catch (e) { data = null; }
    return { status: res.status, ok: res.ok, data };
  }

  function errText(data, fallback) {
    if (data && data.error) return data.error.code + ": " + data.error.message;
    return fallback || "request failed";
  }

  function toast(msg, kind = "") {
    const t = document.createElement("div");
    t.className = "toast " + kind;
    t.textContent = msg;
    $("#toasts").appendChild(t);
    setTimeout(() => t.remove(), 3200);
  }

  function fmtUptime(ms) {
    if (ms == null) return "—";
    const s = Math.floor(ms / 1000);
    const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60), sec = s % 60;
    return (h ? h + "h " : "") + (h || m ? m + "m " : "") + sec + "s";
  }

  function fmtBytes(n) {
    if (n == null) return "—";
    if (n >= 1024) return (n / 1024).toFixed(n % 1024 ? 1 : 0) + " KB";
    return n + " B";
  }

  // ---------------------------------------------------------------- Windows
  let zTop = 10;
  const wins = {};
  $$(".window").forEach((w) => {
    wins[w.dataset.app] = w;
    w.classList.add("closed");
    w.addEventListener("mousedown", () => focusWin(w));
    const bar = $(".titlebar", w);
    bar.addEventListener("mousedown", (e) => {
      if (e.target.closest("button, input, label")) return;
      if (w.classList.contains("maximized")) return;
      const sx = e.clientX, sy = e.clientY;
      const ox = w.offsetLeft, oy = w.offsetTop;
      const move = (ev) => {
        const desk = $("#desktop");
        const nx = Math.max(-w.offsetWidth + 80, Math.min(desk.clientWidth - 80, ox + ev.clientX - sx));
        const ny = Math.max(0, Math.min(desk.clientHeight - 110, oy + ev.clientY - sy));
        w.style.left = nx + "px";
        w.style.top = ny + "px";
      };
      const up = () => { document.removeEventListener("mousemove", move); document.removeEventListener("mouseup", up); };
      document.addEventListener("mousemove", move);
      document.addEventListener("mouseup", up);
      e.preventDefault();
    });
    bar.addEventListener("dblclick", (e) => { if (!e.target.closest("button")) w.classList.toggle("maximized"); });
    $$(".tl", w).forEach((b) => b.addEventListener("click", () => {
      const act = b.dataset.act;
      if (act === "close") { w.classList.add("closed"); w.classList.remove("minimized"); }
      if (act === "min") w.classList.add("minimized");
      if (act === "max") w.classList.toggle("maximized");
      updateDock();
    }));
    const rz = $(".resize", w);
    rz.addEventListener("mousedown", (e) => {
      const sx = e.clientX, sy = e.clientY, ow = w.offsetWidth, oh = w.offsetHeight;
      const move = (ev) => {
        w.style.width = Math.max(380, ow + ev.clientX - sx) + "px";
        w.style.height = Math.max(240, oh + ev.clientY - sy) + "px";
      };
      const up = () => { document.removeEventListener("mousemove", move); document.removeEventListener("mouseup", up); };
      document.addEventListener("mousemove", move);
      document.addEventListener("mouseup", up);
      e.preventDefault(); e.stopPropagation();
    });
  });

  function focusWin(w) {
    $$(".window").forEach((x) => x.classList.remove("focused"));
    w.classList.add("focused");
    w.style.zIndex = ++zTop;
  }

  function updateDock() {
    $$(".dock-item").forEach((d) => {
      const w = wins[d.dataset.open];
      d.classList.toggle("running", !w.classList.contains("closed"));
    });
  }

  const openHooks = {};
  function openApp(name) {
    const w = wins[name];
    if (!w) return;
    w.classList.remove("closed", "minimized");
    focusWin(w);
    updateDock();
    if (openHooks[name]) openHooks[name]();
  }
  $$("[data-open]").forEach((b) => b.addEventListener("click", () => openApp(b.dataset.open)));

  // ---------------------------------------------------------------- Clock & health
  function tickClock() {
    const d = new Date();
    $("#clock").textContent = d.toLocaleString([], { weekday: "short", month: "short", day: "numeric", hour: "numeric", minute: "2-digit" });
  }
  tickClock();
  setInterval(tickClock, 1000);

  let connected = false;
  async function pollHealth() {
    const badge = $("#conn-badge");
    try {
      const r = await api("/api/health");
      const d = r.data || {};
      connected = !!d.connected;
      badge.className = "badge " + (connected ? "ok" : "bad");
      $("span", badge).textContent = connected ? "Kernel Connected" : "Kernel Offline";
      $("#uptime-chip").textContent = "Up " + fmtUptime(d.uptime_ms);
    } catch (e) {
      connected = false;
      badge.className = "badge bad";
      $("span", badge).textContent = "Server Offline";
    }
  }

  async function pollHeapChip() {
    try {
      const r = await api("/api/mem");
      if (r.data && r.data.ok) {
        const m = r.data.data;
        $("#heap-chip").textContent = "Heap " + fmtBytes(m.used) + " / " + fmtBytes(m.total);
      }
    } catch (e) { /* ignore */ }
  }

  // ---------------------------------------------------------------- Terminal
  const termOut = $("#term-out");
  const termInput = $("#term-input");
  const history = [];
  let histIdx = -1;

  function termPrint(text, cls = "out") {
    const lines = String(text).split("\n");
    lines.forEach((ln) => {
      const div = document.createElement("div");
      let c = cls;
      if (cls === "out" && /\[PASS\]|ALL PASS/.test(ln)) c = "pass";
      if (cls === "out" && /\[FAIL\]|unknown command|: ENOENT|: EINVAL|: EEXIST|FAILED/.test(ln)) c = "err";
      div.className = "term-line " + c;
      div.textContent = ln;
      termOut.appendChild(div);
    });
    termOut.scrollTop = termOut.scrollHeight;
  }
  function termCmd(cmd) {
    const div = document.createElement("div");
    div.className = "term-line cmd";
    const p = document.createElement("span");
    p.className = "prompt";
    p.textContent = "mehta>";
    div.appendChild(p);
    div.appendChild(document.createTextNode(" " + cmd));
    termOut.appendChild(div);
  }

  let termBusy = false;
  async function runShell(cmd) {
    cmd = cmd.trim();
    if (!cmd || termBusy) return;
    history.push(cmd); histIdx = history.length;
    termCmd(cmd);
    if (cmd === "clear") { termOut.innerHTML = ""; return; }
    termBusy = true;
    try {
      const r = await api("/api/shell", { body: { cmd } });
      if (r.data && r.data.ok) {
        if (r.data.output) termPrint(r.data.output, "out");
      } else {
        termPrint(errText(r.data, "shell error"), "err");
      }
    } catch (e) {
      termPrint("front-end server unreachable", "err");
    } finally {
      termBusy = false;
      termOut.scrollTop = termOut.scrollHeight;
    }
  }

  $("#term-form").addEventListener("submit", (e) => {
    e.preventDefault();
    const v = termInput.value;
    termInput.value = "";
    runShell(v);
  });
  termInput.addEventListener("keydown", (e) => {
    if (e.key === "ArrowUp") { if (histIdx > 0) { histIdx--; termInput.value = history[histIdx]; } e.preventDefault(); }
    if (e.key === "ArrowDown") { if (histIdx < history.length - 1) { histIdx++; termInput.value = history[histIdx]; } else { histIdx = history.length; termInput.value = ""; } e.preventDefault(); }
  });
  $$("#term-pills button").forEach((b) => b.addEventListener("click", () => { runShell(b.dataset.cmd); termInput.focus(); }));
  termOut.addEventListener("click", () => termInput.focus());

  openHooks.terminal = () => termInput.focus();

  async function termBoot() {
    try {
      const r = await api("/api/bootlog");
      const log = (r.data && r.data.boot_log) || "";
      const lines = log.split("\n").filter((l) => !/SeaBIOS|iPXE|Booting from ROM|Ctrl-B/.test(l) && l.trim() !== "mehta>" && l.trim() !== "");
      termPrint(lines.join("\n").trim(), "out");
    } catch (e) { /* ignore */ }
    termPrint("Connected to the live Mehta OS kernel. Type 'help' or use the quick actions above.", "sys");
  }

  // ---------------------------------------------------------------- Files
  let cwd = "/";
  let selected = null; // {path, type}
  let editorPath = null;

  function joinPath(dir, name) {
    return (dir === "/" ? "" : dir) + "/" + name;
  }
  function parentPath(p) {
    if (p === "/") return "/";
    const i = p.lastIndexOf("/");
    return i <= 0 ? "/" : p.slice(0, i);
  }
  function baseName(p) { return p.slice(p.lastIndexOf("/") + 1); }

  async function listDir(dir) {
    const r = await api("/api/ls?path=" + encodeURIComponent(dir));
    if (!r.data || !r.data.ok) { toast("ls " + dir + " — " + errText(r.data), "bad"); return; }
    cwd = dir;
    $("#files-path").textContent = dir;
    $$(".side-item").forEach((s) => s.classList.toggle("active", s.dataset.dir === dir));
    const list = $("#file-list");
    list.innerHTML = "";
    const items = r.data.data.slice().sort((a, b) => (a.type === b.type ? a.path.localeCompare(b.path) : a.type === "dir" ? -1 : 1));
    if (!items.length) {
      const e = document.createElement("div");
      e.className = "file-empty";
      e.textContent = "This folder is empty.";
      list.appendChild(e);
    }
    items.forEach((it) => {
      const row = document.createElement("div");
      row.className = "file-row" + (selected && selected.path === it.path ? " selected" : "");
      row.dataset.path = it.path;
      const ic = document.createElement("span"); ic.textContent = it.type === "dir" ? "📁" : "📄";
      const nm = document.createElement("span"); nm.className = "nm"; nm.textContent = baseName(it.path);
      const sz = document.createElement("span"); sz.className = "sz"; sz.textContent = it.type === "dir" ? "folder" : it.size + " B";
      const del = document.createElement("button"); del.className = "del"; del.textContent = "✕"; del.title = "Delete";
      del.addEventListener("click", (e) => { e.stopPropagation(); removePath(it.path); });
      row.append(ic, nm, sz, del);
      row.addEventListener("click", () => {
        selected = { path: it.path, type: it.type };
        $$(".file-row", list).forEach((x) => x.classList.toggle("selected", x === row));
        if (it.type === "file") openFile(it.path);
      });
      row.addEventListener("dblclick", () => { if (it.type === "dir") listDir(it.path); });
      list.appendChild(row);
    });
  }

  async function openFile(path) {
    const r = await api("/api/cat?path=" + encodeURIComponent(path));
    if (!r.data || !r.data.ok) { toast("cat " + path + " — " + errText(r.data), "bad"); return; }
    editorPath = path;
    $("#editor-empty").classList.add("hidden");
    $("#editor-pane").classList.remove("hidden");
    $("#editor-name").textContent = path;
    $("#editor-meta").textContent = r.data.data.size + " bytes";
    $("#editor-text").value = r.data.data.content;
  }

  function closeEditor() {
    editorPath = null;
    $("#editor-pane").classList.add("hidden");
    $("#editor-empty").classList.remove("hidden");
  }

  $("#editor-save").addEventListener("click", async () => {
    if (!editorPath) return;
    const content = $("#editor-text").value.replace(/\r?\n/g, " ").replace(/\s+$/, "");
    const r = await api("/api/write", { body: { path: editorPath, content } });
    if (r.data && r.data.ok) {
      toast("Saved " + editorPath + " (" + r.data.data.bytes + " bytes)", "ok");
      await openFile(editorPath);
      listDir(cwd);
    } else toast("write — " + errText(r.data), "bad");
  });
  $("#editor-delete").addEventListener("click", () => { if (editorPath) removePath(editorPath); });

  async function removePath(path) {
    if (!confirm("Delete " + path + " from the kernel VFS?")) return;
    const r = await api("/api/rm", { body: { path } });
    if (r.data && r.data.ok) {
      toast("Removed " + path, "ok");
      if (editorPath === path) closeEditor();
      if (selected && selected.path === path) selected = null;
      if (cwd === path || cwd.startsWith(path + "/")) cwd = parentPath(path);
      listDir(cwd);
    } else toast("rm " + path + " — " + errText(r.data), "bad");
  }

  // modal prompt
  let modalResolve = null;
  function askName(title, initial) {
    $("#modal-title").textContent = title;
    $("#modal-input").value = initial || "";
    $("#modal").classList.remove("hidden");
    setTimeout(() => { $("#modal-input").focus(); $("#modal-input").select(); }, 10);
    return new Promise((res) => { modalResolve = res; });
  }
  function closeModal(v) { $("#modal").classList.add("hidden"); if (modalResolve) { modalResolve(v); modalResolve = null; } }
  $("#modal-form").addEventListener("submit", (e) => { e.preventDefault(); closeModal($("#modal-input").value.trim()); });
  $("#modal-cancel").addEventListener("click", () => closeModal(null));

  $("#files-newdir").addEventListener("click", async () => {
    const name = await askName("New folder in " + cwd, "new-folder");
    if (!name) return;
    const path = name.startsWith("/") ? name : joinPath(cwd, name);
    const r = await api("/api/mkdir", { body: { path } });
    if (r.data && r.data.ok) { toast("Created folder " + path, "ok"); listDir(cwd); }
    else toast("mkdir — " + errText(r.data), "bad");
  });
  $("#files-newfile").addEventListener("click", async () => {
    const name = await askName("New file in " + cwd, "untitled.txt");
    if (!name) return;
    const path = name.startsWith("/") ? name : joinPath(cwd, name);
    const r = await api("/api/write", { body: { path, content: "" } });
    if (r.data && r.data.ok) { toast("Created " + path, "ok"); await listDir(cwd); openFile(path); }
    else toast("write — " + errText(r.data), "bad");
  });
  $("#files-up").addEventListener("click", () => listDir(parentPath(cwd)));
  $("#files-refresh").addEventListener("click", () => listDir(cwd));
  $$(".side-item").forEach((s) => s.addEventListener("click", () => listDir(s.dataset.dir)));
  openHooks.files = () => listDir(cwd);

  // ---------------------------------------------------------------- Monitor
  async function refreshMonitor() {
    try {
      const [st, mem, ps, ev] = await Promise.all([api("/api/status"), api("/api/mem"), api("/api/ps"), api("/api/events")]);
      if (st.data && st.data.ok) {
        const s = st.data.data;
        $("#mon-os").textContent = s.os + " " + s.version;
        $("#mon-arch").textContent = s.arch + " · ABI " + st.data.abi;
        $("#mon-uptime").textContent = fmtUptime(s.uptime_ms);
        $("#mon-ticks").textContent = s.ticks + " ticks @ 100 Hz";
        $("#mon-procs").textContent = s.procs;
        $("#mon-nodes").textContent = s.vfs_nodes + " VFS nodes";
      }
      if (mem.data && mem.data.ok) {
        const m = mem.data.data;
        const pct = m.total ? (m.used / m.total) * 100 : 0;
        $("#heap-bar").style.width = Math.max(pct, 0.6) + "%";
        $("#heap-label").textContent = fmtBytes(m.used) + " used of " + fmtBytes(m.total) + " (" + pct.toFixed(2) + "%)";
        const grid = $("#mem-grid");
        grid.innerHTML = "";
        [["Free", fmtBytes(m.free)], ["Blocks", m.blocks], ["Active allocs", m.active_allocs], ["Total allocs", m.total_allocs],
         ["Total frees", m.total_frees], ["Invalid frees", m.invalid_frees], ["Used", fmtBytes(m.used)], ["Total", fmtBytes(m.total)]]
          .forEach(([k, v]) => {
            const d = document.createElement("div"); d.className = "kv";
            const b = document.createElement("b"); b.textContent = v;
            const s = document.createElement("span"); s.textContent = k;
            d.append(b, s); grid.appendChild(d);
          });
      }
      if (ps.data && ps.data.ok) {
        const tb = $("#ps-table tbody");
        tb.innerHTML = "";
        ps.data.data.forEach((p) => {
          const tr = document.createElement("tr");
          [p.pid, p.name].forEach((v) => { const td = document.createElement("td"); td.textContent = v; tr.appendChild(td); });
          const td = document.createElement("td"); const sp = document.createElement("span"); sp.className = "state " + p.state; sp.textContent = p.state; td.appendChild(sp); tr.appendChild(td);
          [p.ticks, p.prio].forEach((v) => { const t = document.createElement("td"); t.textContent = v; tr.appendChild(t); });
          tb.appendChild(tr);
        });
      }
      if (ev.data && ev.data.ok) {
        const box = $("#mon-events");
        box.innerHTML = "";
        ev.data.data.slice().reverse().forEach((e) => {
          const d = document.createElement("div");
          const a = document.createElement("span"); a.className = "muted"; a.textContent = "#" + e.seq + " " + fmtUptime(e.ts_ms);
          const k = document.createElement("span"); k.className = "k"; k.textContent = e.kind;
          const t = document.createElement("span"); t.textContent = e.detail;
          d.append(a, k, t); box.appendChild(d);
        });
      }
    } catch (e) { /* server down */ }
  }
  $("#mon-refresh").addEventListener("click", refreshMonitor);
  openHooks.monitor = refreshMonitor;
  setInterval(() => {
    const w = wins.monitor;
    if ($("#mon-auto").checked && !w.classList.contains("closed") && !w.classList.contains("minimized")) refreshMonitor();
  }, 2000);

  // ---------------------------------------------------------------- ABI inspector
  let trafficSince = 0;
  let hiddenBefore = 0;
  const abiLog = $("#abi-log");
  async function pollTraffic() {
    try {
      const r = await api("/api/traffic?since=" + trafficSince);
      if (!r.data || !r.data.ok) return;
      const evs = r.data.events;
      if (!evs.length) return;
      evs.forEach((e) => {
        trafficSince = Math.max(trafficSince, e.seq);
        if (e.seq <= hiddenBefore) return;
        const row = document.createElement("div");
        row.className = "abi-row " + e.dir + (e.dir === "rx" && /"ok":false/.test(e.text) ? " fail" : "");
        const ts = document.createElement("span"); ts.className = "ts"; ts.textContent = new Date(e.t * 1000).toLocaleTimeString([], { hour12: false });
        const d = document.createElement("span"); d.className = "d"; d.textContent = e.dir === "tx" ? "→ TX" : e.dir === "rx" ? "← RX" : "• SYS";
        const msg = document.createElement("span"); msg.className = "msg";
        if (e.dir === "rx" && e.text.startsWith("{")) {
          try { msg.textContent = JSON.stringify(JSON.parse(e.text)); } catch (x) { msg.textContent = e.text; }
        } else msg.textContent = e.text;
        row.append(ts, d, msg);
        abiLog.appendChild(row);
      });
      while (abiLog.children.length > 600) abiLog.firstChild.remove();
      $("#abi-count").textContent = abiLog.children.length + " entries";
      if ($("#abi-follow").checked) abiLog.scrollTop = abiLog.scrollHeight;
    } catch (e) { /* ignore */ }
  }
  $("#abi-clear").addEventListener("click", () => { hiddenBefore = trafficSince; abiLog.innerHTML = ""; $("#abi-count").textContent = ""; });
  $("#abi-form").addEventListener("submit", async (e) => {
    e.preventDefault();
    let cmd = $("#abi-input").value.trim();
    if (!cmd) return;
    if (cmd.startsWith("abi ")) cmd = cmd.slice(4);
    $("#abi-input").value = "";
    const r = await api("/api/abi", { body: { cmd } });
    if (!r.data) toast("ABI request failed", "bad");
    pollTraffic();
  });
  openHooks.abi = () => { pollTraffic(); $("#abi-input").focus(); };

  // ---------------------------------------------------------------- boot
  termBoot();
  pollHealth();
  pollHeapChip();
  pollTraffic();
  setInterval(pollHealth, 3000);
  setInterval(pollHeapChip, 5000);
  setInterval(pollTraffic, 1000);

  const only = new URLSearchParams(location.search).get("app");
  if (only && wins[only]) {
    openApp(only);
    const w = wins[only];
    w.classList.add("maximized");
  } else {
    openApp("abi");
    openApp("files");
    openApp("monitor");
    openApp("terminal");
  }
})();
