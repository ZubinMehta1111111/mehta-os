/* Mehta OS M2 Desktop Apps — Text Editor, Process Manager, Settings & About, Command Palette
 * Drop-in module wired to Mehta OS server.py HTTP/NDJSON ABI endpoints.
 */
(function () {
  "use strict";

  const VFS_MAX_BYTES = 1023;
  const PROC_MAX = 16;
  const PREFS_KEY = "mehta_os_prefs_v1";

  const DEFAULT_PREFS = {
    accent: "#7c6cff",
    wallpaper: "nebula",
    fontSize: 13,
    reducedMotion: false,
    pollMs: 2500,
  };

  async function apiGet(url) {
    const r = await fetch(url, { cache: "no-store" });
    return r.json();
  }

  async function apiPost(url, body) {
    const r = await fetch(url, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(body || {}),
    });
    return r.json();
  }

  function esc(s) {
    return String(s == null ? "" : s)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;");
  }

  function notify(msg, type) {
    const host = document.getElementById("toasts");
    if (!host) return;
    const el = document.createElement("div");
    el.className = "toast" + (type ? " " + type : "");
    el.textContent = msg;
    host.appendChild(el);
    setTimeout(() => el.remove(), 3200);
  }

  function loadPrefs() {
    try {
      return Object.assign({}, DEFAULT_PREFS, JSON.parse(localStorage.getItem(PREFS_KEY) || "{}"));
    } catch {
      return Object.assign({}, DEFAULT_PREFS);
    }
  }

  function savePrefs(p) {
    localStorage.setItem(PREFS_KEY, JSON.stringify(p));
    applyPrefs(p);
  }

  function applyPrefs(p) {
    document.documentElement.style.setProperty("--accent", p.accent || DEFAULT_PREFS.accent);
    document.body.dataset.wallpaper = p.wallpaper || "nebula";
    document.body.classList.toggle("reduced-motion", !!p.reducedMotion);
    const edArea = document.getElementById("m2-ed-text");
    if (edArea) edArea.style.fontSize = (p.fontSize || 13) + "px";
  }

  // Fallback window opener if v0.2.0 app.js doesn't auto-bind dynamically added windows
  function openAppWindow(appId) {
    const win = document.getElementById("win-" + appId);
    if (!win) return;
    win.classList.remove("closed", "minimized");
    document.querySelectorAll(".window").forEach((w) => w.classList.remove("focused"));
    win.classList.add("focused");
    const maxZ = Array.from(document.querySelectorAll(".window"))
      .reduce((m, w) => Math.max(m, parseInt(w.style.zIndex || "10", 10) || 10), 10);
    win.style.zIndex = String(maxZ + 1);
    const dock = document.querySelector('.dock-item[data-open="' + appId + '"]');
    if (dock) dock.classList.add("active");
    if (appId === "editor") EditorApp.refreshTree();
    if (appId === "procman") ProcManApp.refresh();
    if (appId === "settings") SettingsApp.refreshAbout();
  }

  function bindWindowChrome(win) {
    const tb = win.querySelector(".titlebar");
    const appId = win.dataset.app;
    win.addEventListener("mousedown", () => {
      document.querySelectorAll(".window").forEach((w) => w.classList.remove("focused"));
      win.classList.add("focused");
      const maxZ = Array.from(document.querySelectorAll(".window"))
        .reduce((m, w) => Math.max(m, parseInt(w.style.zIndex || "10", 10) || 10), 10);
      win.style.zIndex = String(maxZ + 1);
    });
    win.querySelectorAll(".tl").forEach((btn) => {
      btn.addEventListener("click", (e) => {
        e.stopPropagation();
        const act = btn.dataset.act;
        if (act === "close") {
          if (appId === "editor" && EditorApp.dirty && !confirm("Discard unsaved changes?")) return;
          win.classList.add("closed");
          const dock = document.querySelector('.dock-item[data-open="' + appId + '"]');
          if (dock) dock.classList.remove("active");
        } else if (act === "min") {
          win.classList.add("minimized");
        } else if (act === "max") {
          win.classList.toggle("maximized");
        }
      });
    });
    // Dragging
    if (tb) {
      tb.addEventListener("mousedown", (e) => {
        if (e.target.closest("button, input, label")) return;
        if (win.classList.contains("maximized")) return;
        const startX = e.clientX, startY = e.clientY;
        const origL = win.offsetLeft, origT = win.offsetTop;
        const onMove = (ev) => {
          win.style.left = Math.max(0, origL + ev.clientX - startX) + "px";
          win.style.top = Math.max(0, origT + ev.clientY - startY) + "px";
        };
        const onUp = () => {
          window.removeEventListener("mousemove", onMove);
          window.removeEventListener("mouseup", onUp);
        };
        window.addEventListener("mousemove", onMove);
        window.addEventListener("mouseup", onUp);
      });
    }
    // Resizing
    const res = win.querySelector(".resize");
    if (res) {
      res.addEventListener("mousedown", (e) => {
        e.stopPropagation();
        const startX = e.clientX, startY = e.clientY;
        const origW = win.offsetWidth, origH = win.offsetHeight;
        const onMove = (ev) => {
          win.style.width = Math.max(420, origW + ev.clientX - startX) + "px";
          win.style.height = Math.max(280, origH + ev.clientY - startY) + "px";
        };
        const onUp = () => {
          window.removeEventListener("mousemove", onMove);
          window.removeEventListener("mouseup", onUp);
        };
        window.addEventListener("mousemove", onMove);
        window.addEventListener("mouseup", onUp);
      });
    }
  }

  // ==================== 1. TEXT EDITOR APP ====================
  const EditorApp = {
    currentPath: null,
    dirty: false,
    files: [],

    mountHTML() {
      return `
      <section class="window closed" id="win-editor" data-app="editor" style="left:130px;top:70px;width:780px;height:490px">
        <div class="titlebar">
          <div class="traffic">
            <button class="tl close" data-act="close" title="Close"></button>
            <button class="tl min" data-act="min" title="Minimize"></button>
            <button class="tl max" data-act="max" title="Maximize"></button>
          </div>
          <div class="wtitle">Text Editor — Mehta VFS</div>
        </div>
        <div class="m2-banner hidden" id="m2-ed-banner"></div>
        <div class="m2-body">
          <div class="ed-split">
            <aside class="ed-sidebar">
              <div class="ed-side-head">
                <span>VFS Files</span>
                <button class="btn" id="m2-ed-refresh" style="padding:2px 6px;font-size:11px">⟳</button>
              </div>
              <div class="ed-tree" id="m2-ed-tree"></div>
            </aside>
            <div class="ed-main">
              <div class="ed-toolbar">
                <span class="ed-filepath">
                  <span id="m2-ed-path">No file open</span>
                  <span class="ed-dirty hidden" id="m2-ed-dirty" title="Unsaved changes"></span>
                </span>
                <span class="spacer"></span>
                <button class="btn" id="m2-ed-new">New</button>
                <button class="btn" id="m2-ed-saveas">Save As</button>
                <button class="btn primary" id="m2-ed-save">Save</button>
                <button class="btn" id="m2-ed-sync" title="Flush VFS to persistent storage">Sync</button>
                <button class="btn danger" id="m2-ed-del">Delete</button>
              </div>
              <div class="ed-surface">
                <div class="ed-gutter" id="m2-ed-gutter">1</div>
                <textarea class="ed-textarea" id="m2-ed-text" spellcheck="false" placeholder="Select a file from VFS or click New…"></textarea>
              </div>
              <div class="ed-statusbar">
                <span id="m2-ed-status">Ready · Ctrl/Cmd+S to save</span>
                <span class="m2-ed-persist storage-volatile" id="m2-ed-persist">RAMFS · Volatile</span>
                <span class="ed-bytes" id="m2-ed-bytes">0 / ${VFS_MAX_BYTES} B</span>
              </div>
            </div>
          </div>
        </div>
        <div class="resize"></div>
      </section>`;
    },

    init() {
      const area = document.getElementById("m2-ed-text");
      const gutter = document.getElementById("m2-ed-gutter");
      area.addEventListener("input", () => {
        this.setDirty(true);
        this.updateMetrics();
      });
      area.addEventListener("scroll", () => {
        gutter.scrollTop = area.scrollTop;
      });
      document.getElementById("m2-ed-refresh").addEventListener("click", () => this.refreshTree());
      document.getElementById("m2-ed-new").addEventListener("click", () => this.newFile());
      document.getElementById("m2-ed-save").addEventListener("click", () => this.save(false));
      document.getElementById("m2-ed-saveas").addEventListener("click", () => this.save(true));
      document.getElementById("m2-ed-sync").addEventListener("click", async () => {
        if (window.MehtaABI && typeof window.MehtaABI.syncNow === "function") {
          await window.MehtaABI.syncNow();
        }
      });
      document.getElementById("m2-ed-del").addEventListener("click", () => this.remove());
    },

    showBanner(msg, cls) {
      const b = document.getElementById("m2-ed-banner");
      if (!msg) { b.classList.add("hidden"); return; }
      b.className = "m2-banner" + (cls ? " " + cls : "");
      b.textContent = msg;
    },

    setDirty(flag) {
      this.dirty = !!flag;
      document.getElementById("m2-ed-dirty").classList.toggle("hidden", !this.dirty);
    },

    updateMetrics() {
      const val = document.getElementById("m2-ed-text").value;
      const bytes = new TextEncoder().encode(val).length;
      const lines = val.split("\n").length;
      document.getElementById("m2-ed-gutter").textContent =
        Array.from({ length: Math.max(1, lines) }, (_, i) => i + 1).join("\n");
      const el = document.getElementById("m2-ed-bytes");
      el.textContent = `${bytes} / ${VFS_MAX_BYTES} B`;
      el.classList.toggle("over", bytes > VFS_MAX_BYTES);
    },

    async collectFiles(dir, acc) {
      const res = await apiGet("/api/ls?path=" + encodeURIComponent(dir));
      if (!res.ok || !Array.isArray(res.data)) return;
      for (const item of res.data) {
        if (item.type === "dir") {
          await this.collectFiles(item.path, acc);
        } else {
          acc.push(item);
        }
      }
    },

    async refreshTree() {
      const list = [];
      try {
        await this.collectFiles("/", list);
      } catch {
        this.showBanner("Could not reach kernel VFS (/api/ls).", "");
        return;
      }
      this.files = list.sort((a, b) => a.path.localeCompare(b.path));
      const tree = document.getElementById("m2-ed-tree");
      tree.innerHTML = "";
      let lastDir = null;
      for (const f of this.files) {
        const dir = f.path.slice(0, f.path.lastIndexOf("/")) || "/";
        if (dir !== lastDir) {
          lastDir = dir;
          const dh = document.createElement("div");
          dh.className = "ed-tree-dir";
          dh.textContent = dir;
          tree.appendChild(dh);
        }
        const btn = document.createElement("button");
        btn.className = "ed-tree-item" + (f.path === this.currentPath ? " active" : "");
        btn.textContent = "📄 " + f.path.split("/").pop();
        btn.title = `${f.path} (${f.size} B)`;
        btn.addEventListener("click", () => this.openFile(f.path));
        tree.appendChild(btn);
      }
    },

    async openFile(path) {
      if (this.dirty && !confirm("Discard unsaved changes?")) return;
      this.showBanner(null);
      const res = await apiGet("/api/cat?path=" + encodeURIComponent(path));
      if (!res.ok) {
        this.showBanner(`${res.error?.code || "ERROR"}: ${res.error?.message || "Failed to read file"}`, "");
        return;
      }
      this.currentPath = path;
      document.getElementById("m2-ed-path").textContent = path;
      document.getElementById("m2-ed-text").value = res.data.content || "";
      this.setDirty(false);
      this.updateMetrics();
      document.getElementById("m2-ed-status").textContent = `Opened ${path} (${res.data.size} B)`;
      this.refreshTree();
    },

    newFile() {
      const p = prompt("New VFS file path (e.g. /tmp/notes.txt):", "/tmp/untitled.txt");
      if (!p || !p.startsWith("/")) return;
      this.currentPath = p.trim();
      document.getElementById("m2-ed-path").textContent = this.currentPath;
      document.getElementById("m2-ed-text").value = "";
      this.setDirty(true);
      this.updateMetrics();
      this.showBanner("New buffer — press Save to write to kernel VFS.", "info");
    },

    async save(promptPath) {
      let target = this.currentPath;
      if (promptPath || !target) {
        target = prompt("Save file to VFS path:", target || "/tmp/notes.txt");
        if (!target || !target.startsWith("/")) return;
        target = target.trim();
      }
      const raw = document.getElementById("m2-ed-text").value;
      const bytes = new TextEncoder().encode(raw).length;
      if (bytes > VFS_MAX_BYTES) {
        this.showBanner(`EFBIG: File is ${bytes} B (kernel limit is ${VFS_MAX_BYTES} B).`, "");
        return;
      }
      // The HTTP write API is line-oriented; flatten newlines before sending.
      const payload = raw.replace(/\r?\n/g, " ");
      const res = await apiPost("/api/write", { path: target, content: payload });
      if (!res.ok) {
        this.showBanner(`${res.error?.code || "ERROR"}: ${res.error?.message || "Save failed"}`, "");
        return;
      }
      this.currentPath = target;
      document.getElementById("m2-ed-path").textContent = target;
      this.setDirty(false);
      this.showBanner(`Saved ${target} (${res.data.bytes} B)`, "ok");
      document.getElementById("m2-ed-status").textContent = `Saved ${target}`;
      if (window.MehtaABI && typeof window.MehtaABI.refreshStorage === "function") {
        window.MehtaABI.refreshStorage();
      }
      notify("Saved " + target, "ok");
      this.refreshTree();
    },

    async remove() {
      if (!this.currentPath) return;
      if (!confirm(`Delete ${this.currentPath} from kernel VFS?`)) return;
      const res = await apiPost("/api/rm", { path: this.currentPath });
      if (!res.ok) {
        this.showBanner(`${res.error?.code || "ERROR"}: ${res.error?.message || "Delete failed"}`, "");
        return;
      }
      notify("Deleted " + this.currentPath, "ok");
      this.currentPath = null;
      document.getElementById("m2-ed-path").textContent = "No file open";
      document.getElementById("m2-ed-text").value = "";
      this.setDirty(false);
      this.updateMetrics();
      this.refreshTree();
    },
  };

  // ==================== 2. PROCESS MANAGER APP ====================
  const ProcManApp = {
    sortKey: "pid",
    sortAsc: true,
    prevTicks: {},
    timer: null,

    mountHTML() {
      return `
      <section class="window closed" id="win-procman" data-app="procman" style="left:240px;top:95px;width:720px;height:470px">
        <div class="titlebar">
          <div class="traffic">
            <button class="tl close" data-act="close" title="Close"></button>
            <button class="tl min" data-act="min" title="Minimize"></button>
            <button class="tl max" data-act="max" title="Maximize"></button>
          </div>
          <div class="wtitle">Process Manager</div>
          <div class="tb-actions">
            <button class="btn" id="m2-pm-refresh">⟳ Refresh</button>
          </div>
        </div>
        <div class="m2-banner hidden" id="m2-pm-banner"></div>
        <div class="m2-body">
          <div class="pm-toolbar">
            <input class="pm-search" id="m2-pm-search" placeholder="Filter by name or PID…">
            <select class="pm-select" id="m2-pm-state">
              <option value="all">All states</option>
              <option value="RUNNING">Running</option>
              <option value="READY">Ready</option>
              <option value="SLEEPING">Sleeping</option>
              <option value="ZOMBIE">Zombie</option>
            </select>
            <span class="spacer"></span>
            <div class="pm-cap">
              <span id="m2-pm-cap-label">0 / ${PROC_MAX} tasks</span>
              <div class="pm-cap-bar"><div class="pm-cap-fill" id="m2-pm-cap-fill" style="width:0%"></div></div>
            </div>
          </div>
          <div class="pm-table-wrap">
            <table class="pm-table">
              <thead>
                <tr>
                  <th data-sort="pid">PID</th>
                  <th data-sort="name">Name</th>
                  <th data-sort="state">State</th>
                  <th data-sort="ticks">Ticks</th>
                  <th data-sort="cpu">CPU Δ%</th>
                  <th data-sort="prio">Prio</th>
                  <th>Action</th>
                </tr>
              </thead>
              <tbody id="m2-pm-tbody"></tbody>
            </table>
          </div>
          <form class="pm-spawn-row" id="m2-pm-spawn-form">
            <input class="pm-search" id="m2-pm-spawn-name" maxlength="23" placeholder="New task name (e.g. worker)" required>
            <select class="pm-select" id="m2-pm-spawn-prio">
              <option value="1">Prio 1 (High)</option>
              <option value="2" selected>Prio 2 (Normal)</option>
              <option value="3">Prio 3 (Low)</option>
            </select>
            <button class="btn primary" type="submit">＋ Spawn Process</button>
          </form>
        </div>
        <div class="resize"></div>
      </section>`;
    },

    init() {
      document.getElementById("m2-pm-refresh").addEventListener("click", () => this.refresh());
      document.getElementById("m2-pm-search").addEventListener("input", () => this.render(this._lastRows || []));
      document.getElementById("m2-pm-state").addEventListener("change", () => this.render(this._lastRows || []));
      document.querySelectorAll("#win-procman th[data-sort]").forEach((th) => {
        th.addEventListener("click", () => {
          const k = th.dataset.sort;
          if (this.sortKey === k) this.sortAsc = !this.sortAsc;
          else { this.sortKey = k; this.sortAsc = true; }
          this.render(this._lastRows || []);
        });
      });
      document.getElementById("m2-pm-spawn-form").addEventListener("submit", (e) => {
        e.preventDefault();
        this.spawn();
      });
      this.timer = setInterval(() => {
        const win = document.getElementById("win-procman");
        if (win && !win.classList.contains("closed") && !win.classList.contains("minimized")) {
          this.refresh();
        }
      }, loadPrefs().pollMs || 2500);
    },

    showBanner(msg, cls) {
      const b = document.getElementById("m2-pm-banner");
      if (!msg) { b.classList.add("hidden"); return; }
      b.className = "m2-banner" + (cls ? " " + cls : "");
      b.textContent = msg;
    },

    async refresh() {
      const res = await apiGet("/api/ps");
      if (!res.ok || !Array.isArray(res.data)) return;
      let totalDelta = 0;
      const rows = res.data.map((p) => {
        const prev = this.prevTicks[p.pid] ?? p.ticks;
        const delta = Math.max(0, p.ticks - prev);
        this.prevTicks[p.pid] = p.ticks;
        totalDelta += delta;
        return Object.assign({}, p, { _delta: delta });
      });
      rows.forEach((r) => { r.cpu = totalDelta > 0 ? Math.round((r._delta / totalDelta) * 100) : 0; });
      this._lastRows = rows;
      document.getElementById("m2-pm-cap-label").textContent = `${rows.length} / ${PROC_MAX} tasks`;
      document.getElementById("m2-pm-cap-fill").style.width = `${Math.min(100, (rows.length / PROC_MAX) * 100)}%`;
      this.render(rows);
    },

    render(rows) {
      const q = (document.getElementById("m2-pm-search").value || "").trim().toLowerCase();
      const st = document.getElementById("m2-pm-state").value;
      const filtered = rows
        .filter((r) => (!q || r.name.toLowerCase().includes(q) || String(r.pid).includes(q)))
        .filter((r) => (st === "all" || String(r.state).toUpperCase() === st))
        .sort((a, b) => {
          const va = a[this.sortKey], vb = b[this.sortKey];
          const cmp = typeof va === "string" ? va.localeCompare(vb) : (va - vb);
          return this.sortAsc ? cmp : -cmp;
        });

      const tbody = document.getElementById("m2-pm-tbody");
      tbody.innerHTML = filtered.map((p) => {
        const stLower = String(p.state || "").toLowerCase().replace(/[^a-z0-9_-]/g, "");
        const protectedPid = Boolean(p.protected) || p.pid <= 2;
        return `<tr>
          <td>${p.pid}</td>
          <td><strong>${esc(p.name)}</strong></td>
          <td><span class="m2-pill-badge ${stLower}">${esc(p.state)}</span></td>
          <td>${p.ticks}</td>
          <td>${p.cpu || 0}%</td>
          <td>${p.prio}</td>
          <td>${protectedPid
            ? '<span class="muted">system</span>'
            : `<button class="btn danger" data-kill="${p.pid}" style="padding:2px 8px;font-size:11.5px">Kill</button>`}</td>
        </tr>`;
      }).join("");

      tbody.querySelectorAll("button[data-kill]").forEach((btn) => {
        btn.addEventListener("click", () => this.kill(Number(btn.dataset.kill)));
      });
    },

    async spawn() {
      const nameEl = document.getElementById("m2-pm-spawn-name");
      const name = nameEl.value.trim().replace(/\s+/g, "_");
      const prio = document.getElementById("m2-pm-spawn-prio").value;
      if (!name) return;
      const res = await apiPost("/api/abi", { cmd: `spawn ${name} ${prio}` });
      if (!res.ok) {
        const msg = res.error?.message || "spawn failed";
        this.showBanner(`ABI ${res.error?.code || "EINVAL"}: ${msg} (waiting on kernel ABI v1.1 spawn command)`, "info");
        return;
      }
      nameEl.value = "";
      this.showBanner(`Spawned ${name} (PID ${res.data?.pid ?? "?"})`, "ok");
      this.refresh();
    },

    async kill(pid) {
      if (!confirm(`Terminate PID ${pid}?`)) return;
      const res = await apiPost("/api/abi", { cmd: `kill ${pid}` });
      if (!res.ok) {
        const msg = res.error?.message || "kill failed";
        this.showBanner(`ABI ${res.error?.code || "EINVAL"}: ${msg} (waiting on kernel ABI v1.1 kill command)`, "info");
        return;
      }
      this.showBanner(`Terminated PID ${pid}`, "ok");
      this.refresh();
    },
  };

  // ==================== 3. SETTINGS & ABOUT APP ====================
  const SettingsApp = {
    mountHTML() {
      return `
      <section class="window closed" id="win-settings" data-app="settings" style="left:290px;top:85px;width:700px;height:480px">
        <div class="titlebar">
          <div class="traffic">
            <button class="tl close" data-act="close" title="Close"></button>
            <button class="tl min" data-act="min" title="Minimize"></button>
            <button class="tl max" data-act="max" title="Maximize"></button>
          </div>
          <div class="wtitle">Settings &amp; About Mehta OS</div>
        </div>
        <div class="m2-body">
          <div class="set-layout">
            <nav class="set-nav">
              <button class="set-tab active" data-tab="appearance">🎨 Appearance</button>
              <button class="set-tab" data-tab="about">ℹ About Mehta OS</button>
              <button class="set-tab" data-tab="diag">🩺 Diagnostics</button>
            </nav>
            <div class="set-content">
              <div data-pane="appearance">
                <div class="set-section">
                  <h4>Theme &amp; Wallpaper</h4>
                  <div class="set-row">
                    <span>Accent color</span>
                    <div class="swatch-row" id="m2-set-swatches">
                      <button class="swatch" data-color="#7c6cff" style="background:#7c6cff" title="Indigo"></button>
                      <button class="swatch" data-color="#22d3ee" style="background:#22d3ee" title="Cyan"></button>
                      <button class="swatch" data-color="#34d399" style="background:#34d399" title="Emerald"></button>
                      <button class="swatch" data-color="#f59e0b" style="background:#f59e0b" title="Amber"></button>
                      <button class="swatch" data-color="#ec4899" style="background:#ec4899" title="Rose"></button>
                    </div>
                  </div>
                  <div class="set-row">
                    <span>Wallpaper</span>
                    <select class="pm-select" id="m2-set-wall">
                      <option value="nebula">Nebula (Default)</option>
                      <option value="aurora">Aurora Teal</option>
                      <option value="ember">Ember Dusk</option>
                    </select>
                  </div>
                  <div class="set-row">
                    <span>Editor font size</span>
                    <select class="pm-select" id="m2-set-font">
                      <option value="12">12 px</option>
                      <option value="13">13 px</option>
                      <option value="14">14 px</option>
                      <option value="16">16 px</option>
                    </select>
                  </div>
                  <div class="set-row">
                    <span>Reduced motion</span>
                    <input type="checkbox" id="m2-set-motion">
                  </div>
                </div>
              </div>

              <div data-pane="about" class="hidden">
                <div class="set-section">
                  <div class="about-hero">
                    <div class="about-badge">M</div>
                    <div>
                      <div style="font-size:16px;font-weight:700" id="m2-ab-os">Mehta OS</div>
                      <div class="muted" style="font-size:12.5px" id="m2-ab-sub">x86-32 Multiboot Kernel · NDJSON ABI v1.3</div>
                    </div>
                  </div>
                </div>
                <div class="set-section" id="m2-ab-kv"></div>
              </div>

              <div data-pane="diag" class="hidden">
                <div class="set-section">
                  <h4>Kernel Self-Test &amp; Power</h4>
                  <div class="set-row">
                    <span>Run kernel <code>selftest</code> suite over serial</span>
                    <button class="btn primary" id="m2-diag-run">Run Diagnostics</button>
                    <button class="btn" id="m2-diag-sync">Sync Storage</button>
                  </div>
                  <div class="set-row">
                    <span>Reboot live QEMU kernel (clears in-memory VFS)</span>
                    <button class="btn danger" id="m2-diag-reboot">Reboot Kernel</button>
                  </div>
                  <pre class="diag-out hidden" id="m2-diag-out"></pre>
                </div>
              </div>
            </div>
          </div>
        </div>
        <div class="resize"></div>
      </section>`;
    },

    init() {
      const prefs = loadPrefs();
      document.querySelectorAll("#win-settings .set-tab").forEach((tab) => {
        tab.addEventListener("click", () => {
          document.querySelectorAll("#win-settings .set-tab").forEach((t) => t.classList.remove("active"));
          tab.classList.add("active");
          const target = tab.dataset.tab;
          document.querySelectorAll("#win-settings [data-pane]").forEach((p) => {
            p.classList.toggle("hidden", p.dataset.pane !== target);
          });
          if (target === "about") this.refreshAbout();
        });
      });

      const syncSwatches = (c) => {
        document.querySelectorAll("#m2-set-swatches .swatch").forEach((s) => {
          s.classList.toggle("active", s.dataset.color === c);
        });
      };
      syncSwatches(prefs.accent);
      document.querySelectorAll("#m2-set-swatches .swatch").forEach((s) => {
        s.addEventListener("click", () => {
          const p = loadPrefs(); p.accent = s.dataset.color; savePrefs(p); syncSwatches(p.accent);
        });
      });

      const wall = document.getElementById("m2-set-wall");
      wall.value = prefs.wallpaper;
      wall.addEventListener("change", () => { const p = loadPrefs(); p.wallpaper = wall.value; savePrefs(p); });

      const font = document.getElementById("m2-set-font");
      font.value = String(prefs.fontSize);
      font.addEventListener("change", () => { const p = loadPrefs(); p.fontSize = Number(font.value); savePrefs(p); });

      const mot = document.getElementById("m2-set-motion");
      mot.checked = !!prefs.reducedMotion;
      mot.addEventListener("change", () => { const p = loadPrefs(); p.reducedMotion = mot.checked; savePrefs(p); });

      document.getElementById("m2-diag-run").addEventListener("click", async () => {
        const out = document.getElementById("m2-diag-out");
        out.classList.remove("hidden");
        out.textContent = "Running kernel selftest…";
        const res = await apiPost("/api/shell", { cmd: "selftest" });
        out.textContent = res.ok ? (res.output || "(no output)") : (res.error?.message || "Failed");
      });

      document.getElementById("m2-diag-sync").addEventListener("click", async () => {
        if (window.MehtaABI && typeof window.MehtaABI.syncNow === "function") {
          await window.MehtaABI.syncNow();
          this.refreshAbout();
        }
      });

      document.getElementById("m2-diag-reboot").addEventListener("click", async () => {
        const isPersistent = !!(window.MehtaABI && window.MehtaABI.storage && window.MehtaABI.storage.persistent);
        const msg = isPersistent
          ? "Reboot the live Mehta OS kernel? Synced ATA files will persist across reboot."
          : "Reboot the live Mehta OS kernel? Volatile RAMFS changes will be lost.";
        if (!confirm(msg)) return;
        const res = await apiPost("/api/reboot", {});
        notify(res.ok ? `Kernel rebooted (boot #${res.boots})` : "Reboot failed", res.ok ? "ok" : "bad");
        if (window.MehtaABI && typeof window.MehtaABI.probe === "function") {
          await window.MehtaABI.probe();
        }
        this.refreshAbout();
      });
    },

    async refreshAbout() {
      const [h, s, stRes] = await Promise.all([apiGet("/api/health"), apiGet("/api/status"), apiGet("/api/storage")]);
      const d = (s && s.data) || {};
      const st = (stRes && stRes.ok && stRes.data) || (d.storage) || {};
      const abiVer = (s && s.abi) || h.abi || "1.2";
      document.getElementById("m2-ab-os").textContent = `${d.os || h.os || "Mehta OS"} ${d.version || h.version || "0.2.0"}`;
      document.getElementById("m2-ab-sub").textContent = `${d.arch || "x86-32"} · ABI v${abiVer} · QEMU PID ${h.qemu_pid || "—"}`;
      const storageSummary = st.persistent
        ? `${String(st.backend || "ata").toUpperCase()} (${st.fs || "mehtafs"}, gen ${st.generation != null ? st.generation : 0}${st.dirty ? ", dirty" : ""}${st.last_error && st.last_error !== "none" ? ", " + st.last_error : ""})`
        : "RAMFS · Volatile (lost on reboot)";
      const rows = [
        ["Uptime", `${((d.uptime_ms || 0) / 1000).toFixed(1)} s (${d.ticks || 0} ticks)`],
        ["Kernel Heap", `${d.heap_used || 0} / ${d.heap_total || 0} B (${d.heap_free || 0} B free)`],
        ["Active Processes", `${d.procs || 0} / ${PROC_MAX}`],
        ["VFS Nodes", `${d.vfs_nodes || 0} / 48`],
        ["Storage", storageSummary],
        ["Sectors / Last Sync", st.persistent ? `${st.sectors_total || 0} sectors · ${st.last_sync_ms || 0} ms` : "—"],
        ["Transport", h.transport || "COM1 NDJSON"],
        ["Boot Count", String(h.boots || 1)],
      ];
      const kv = document.getElementById("m2-ab-kv");
      kv.textContent = "";
      const h4 = document.createElement("h4");
      h4.textContent = "Live Kernel Telemetry";
      kv.appendChild(h4);
      for (const [k, v] of rows) {
        const row = document.createElement("div");
        row.className = "set-row";
        const lk = document.createElement("span");
        lk.className = "muted";
        lk.textContent = k;
        const lv = document.createElement("span");
        lv.textContent = v;
        row.appendChild(lk);
        row.appendChild(lv);
        kv.appendChild(row);
      }
    },
  };

  // ==================== 4. COMMAND PALETTE (Cmd/Ctrl+K) ====================
  const Palette = {
    open: false,
    idx: 0,
    items: [],

    mountHTML() {
      return `
      <div id="cmd-palette" class="hidden" role="dialog" aria-modal="true" aria-label="Command Palette">
        <div class="cp-box">
          <div class="cp-input-wrap">
            <span>⌘</span>
            <input class="cp-input" id="m2-cp-input" placeholder="Search apps, VFS files, or actions…" autocomplete="off" spellcheck="false">
            <span class="cp-kbd">ESC</span>
          </div>
          <div class="cp-list" id="m2-cp-list"></div>
          <div class="cp-foot">
            <span>↑↓ Navigate · ↵ Run</span>
            <span>Mehta OS Launcher</span>
          </div>
        </div>
      </div>`;
    },

    init() {
      const overlay = document.getElementById("cmd-palette");
      const input = document.getElementById("m2-cp-input");
      overlay.addEventListener("mousedown", (e) => { if (e.target === overlay) this.hide(); });
      input.addEventListener("input", () => { this.idx = 0; this.render(); });
      input.addEventListener("keydown", (e) => {
        if (e.key === "ArrowDown") { e.preventDefault(); this.idx = Math.min(this.filtered.length - 1, this.idx + 1); this.render(); }
        else if (e.key === "ArrowUp") { e.preventDefault(); this.idx = Math.max(0, this.idx - 1); this.render(); }
        else if (e.key === "Enter") { e.preventDefault(); const it = this.filtered[this.idx]; if (it) { this.hide(); it.run(); } }
        else if (e.key === "Escape") { e.preventDefault(); this.hide(); }
      });
    },

    async show() {
      this.open = true;
      this.idx = 0;
      const overlay = document.getElementById("cmd-palette");
      const input = document.getElementById("m2-cp-input");
      overlay.classList.remove("hidden");
      input.value = "";
      input.focus();
      const base = [
        { label: "Open Terminal", sub: "App", run: () => openAppWindow("terminal") },
        { label: "Open Files", sub: "App", run: () => openAppWindow("files") },
        { label: "Open System Monitor", sub: "App", run: () => openAppWindow("monitor") },
        { label: "Open ABI Inspector", sub: "App", run: () => openAppWindow("abi") },
        { label: "Open Text Editor", sub: "M2 App", run: () => openAppWindow("editor") },
        { label: "Open Process Manager", sub: "M2 App", run: () => openAppWindow("procman") },
        { label: "Open Settings & About", sub: "M2 App", run: () => openAppWindow("settings") },
        { label: "New VFS File", sub: "Action", run: () => { openAppWindow("editor"); EditorApp.newFile(); } },
        { label: "Run Kernel Diagnostics (selftest)", sub: "Action", run: () => { openAppWindow("settings"); document.querySelector('#win-settings [data-tab="diag"]').click(); document.getElementById("m2-diag-run").click(); } },
      ];
      const files = [];
      try { await EditorApp.collectFiles("/", files); } catch {}
      const fileItems = files.map((f) => ({
        label: f.path,
        sub: `Open in Text Editor (${f.size} B)`,
        run: () => { openAppWindow("editor"); EditorApp.openFile(f.path); },
      }));
      this.items = base.concat(fileItems);
      this.render();
    },

    hide() {
      this.open = false;
      document.getElementById("cmd-palette").classList.add("hidden");
    },

    render() {
      const q = (document.getElementById("m2-cp-input").value || "").trim().toLowerCase();
      this.filtered = !q
        ? this.items
        : this.items.filter((it) => it.label.toLowerCase().includes(q) || it.sub.toLowerCase().includes(q));
      const list = document.getElementById("m2-cp-list");
      if (!this.filtered.length) {
        list.innerHTML = '<div class="cp-empty">No matching apps, files, or actions.</div>';
        return;
      }
      list.innerHTML = this.filtered.map((it, i) => `
        <button class="cp-item${i === this.idx ? " selected" : ""}" data-i="${i}">
          <span>${esc(it.label)}</span>
          <span class="cp-item-sub">${esc(it.sub)}</span>
        </button>`).join("");
      list.querySelectorAll(".cp-item").forEach((btn) => {
        btn.addEventListener("click", () => {
          const it = this.filtered[Number(btn.dataset.i)];
          this.hide();
          if (it) it.run();
        });
      });
    },
  };

  // ==================== BOOTSTRAP ====================
  function bootstrap() {
    applyPrefs(loadPrefs());
    const desktop = document.getElementById("desktop");
    if (!desktop) return;

    // Inject windows & palette
    desktop.insertAdjacentHTML("beforeend", EditorApp.mountHTML() + ProcManApp.mountHTML() + SettingsApp.mountHTML());
    document.body.insertAdjacentHTML("beforeend", Palette.mountHTML());

    // Inject topbar menu items, desktop icons, and dock items
    const tbMenu = document.querySelector(".tb-menu");
    const icons = document.querySelector(".desktop-icons");
    const dock = document.getElementById("dock");
    const m2Entries = [
      { id: "editor", name: "Editor", full: "Text Editor", glyph: "✎", cls: "g-editor" },
      { id: "procman", name: "Processes", full: "Process Manager", glyph: "⚙", cls: "g-proc" },
      { id: "settings", name: "Settings", full: "Settings", glyph: "☀", cls: "g-set" },
    ];
    for (const app of m2Entries) {
      if (tbMenu) tbMenu.insertAdjacentHTML("beforeend", `<button data-open="${app.id}">${app.name}</button>`);
      if (icons) icons.insertAdjacentHTML("beforeend", `<button class="dicon" data-open="${app.id}"><span class="di-glyph ${app.cls}">${app.glyph}</span><span>${app.full}</span></button>`);
      if (dock) dock.insertAdjacentHTML("beforeend", `<button class="dock-item" data-open="${app.id}" title="${app.full}"><span class="di-glyph ${app.cls}">${app.glyph}</span><i class="dot"></i></button>`);
    }
    if (tbMenu) {
      tbMenu.insertAdjacentHTML("beforeend", `<button id="m2-open-palette" title="Command Palette (Ctrl/Cmd+K)">⌘K</button>`);
      document.getElementById("m2-open-palette").addEventListener("click", () => Palette.show());
    }

    // Bind chrome & openers for the 3 M2 windows
    ["editor", "procman", "settings"].forEach((id) => {
      const win = document.getElementById("win-" + id);
      if (win) bindWindowChrome(win);
      document.querySelectorAll(`[data-open="${id}"]`).forEach((btn) => {
        btn.addEventListener("click", () => openAppWindow(id));
      });
    });

    EditorApp.init();
    ProcManApp.init();
    SettingsApp.init();
    Palette.init();

    // Global keyboard shortcuts
    window.addEventListener("keydown", (e) => {
      if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === "k") {
        e.preventDefault();
        Palette.open ? Palette.hide() : Palette.show();
      } else if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === "s") {
        const win = document.getElementById("win-editor");
        if (win && win.classList.contains("focused") && !win.classList.contains("closed")) {
          e.preventDefault();
          EditorApp.save(false);
        }
      }
    });

    window.MehtaM2 = { EditorApp, ProcManApp, SettingsApp, Palette, openAppWindow };
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", bootstrap);
  } else {
    bootstrap();
  }
})();
