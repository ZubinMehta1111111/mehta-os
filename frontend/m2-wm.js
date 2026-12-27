/* Mehta OS M2 Window Manager & ABI v1.1 Capability Layer
 * Non-destructive upgrade over v0.2.0 app.js; unifies v0.2.0 + M2 windows,
 * computes dynamic dock-safe geometry, adds snap zones, keyboard navigation,
 * heap pressure colors, layout persistence, and ABI v1.1 capability gating.
 */
(function () {
  "use strict";

  const LAYOUT_KEY = "mehta_os_wm_layout_v1";
  const DOCK_RESERVE = 88;
  const SNAP_EDGE = 20;
  let zTop = 30;
  let snapGhost = null;
  let activeSnapSide = null;
  const savedRects = new WeakMap();

  function showStorageToast(msg, kind) {
    const box = document.getElementById("toasts");
    if (!box) return;
    const t = document.createElement("div");
    t.className = "toast " + (kind || "ok");
    t.textContent = String(msg);
    box.appendChild(t);
    setTimeout(() => {
      t.style.opacity = "0";
      setTimeout(() => t.remove(), 220);
    }, 3200);
  }

  const ABI = {
    version: "1.3",
    capabilities: new Set(),
    syncing: false,
    storage: {
      backend: "ramfs",
      persistent: false,
      dirty: false,
      fs: "ramfs",
      generation: 0,
      last_sync_ms: 0,
      sectors_total: 0,
      last_error: null,
    },
    has(cap) {
      return this.capabilities.has(cap);
    },
    async refreshStorage() {
      try {
        const res = await fetch("/api/storage", { cache: "no-store" });
        const json = await res.json();
        if (json && json.ok && json.data && typeof json.data === "object") {
          this.storage = Object.assign({}, this.storage, json.data);
          updateStorageChip();
          window.dispatchEvent(new CustomEvent("mehta:storage-updated", { detail: this.storage }));
        }
      } catch {
        // Keep current storage snapshot on transient bridge error
      }
      return this.storage;
    },
    async syncNow() {
      if (this.syncing) return null;
      this.syncing = true;
      updateStorageChip();
      try {
        const res = await fetch("/api/sync", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: "{}",
        });
        const json = await res.json();
        this.syncing = false;
        if (json && json.ok && json.data) {
          const d = json.data;
          await this.refreshStorage();
          if (this.storage.persistent) {
            const gen = d.generation != null ? d.generation : this.storage.generation;
            const sec = d.sectors_written != null ? d.sectors_written : 0;
            const ms = d.sync_ms != null ? d.sync_ms : 0;
            showStorageToast(
              d.flushed
                ? "Synced to disk (gen " + gen + ", " + sec + " sectors, " + ms + " ms)"
                : "Storage already clean (gen " + gen + ")",
              "ok"
            );
          } else {
            showStorageToast("RAMFS · Volatile — no persistent disk attached", "ok");
          }
          return json;
        }
        const errMsg = (json && json.error && json.error.message) || "Disk sync failed";
        await this.refreshStorage();
        showStorageToast("Sync failed: " + errMsg, "bad");
        return json;
      } catch (err) {
        this.syncing = false;
        updateStorageChip();
        showStorageToast("Sync failed: bridge unreachable", "bad");
        return { ok: false, error: { code: "EIO", message: String(err) } };
      }
    },
    async probe() {
      try {
        const res = await fetch("/api/status", { cache: "no-store" });
        const json = await res.json();
        if (json && json.abi) this.version = String(json.abi);
        const data = (json && json.data) || {};
        if (Array.isArray(data.capabilities)) {
          this.capabilities = new Set(data.capabilities);
        }
        if (data.storage && typeof data.storage === "object") {
          this.storage = Object.assign({}, this.storage, data.storage);
        }
        updateStorageChip();
        await this.refreshStorage();
        window.dispatchEvent(new CustomEvent("mehta:abi-ready", { detail: this }));
      } catch {
        // Keep safe v1.0 defaults if bridge is still booting
      }
      return this;
    },
  };

  function getDesktop() {
    return document.getElementById("desktop");
  }

  const RIGHT_ICON_RESERVE = 112;

  function usableArea() {
    const desk = getDesktop();
    const fullW = desk ? desk.clientWidth : window.innerWidth;
    const showIcons = document.body && document.body.classList.contains("show-desktop-icons");
    const w = Math.max(420, fullW - (showIcons && fullW > 960 ? RIGHT_ICON_RESERVE : 0));
    const h = Math.max(300, (desk ? desk.clientHeight : window.innerHeight - 34) - DOCK_RESERVE);
    return { w, h };
  }

  function computeDefaultRect(appId) {
    const { w, h } = usableArea();
    const pad = 14;
    const gap = 14;
    const maxW = Math.max(380, w - pad * 2);
    const maxH = Math.max(260, h - pad * 2);
    // Non-overlapping macOS boot pair: AI Studio (left, primary) + Terminal (right)
    if (appId === "ai") {
      const margin = 24;
      const gapX = 18;
      const aiW = Math.min(maxW, Math.max(600, Math.floor((w - margin * 2 - gapX) * 0.56)));
      const aiH = Math.min(maxH, Math.max(460, Math.min(628, h - 36)));
      return { left: margin, top: 22, width: aiW, height: aiH };
    }
    if (appId === "terminal") {
      const margin = 24;
      const gapX = 18;
      const aiW = Math.min(maxW, Math.max(600, Math.floor((w - margin * 2 - gapX) * 0.56)));
      const left = margin + aiW + gapX;
      const width = Math.max(440, w - left - margin);
      const height = Math.min(maxH, Math.max(460, Math.min(628, h - 36)));
      return { left, top: 22, width, height };
    }
    if (appId === "monitor") {
      const width = Math.min(maxW, 600);
      const height = Math.min(maxH, 580);
      return { left: Math.max(pad, Math.round((w - width) / 2)), top: 28, width, height };
    }
    const presets = {
      files:    { x: 0.08, y: 0.07, rw: 0.66, rh: 0.72, minW: 600, minH: 380 },
      abi:      { x: 0.14, y: 0.10, rw: 0.60, rh: 0.66, minW: 540, minH: 360 },
      editor:   { x: 0.08, y: 0.06, rw: 0.68, rh: 0.76, minW: 600, minH: 400 },
      procman:  { x: 0.12, y: 0.08, rw: 0.64, rh: 0.72, minW: 560, minH: 380 },
      settings: { x: 0.16, y: 0.10, rw: 0.58, rh: 0.70, minW: 520, minH: 380 },
    };
    const p = presets[appId] || { x: 0.12, y: 0.08, rw: 0.58, rh: 0.68, minW: 480, minH: 340 };
    const width = Math.min(maxW, Math.max(p.minW, Math.round(w * p.rw)));
    const height = Math.min(maxH, Math.max(p.minH, Math.round(h * p.rh)));
    const left = Math.max(pad, Math.min(w - width - pad, Math.round(w * p.x)));
    const top = Math.max(pad, Math.min(h - height - pad, Math.round(h * p.y)));
    return { left, top, width, height };
  }

  function applyRect(win, r) {
    win.style.left = r.left + "px";
    win.style.top = r.top + "px";
    win.style.width = r.width + "px";
    win.style.height = r.height + "px";
  }

  function allWindows() {
    return Array.from(document.querySelectorAll(".window"));
  }

  function visibleWindows() {
    return allWindows().filter(
      (w) => !w.classList.contains("closed") && !w.classList.contains("minimized")
    );
  }

  function ensureSnapGhost() {
    if (snapGhost) return snapGhost;
    snapGhost = document.createElement("div");
    snapGhost.id = "m2-snap-ghost";
    document.body.appendChild(snapGhost);
    return snapGhost;
  }

  function showSnapGhost(side) {
    const desk = getDesktop();
    if (!desk) return;
    const g = ensureSnapGhost();
    const r = desk.getBoundingClientRect();
    const h = Math.max(200, r.height - DOCK_RESERVE - 16);
    if (side === "left") {
      g.style.left = (r.left + 8) + "px";
      g.style.top = (r.top + 8) + "px";
      g.style.width = (r.width / 2 - 12) + "px";
      g.style.height = h + "px";
    } else if (side === "right") {
      g.style.left = (r.left + r.width / 2 + 4) + "px";
      g.style.top = (r.top + 8) + "px";
      g.style.width = (r.width / 2 - 12) + "px";
      g.style.height = h + "px";
    }
    g.classList.add("visible");
    activeSnapSide = side;
  }

  function hideSnapGhost() {
    if (snapGhost) snapGhost.classList.remove("visible");
    activeSnapSide = null;
  }

  function saveRect(win) {
    if (win.classList.contains("snap-left") || win.classList.contains("snap-right") || win.classList.contains("maximized")) {
      return;
    }
    savedRects.set(win, {
      left: win.style.left,
      top: win.style.top,
      width: win.style.width,
      height: win.style.height,
    });
  }

  function restoreRect(win) {
    const r = savedRects.get(win);
    if (!r) return;
    if (r.left) win.style.left = r.left;
    if (r.top) win.style.top = r.top;
    if (r.width) win.style.width = r.width;
    if (r.height) win.style.height = r.height;
  }

  function persistLayout() {
    const out = {};
    allWindows().forEach((w) => {
      const app = w.dataset.app;
      if (!app) return;
      out[app] = {
        left: w.style.left,
        top: w.style.top,
        width: w.style.width,
        height: w.style.height,
      };
    });
    try {
      localStorage.setItem(LAYOUT_KEY, JSON.stringify(out));
    } catch {
      // Ignore storage quota errors
    }
  }

  function loadLayout() {
    try {
      return JSON.parse(localStorage.getItem(LAYOUT_KEY) || "{}");
    } catch {
      return {};
    }
  }

  function clampWindow(win) {
    if (!win || win.classList.contains("maximized") || win.classList.contains("snap-left") || win.classList.contains("snap-right")) {
      return;
    }
    const { w: deskW, h: deskH } = usableArea();
    const maxW = Math.max(360, deskW - 16);
    const maxH = Math.max(220, deskH - 16);
    const curW = parseInt(win.style.width, 10) || win.offsetWidth || 640;
    const curH = parseInt(win.style.height, 10) || win.offsetHeight || 420;
    const width = Math.min(curW, maxW);
    const height = Math.min(curH, maxH);
    const curL = parseInt(win.style.left, 10) || win.offsetLeft || 16;
    const curT = parseInt(win.style.top, 10) || win.offsetTop || 16;
    const left = Math.max(8, Math.min(deskW - width - 8, curL));
    const top = Math.max(8, Math.min(deskH - height - 8, curT));
    applyRect(win, { left, top, width, height });
  }

  function syncChrome() {
    const focused = allWindows().find(
      (w) => w.classList.contains("focused") && !w.classList.contains("closed") && !w.classList.contains("minimized")
    );
    const activeChip = document.getElementById("m2-active-app");
    if (activeChip) {
      if (focused) {
        const titleEl = focused.querySelector(".wtitle");
        activeChip.textContent = titleEl ? titleEl.textContent.split("—")[0].trim() : focused.dataset.app;
        activeChip.classList.remove("hidden");
      } else {
        activeChip.classList.add("hidden");
      }
    }
    document.querySelectorAll(".dock-item[data-open]").forEach((btn) => {
      const appId = btn.dataset.open;
      const w = document.getElementById("win-" + appId);
      const isOpen = w && !w.classList.contains("closed");
      const isMin = isOpen && w.classList.contains("minimized");
      const isFocused = isOpen && !isMin && w.classList.contains("focused");
      btn.classList.toggle("active", !!isOpen);
      btn.classList.toggle("minimized", !!isMin);
      btn.classList.toggle("focused-app", !!isFocused);
    });
  }

  function updateStorageChip() {
    const st = ABI.storage || {};
    const persistent = !!st.persistent;
    const dirty = !!st.dirty || !!ABI.syncing;
    const hasErr = Boolean(st.last_error && st.last_error !== "none" && st.last_error !== "OK");
    const backend = String(st.backend || "ramfs");
    const backendLabel = backend.toLowerCase().includes("ata") ? "ATA" : backend.toUpperCase();
    const gen = typeof st.generation === "number" ? st.generation : 0;

    let label = "RAMFS · Volatile";
    let stateClass = "storage-volatile";
    let tip = "In-memory kernel VFS — changes are lost on reboot. Click to check sync.";

    if (hasErr) {
      label = "Disk EIO";
      stateClass = "storage-err";
      tip = "Storage error (" + String(st.last_error) + "). Click to retry sync.";
    } else if (dirty) {
      label = "Syncing";
      stateClass = "storage-dirty";
      tip = "Pending writes to " + backendLabel + " — click to flush now.";
    } else if (persistent) {
      label = backendLabel + " · Synced (gen " + gen + ")";
      stateClass = "storage-ok";
      tip = "Persistent " + backendLabel + " (" + String(st.fs || "mehtafs") + ", gen " + gen + "). Click to sync now.";
    }

    const chip = document.getElementById("m2-storage-chip");
    if (chip) {
      chip.textContent = label;
      chip.classList.remove("persistent", "storage-ok", "storage-dirty", "storage-err", "storage-volatile");
      chip.classList.add(stateClass);
      if (persistent && !hasErr && !dirty) chip.classList.add("persistent");
      chip.title = tip;
      chip.setAttribute("aria-label", label);
    }

    // Update Files sidebar reboot warning: show reboot-loss warning ONLY on ramfs
    const sideNote = document.querySelector("#win-files .side-note");
    if (sideNote) {
      sideNote.textContent = persistent
        ? "Persistent " + backendLabel + " storage active (gen " + gen + "). Files survive kernel reboot."
        : "Live in-memory filesystem of the running x86 kernel. Changes are lost on kernel reboot.";
    }

    // Update Editor persistence pill if present
    const edPill = document.getElementById("m2-ed-persist");
    if (edPill) {
      edPill.textContent = label;
      edPill.className = "m2-ed-persist " + stateClass;
      edPill.title = tip;
    }
  }

  function watchHeapBar() {
    const bar = document.getElementById("heap-bar");
    if (!bar) return;
    const applyPressure = () => {
      const pct = parseFloat(bar.style.width) || 0;
      bar.classList.remove("pressure-ok", "pressure-warn", "pressure-bad");
      if (pct >= 85) bar.classList.add("pressure-bad");
      else if (pct >= 70) bar.classList.add("pressure-warn");
      else bar.classList.add("pressure-ok");
    };
    applyPressure();
    new MutationObserver(applyPressure).observe(bar, { attributes: true, attributeFilter: ["style"] });
  }

  function injectTopbarChips() {
    const left = document.querySelector("#topbar .tb-left");
    if (left && !document.getElementById("m2-active-app")) {
      const pill = document.createElement("span");
      pill.id = "m2-active-app";
      pill.className = "hidden";
      left.appendChild(pill);
    }
    const right = document.querySelector("#topbar .tb-right");
    if (right && !document.getElementById("m2-storage-chip")) {
      const chip = document.createElement("button");
      chip.type = "button";
      chip.id = "m2-storage-chip";
      chip.className = "chip storage-chip storage-volatile";
      chip.textContent = "RAMFS · Volatile";
      chip.addEventListener("click", () => { ABI.syncNow(); });
      const badge = document.getElementById("conn-badge");
      right.insertBefore(chip, badge || null);
    }
  }

  function focus(win) {
    if (!win) return;
    allWindows().forEach((w) => w.classList.remove("focused"));
    win.classList.add("focused");
    const currentMax = allWindows().reduce(
      (m, w) => Math.max(m, parseInt(w.style.zIndex || "10", 10) || 10),
      zTop
    );
    zTop = currentMax + 1;
    win.style.zIndex = String(zTop);
    syncChrome();
  }

  function snap(win, side) {
    if (!win) return;
    saveRect(win);
    win.classList.remove("maximized", "snap-left", "snap-right");
    if (side === "left" || side === "right") {
      win.classList.add("snap-" + side);
    } else {
      restoreRect(win);
    }
    focus(win);
  }

  function enhanceWindow(win) {
    if (!win || win.dataset.m2WmBound) return;
    win.dataset.m2WmBound = "1";

    const appId = win.dataset.app;
    const layout = loadLayout();
    const saved = appId && layout[appId];
    if (saved) {
      if (saved.left) win.style.left = saved.left;
      if (saved.top) win.style.top = saved.top;
      if (saved.width) win.style.width = saved.width;
      if (saved.height) win.style.height = saved.height;
      clampWindow(win);
    } else {
      applyRect(win, computeDefaultRect(appId));
    }

    // Keep ABI Inspector, Files, and Monitor dock-ready (closed) on initial boot so AI Studio + Terminal open cleanly side-by-side
    if ((appId === "abi" || appId === "files" || appId === "monitor") && !saved) {
      win.classList.add("closed");
    }

    win.addEventListener("mousedown", () => focus(win));

    const tb = win.querySelector(".titlebar");
    if (tb) {
      tb.addEventListener("mousedown", (e) => {
        if (e.target.closest("button, input, label")) return;
        if (win.classList.contains("snap-left") || win.classList.contains("snap-right")) {
          win.classList.remove("snap-left", "snap-right");
          restoreRect(win);
        }
        const onMove = (ev) => {
          const desk = getDesktop();
          if (!desk || window.innerWidth <= 960) return;
          const r = desk.getBoundingClientRect();
          if (ev.clientX <= r.left + SNAP_EDGE) showSnapGhost("left");
          else if (ev.clientX >= r.right - SNAP_EDGE) showSnapGhost("right");
          else hideSnapGhost();
        };
        const onUp = () => {
          document.removeEventListener("mousemove", onMove);
          document.removeEventListener("mouseup", onUp);
          if (activeSnapSide) {
            snap(win, activeSnapSide);
            hideSnapGhost();
          } else {
            clampWindow(win);
            persistLayout();
          }
        };
        document.addEventListener("mousemove", onMove);
        document.addEventListener("mouseup", onUp);
      });
    }

    win.querySelectorAll(".tl").forEach((b) => {
      b.addEventListener("click", () => setTimeout(syncChrome, 0));
    });
  }

  function cycleWindows(reverse) {
    const vis = visibleWindows().sort(
      (a, b) => (parseInt(a.style.zIndex || "0", 10) || 0) - (parseInt(b.style.zIndex || "0", 10) || 0)
    );
    if (vis.length < 2) return;
    focus(reverse ? vis[vis.length - 2] : vis[0]);
  }

  function bindGlobalShortcuts() {
    document.addEventListener("keydown", (e) => {
      const inField = e.target && /^(INPUT|TEXTAREA|SELECT)$/.test(e.target.tagName);
      if (e.altKey && e.key === "Tab") {
        e.preventDefault();
        cycleWindows(e.shiftKey);
        return;
      }
      if (e.altKey && (e.key === "ArrowLeft" || e.key === "ArrowRight" || e.key === "ArrowUp")) {
        const focused = allWindows().find((w) => w.classList.contains("focused"));
        if (!focused) return;
        e.preventDefault();
        if (e.key === "ArrowLeft") snap(focused, "left");
        else if (e.key === "ArrowRight") snap(focused, "right");
        else {
          focused.classList.remove("snap-left", "snap-right");
          focused.classList.toggle("maximized");
        }
        return;
      }
      if (!inField && (e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "w") {
        const focused = allWindows().find((w) => w.classList.contains("focused") && !w.classList.contains("closed"));
        if (focused) {
          e.preventDefault();
          focused.classList.add("closed");
          focused.classList.remove("minimized", "focused");
          syncChrome();
        }
      }
    });
  }

  function resetLayout() {
    try { localStorage.removeItem(LAYOUT_KEY); } catch {}
    allWindows().forEach((w) => {
      w.classList.remove("maximized", "snap-left", "snap-right");
      applyRect(w, computeDefaultRect(w.dataset.app));
    });
    syncChrome();
  }

  function init() {
    injectTopbarChips();
    allWindows().forEach(enhanceWindow);
    watchHeapBar();
    const desk = getDesktop();
    if (desk) {
      new MutationObserver((muts) => {
        muts.forEach((m) => {
          m.addedNodes.forEach((n) => {
            if (n.nodeType === 1 && n.classList.contains("window")) enhanceWindow(n);
          });
        });
        syncChrome();
      }).observe(desk, { childList: true });
    }
    window.addEventListener("resize", () => allWindows().forEach(clampWindow));
    bindGlobalShortcuts();
    syncChrome();
    ABI.probe();
  }

  window.MehtaWM = { focus, snap, clampWindow, computeDefaultRect, syncChrome, resetLayout, enhanceWindow };
  window.MehtaABI = ABI;

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", init);
  } else {
    init();
  }
})();
