/* Mehta OS — Obsidian Pro Visual System & M2 Polish Pass
 * CSP-clean (no data: URIs, no eval, no innerHTML on untrusted text).
 * Provides:
 *   - Bespoke procedural obsidian-horizon architectural wallpaper (<canvas id="m2-wallpaper">)
 *   - Cohesive vector SVG iconography across all desktop & dock icons
 *   - Window open animation, frosted dock tooltips, 1-click Tile button
 *   - XSS-safe ABI Inspector NDJSON syntax highlighting
 *   - System Monitor #heap-bar thresholds & new-event flash
 */
(() => {
  "use strict";

  const SVG_NS = "http://www.w3.org/2000/svg";
  const TOPBAR_H = 32;
  const DOCK_H = 82;
  const GAP = 12;

  /* ── 1. Bespoke Architectural Obsidian Horizon Wallpaper ───────────── */
  function renderWallpaper() {
    const desk = document.getElementById("desktop");
    if (!desk) return;
    let canvas = document.getElementById("m2-wallpaper");
    if (!canvas) {
      canvas = document.createElement("canvas");
      canvas.id = "m2-wallpaper";
      desk.insertBefore(canvas, desk.firstChild);
    }

    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const w = desk.clientWidth || window.innerWidth;
    const h = desk.clientHeight || window.innerHeight - TOPBAR_H;
    canvas.width = Math.max(1, Math.floor(w * dpr));
    canvas.height = Math.max(1, Math.floor(h * dpr));
    const ctx = canvas.getContext("2d");
    if (!ctx) return;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);

    // Deep obsidian base sky
    const sky = ctx.createLinearGradient(0, 0, w * 0.45, h);
    sky.addColorStop(0, "#05070b");
    sky.addColorStop(0.5, "#0a0f18");
    sky.addColorStop(1, "#070a11");
    ctx.fillStyle = sky;
    ctx.fillRect(0, 0, w, h);

    // Subtle atmospheric horizon glow (ice-cobalt, restrained)
    const glow1 = ctx.createRadialGradient(w * 0.72, h * 0.24, 10, w * 0.72, h * 0.24, w * 0.52);
    glow1.addColorStop(0, "rgba(56, 189, 248, 0.14)");
    glow1.addColorStop(0.45, "rgba(30, 58, 138, 0.08)");
    glow1.addColorStop(1, "rgba(0, 0, 0, 0)");
    ctx.fillStyle = glow1;
    ctx.fillRect(0, 0, w, h);

    const glow2 = ctx.createRadialGradient(w * 0.22, h * 0.78, 10, w * 0.22, h * 0.78, w * 0.48);
    glow2.addColorStop(0, "rgba(148, 163, 184, 0.09)");
    glow2.addColorStop(0.55, "rgba(15, 23, 42, 0.05)");
    glow2.addColorStop(1, "rgba(0, 0, 0, 0)");
    ctx.fillStyle = glow2;
    ctx.fillRect(0, 0, w, h);

    // Sweeping architectural silk-ridge ribbons (macOS Pro / hardware-inspired)
    const ribbons = [
      { y: 0.62, amp: 0.11, phase: 0.3, top: "rgba(30, 41, 59, 0.46)", bot: "rgba(7, 10, 16, 0.88)", rim: "rgba(148, 163, 184, 0.15)" },
      { y: 0.71, amp: 0.09, phase: 1.5, top: "rgba(21, 31, 48, 0.68)", bot: "rgba(6, 8, 13, 0.94)", rim: "rgba(56, 189, 248, 0.18)" },
      { y: 0.81, amp: 0.07, phase: 2.8, top: "rgba(15, 20, 30, 0.86)", bot: "rgba(5, 7, 11, 0.98)", rim: "rgba(226, 232, 240, 0.11)" },
    ];

    for (const r of ribbons) {
      ctx.beginPath();
      ctx.moveTo(0, h);
      const steps = 64;
      for (let i = 0; i <= steps; i++) {
        const t = i / steps;
        const x = t * w;
        const wave =
          Math.sin(t * Math.PI * 1.65 + r.phase) * h * r.amp +
          Math.cos(t * Math.PI * 3.1 - r.phase * 0.7) * h * (r.amp * 0.28);
        const y = h * r.y + wave;
        ctx.lineTo(x, y);
      }
      ctx.lineTo(w, h);
      ctx.closePath();

      const grad = ctx.createLinearGradient(0, h * (r.y - r.amp), 0, h);
      grad.addColorStop(0, r.top);
      grad.addColorStop(1, r.bot);
      ctx.fillStyle = grad;
      ctx.fill();

      // Crisp specular top hairline along each ridge
      ctx.beginPath();
      for (let i = 0; i <= steps; i++) {
        const t = i / steps;
        const x = t * w;
        const wave =
          Math.sin(t * Math.PI * 1.65 + r.phase) * h * r.amp +
          Math.cos(t * Math.PI * 3.1 - r.phase * 0.7) * h * (r.amp * 0.28);
        const y = h * r.y + wave;
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = r.rim;
      ctx.lineWidth = 1.25;
      ctx.stroke();
    }

    // Subtle geometric architectural arc in upper right (signature Mehta OS motif)
    ctx.save();
    ctx.strokeStyle = "rgba(226, 232, 240, 0.045)";
    ctx.lineWidth = 1;
    for (const radius of [220, 340, 480]) {
      ctx.beginPath();
      ctx.arc(w * 0.76, h * 0.18, radius, 0, Math.PI * 2);
      ctx.stroke();
    }
    ctx.restore();

    // Subtle procedural micro-grain tile to eliminate dark-gradient banding
    const tile = document.createElement("canvas");
    tile.width = 96;
    tile.height = 96;
    const tctx = tile.getContext("2d");
    if (tctx) {
      const img = tctx.createImageData(96, 96);
      const d = img.data;
      let seed = 1337;
      for (let i = 0; i < d.length; i += 4) {
        seed = (seed * 16807) % 2147483647;
        const v = (seed & 255);
        d[i] = v; d[i + 1] = v; d[i + 2] = v; d[i + 3] = 8;
      }
      tctx.putImageData(img, 0, 0);
      const pat = ctx.createPattern(tile, "repeat");
      if (pat) {
        ctx.fillStyle = pat;
        ctx.fillRect(0, 0, w, h);
      }
    }
  }

  /* ── 2. Bespoke Cohesive Vector SVG Iconography ────────────────────── */
  const ICON_PATHS = {
    terminal: [
      ["polyline", { points: "4 17 10 11 4 5" }],
      ["line", { x1: "12", y1: "19", x2: "20", y2: "19" }],
    ],
    files: [
      ["path", { d: "M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2Z" }],
    ],
    monitor: [
      ["polyline", { points: "22 12 18 12 15 20 9 4 6 12 2 12" }],
    ],
    abi: [
      ["path", { d: "M8 4H6a2 2 0 0 0-2 2v4a2 2 0 0 1-2 2 2 2 0 0 1 2 2v4a2 2 0 0 0 2 2h2" }],
      ["path", { d: "M16 4h2a2 2 0 0 1 2 2v4a2 2 0 0 0 2 2 2 2 0 0 0-2 2v4a2 2 0 0 1-2 2h-2" }],
    ],
    editor: [
      ["path", { d: "M14 3H6a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V9Z" }],
      ["polyline", { points: "14 3 14 9 20 9" }],
      ["line", { x1: "8", y1: "13", x2: "16", y2: "13" }],
      ["line", { x1: "8", y1: "17", x2: "13", y2: "17" }],
    ],
    procman: [
      ["rect", { x: "5", y: "5", width: "14", height: "14", rx: "2" }],
      ["rect", { x: "9", y: "9", width: "6", height: "6", rx: "1" }],
      ["line", { x1: "9", y1: "2", x2: "9", y2: "5" }],
      ["line", { x1: "15", y1: "2", x2: "15", y2: "5" }],
      ["line", { x1: "9", y1: "19", x2: "9", y2: "22" }],
      ["line", { x1: "15", y1: "19", x2: "15", y2: "22" }],
      ["line", { x1: "2", y1: "9", x2: "5", y2: "9" }],
      ["line", { x1: "2", y1: "15", x2: "5", y2: "15" }],
      ["line", { x1: "19", y1: "9", x2: "22", y2: "9" }],
      ["line", { x1: "19", y1: "15", x2: "22", y2: "15" }],
    ],
    settings: [
      ["line", { x1: "4", y1: "6", x2: "20", y2: "6" }],
      ["circle", { cx: "9", cy: "6", r: "2" }],
      ["line", { x1: "4", y1: "12", x2: "20", y2: "12" }],
      ["circle", { cx: "15", cy: "12", r: "2" }],
      ["line", { x1: "4", y1: "18", x2: "20", y2: "18" }],
      ["circle", { cx: "11", cy: "18", r: "2" }],
    ],
    notes: [
      ["path", { d: "M12 20h9" }],
      ["path", { d: "M16.5 3.5a2.1 2.1 0 0 1 3 3L7 19l-4 1 1-4Z" }],
    ],
    calc: [
      ["rect", { x: "4", y: "2", width: "16", height: "20", rx: "2" }],
      ["line", { x1: "8", y1: "6", x2: "16", y2: "6" }],
      ["line", { x1: "8", y1: "12", x2: "10", y2: "12" }],
      ["line", { x1: "14", y1: "12", x2: "16", y2: "12" }],
      ["line", { x1: "8", y1: "16", x2: "10", y2: "16" }],
      ["line", { x1: "14", y1: "16", x2: "16", y2: "16" }],
    ],
    tile: [
      ["rect", { x: "3", y: "3", width: "7", height: "7", rx: "1.5" }],
      ["rect", { x: "14", y: "3", width: "7", height: "7", rx: "1.5" }],
      ["rect", { x: "3", y: "14", width: "7", height: "7", rx: "1.5" }],
      ["rect", { x: "14", y: "14", width: "7", height: "7", rx: "1.5" }],
    ],
  };

  function makeSvg(iconKey) {
    const shapes = ICON_PATHS[iconKey];
    if (!shapes) return null;
    const svg = document.createElementNS(SVG_NS, "svg");
    svg.setAttribute("viewBox", "0 0 24 24");
    svg.setAttribute("stroke", "currentColor");
    svg.setAttribute("aria-hidden", "true");
    for (const [tag, attrs] of shapes) {
      const el = document.createElementNS(SVG_NS, tag);
      for (const [k, v] of Object.entries(attrs)) el.setAttribute(k, v);
      svg.appendChild(el);
    }
    return svg;
  }

  function upgradeIcons(root) {
    (root || document).querySelectorAll("[data-open] .di-glyph, #m2-dock-tile .di-glyph").forEach((glyph) => {
      const parent = glyph.closest("[data-open], #m2-dock-tile");
      const key = parent && parent.id === "m2-dock-tile" ? "tile" : (parent && parent.dataset.open);
      if (!key || !ICON_PATHS[key] || glyph.dataset.icon === key) return;
      const svg = makeSvg(key);
      if (!svg) return;
      glyph.dataset.icon = key;
      glyph.textContent = "";
      glyph.appendChild(svg);
    });
  }

  /* ── 3. Window Open/Restore Motion ─────────────────────────────────── */
  function attachWindowMotion() {
    document.querySelectorAll(".window").forEach((win) => {
      let wasHidden = win.classList.contains("closed") || win.classList.contains("minimized");
      const obs = new MutationObserver(() => {
        const isHidden = win.classList.contains("closed") || win.classList.contains("minimized");
        if (wasHidden && !isHidden) {
          win.classList.remove("m2-opening");
          void win.offsetWidth;
          win.classList.add("m2-opening");
          setTimeout(() => win.classList.remove("m2-opening"), 180);
        }
        wasHidden = isHidden;
      });
      obs.observe(win, { attributes: true, attributeFilter: ["class"] });
    });
  }

  /* ── 4. Frosted Dock Tooltips + 1-Click Tile Button ────────────────── */
  function upgradeDockTooltips(root) {
    (root || document).querySelectorAll(".dock-item").forEach((btn) => {
      const tip = btn.getAttribute("data-tooltip") || btn.getAttribute("title");
      if (tip) {
        btn.setAttribute("data-tooltip", tip);
        if (!btn.getAttribute("aria-label")) btn.setAttribute("aria-label", tip);
        btn.removeAttribute("title");
      }
    });
  }

  function tileOpenWindows() {
    const wins = Array.from(document.querySelectorAll(".window")).filter(
      (w) => !w.classList.contains("closed") && !w.classList.contains("minimized")
    );
    if (!wins.length) return;

    const desktop = document.getElementById("desktop");
    const fullW = desktop ? desktop.clientWidth : window.innerWidth;
    const iconRail = fullW >= 1024 ? 116 : GAP;
    const areaW = fullW - GAP - iconRail;
    const areaH = (desktop ? desktop.clientHeight : window.innerHeight - TOPBAR_H) - DOCK_H - GAP;

    const cols = wins.length === 1 ? 1 : 2;
    const rows = Math.ceil(wins.length / cols);
    const cellW = Math.floor((areaW - GAP * (cols - 1)) / cols);
    const cellH = Math.floor((areaH - GAP * (rows - 1)) / rows);

    wins.forEach((w, i) => {
      const col = i % cols;
      const row = Math.floor(i / cols);
      const isLastSingle = i === wins.length - 1 && wins.length % cols === 1 && cols > 1;
      const width = isLastSingle ? areaW : cellW;

      w.classList.remove("maximized", "snap-left", "snap-right");
      w.style.left = GAP + col * (cellW + GAP) + "px";
      w.style.top = GAP + row * (cellH + GAP) + "px";
      w.style.width = Math.max(300, width) + "px";
      w.style.height = Math.max(200, cellH) + "px";
    });
  }

  function injectTileButton() {
    const dock = document.getElementById("dock");
    if (!dock || document.getElementById("m2-dock-tile")) return;

    const sep = document.createElement("span");
    sep.className = "dock-sep";
    sep.setAttribute("aria-hidden", "true");

    const btn = document.createElement("button");
    btn.id = "m2-dock-tile";
    btn.type = "button";
    btn.className = "dock-item dock-action";
    btn.setAttribute("data-tooltip", "Tile open windows");
    btn.setAttribute("aria-label", "Tile open windows");
    const glyph = document.createElement("span");
    glyph.className = "di-glyph";
    btn.appendChild(glyph);
    btn.addEventListener("click", tileOpenWindows);

    dock.appendChild(sep);
    dock.appendChild(btn);

    const dockObs = new MutationObserver(() => {
      upgradeDockTooltips(dock);
      upgradeIcons(dock);
    });
    dockObs.observe(dock, { childList: true });

    const desktopIcons = document.querySelector(".desktop-icons");
    if (desktopIcons) {
      const iconObs = new MutationObserver(() => upgradeIcons(desktopIcons));
      iconObs.observe(desktopIcons, { childList: true });
    }

    upgradeDockTooltips(dock);
    upgradeIcons(document);
  }

  /* ── 5. ABI Inspector NDJSON Syntax Highlighting (XSS-safe) ────────── */
  const JSON_TOKEN_RE = /("(?:\\u[a-fA-F0-9]{4}|\\[^u]|[^\\"])*"(\s*:)?|\b(?:true|false|null)\b|-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)/g;

  function highlightJsonInto(container, rawText) {
    const frag = document.createDocumentFragment();
    let last = 0;
    let m;
    JSON_TOKEN_RE.lastIndex = 0;
    while ((m = JSON_TOKEN_RE.exec(rawText)) !== null) {
      if (m.index > last) frag.appendChild(document.createTextNode(rawText.slice(last, m.index)));
      const tok = m[0];
      const span = document.createElement("span");
      if (tok[0] === '"') span.className = m[2] ? "j-key" : "j-str";
      else if (tok === "true") span.className = "j-true";
      else if (tok === "false") span.className = "j-false";
      else if (tok === "null") span.className = "j-null";
      else span.className = "j-num";
      span.textContent = tok;
      frag.appendChild(span);
      last = m.index + tok.length;
    }
    if (last < rawText.length) frag.appendChild(document.createTextNode(rawText.slice(last)));
    container.textContent = "";
    container.appendChild(frag);
  }

  function highlightAbiRow(row) {
    if (!row || row.dataset.m2Hl === "1") return;
    const payload = row.querySelector(".abi-text, code, .msg") || row.lastElementChild;
    if (!payload) return;
    const text = payload.textContent || "";
    const trimmed = text.trim();
    if (!(trimmed.startsWith("{") || trimmed.startsWith("["))) return;
    row.dataset.m2Hl = "1";
    highlightJsonInto(payload, text);
  }

  function attachAbiHighlighter() {
    const log = document.getElementById("abi-log");
    if (!log) return;
    log.querySelectorAll(".abi-row").forEach(highlightAbiRow);
    const obs = new MutationObserver((muts) => {
      for (const mut of muts) {
        mut.addedNodes.forEach((n) => {
          if (n.nodeType === 1 && n.classList.contains("abi-row")) highlightAbiRow(n);
        });
      }
    });
    obs.observe(log, { childList: true });
  }

  /* ── 6. Monitor #heap-bar Threshold Colors & New-Event Flash ───────── */
  function syncHeapBarClass(bar) {
    const pct = parseFloat(bar.style.width) || 0;
    bar.classList.remove("heap-ok", "heap-warn", "heap-crit");
    if (pct >= 85) bar.classList.add("heap-crit");
    else if (pct >= 65) bar.classList.add("heap-warn");
    else bar.classList.add("heap-ok");
  }

  function attachMonitorPolish() {
    const bar = document.getElementById("heap-bar");
    if (bar) {
      syncHeapBarClass(bar);
      const barObs = new MutationObserver(() => syncHeapBarClass(bar));
      barObs.observe(bar, { attributes: true, attributeFilter: ["style"] });
    }

    const evBox = document.getElementById("mon-events");
    if (evBox) {
      const seen = new Set(Array.from(evBox.children).map((el) => el.textContent));
      const evObs = new MutationObserver(() => {
        Array.from(evBox.children).forEach((el) => {
          const key = el.textContent;
          if (!seen.has(key)) {
            seen.add(key);
            el.classList.add("ev-new");
          }
        });
      });
      evObs.observe(evBox, { childList: true });
    }
  }


  /* ── 7. Real OS Topbar Menus (Window, View, Spotlight ⌘K) ──────────── */
  function buildOsTopbarMenus() {
    const nav = document.querySelector("#topbar .tb-menu");
    if (!nav || nav.dataset.osMenus === "1") return;
    nav.dataset.osMenus = "1";

    // Hide duplicate standalone ⌘K button if m2-apps injected one; we render a crisp Spotlight pill
    Array.from(nav.querySelectorAll("button")).forEach((b) => {
      if (!b.dataset.open && b.textContent && b.textContent.includes("K")) {
        b.style.display = "none";
      }
    });

    const closeAll = () => {
      nav.querySelectorAll(".os-menu-wrap.open").forEach((el) => el.classList.remove("open"));
    };

    function makeMenu(label, items) {
      const wrap = document.createElement("div");
      wrap.className = "os-menu-wrap";
      const trigger = document.createElement("button");
      trigger.type = "button";
      trigger.className = "os-menu-btn";
      trigger.textContent = label;
      const drop = document.createElement("div");
      drop.className = "os-dropdown";

      for (const item of items) {
        if (item.sep) {
          const sep = document.createElement("div");
          sep.className = "os-sep";
          drop.appendChild(sep);
          continue;
        }
        const b = document.createElement("button");
        b.type = "button";
        const spanL = document.createElement("span");
        spanL.textContent = item.label;
        b.appendChild(spanL);
        if (item.kbd) {
          const spanK = document.createElement("span");
          spanK.className = "os-kbd";
          spanK.textContent = item.kbd;
          b.appendChild(spanK);
        }
        b.addEventListener("click", (e) => {
          e.stopPropagation();
          closeAll();
          item.action();
        });
        drop.appendChild(b);
      }

      trigger.addEventListener("click", (e) => {
        e.stopPropagation();
        const wasOpen = wrap.classList.contains("open");
        closeAll();
        if (!wasOpen) wrap.classList.add("open");
      });

      wrap.appendChild(trigger);
      wrap.appendChild(drop);
      return wrap;
    }

    const windowMenu = makeMenu("Window", [
      { label: "Tile Open Windows", kbd: "⊞", action: tileOpenWindows },
      {
        label: "Reset Default Layout",
        action: () => {
          if (window.MehtaWM && typeof window.MehtaWM.resetLayout === "function") {
            window.MehtaWM.resetLayout();
          }
        },
      },
      { sep: true },
      {
        label: "Minimize All",
        action: () => {
          document.querySelectorAll(".window:not(.closed)").forEach((w) => w.classList.add("minimized"));
          if (window.MehtaWM && typeof window.MehtaWM.syncChrome === "function") window.MehtaWM.syncChrome();
        },
      },
      {
        label: "Restore All",
        action: () => {
          document.querySelectorAll(".window.minimized").forEach((w) => w.classList.remove("minimized"));
          if (window.MehtaWM && typeof window.MehtaWM.syncChrome === "function") window.MehtaWM.syncChrome();
        },
      },
    ]);

    const viewMenu = makeMenu("View", [
      {
        label: "Toggle Desktop Icons",
        action: () => document.body.classList.toggle("hide-desktop-icons"),
      },
      {
        label: "Toggle Reduced Motion",
        action: () => document.body.classList.toggle("reduced-motion"),
      },
      { sep: true },
      {
        label: "Refresh System Monitor",
        action: () => {
          const btn = document.getElementById("mon-refresh");
          if (btn) btn.click();
        },
      },
    ]);

    const spotBtn = document.createElement("button");
    spotBtn.type = "button";
    spotBtn.className = "os-menu-btn spotlight-pill";
    spotBtn.textContent = "Search  ⌘K";
    spotBtn.addEventListener("click", () => {
      closeAll();
      document.dispatchEvent(new KeyboardEvent("keydown", { key: "k", metaKey: true, ctrlKey: true, bubbles: true }));
    });

    nav.appendChild(windowMenu);
    nav.appendChild(viewMenu);
    nav.appendChild(spotBtn);

    document.addEventListener("click", closeAll);
    document.addEventListener("keydown", (e) => {
      if (e.key === "Escape") closeAll();
    });
  }

  function init() {
    renderWallpaper();
    window.addEventListener("resize", renderWallpaper);
    attachWindowMotion();
    injectTileButton();
    attachAbiHighlighter();
    attachMonitorPolish();
    buildOsTopbarMenus();
    window.MehtaM2Polish = { tileOpenWindows, upgradeDockTooltips, upgradeIcons, renderWallpaper };
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", init);
  } else {
    init();
  }
})();
