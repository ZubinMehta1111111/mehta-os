/* Mehta OS — macOS Sequoia/Sonoma AI-Native Shell & Flagship AI Studio (ABI v1.3)
 * 100% pure DOM / textContent (zero innerHTML with kernel strings), 100% CSP-safe.
 */
(() => {
  "use strict";

  const SVG_NS = "http://www.w3.org/2000/svg";

  /* ── 1. macOS Sequoia/Sonoma-Inspired Layered Silk Wallpaper ───────── */
  function renderMacosWallpaper() {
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
    const h = desk.clientHeight || window.innerHeight - 28;
    canvas.width = Math.max(1, Math.floor(w * dpr));
    canvas.height = Math.max(1, Math.floor(h * dpr));
    const ctx = canvas.getContext("2d");
    if (!ctx) return;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);

    // Rich deep midnight-blue to dusk-indigo base sky
    const base = ctx.createLinearGradient(0, 0, w, h);
    base.addColorStop(0.0, "#0b1228");
    base.addColorStop(0.45, "#151f42");
    base.addColorStop(0.82, "#1c1d3e");
    base.addColorStop(1.0, "#0e152c");
    ctx.fillStyle = base;
    ctx.fillRect(0, 0, w, h);

    // Soft atmospheric dusk & sapphire-teal luminous washes (smooth silk, zero hard edges)
    const washes = [
      { x: 0.18, y: 0.16, r: 0.65, c0: "rgba(56, 189, 248, 0.34)", c1: "rgba(37, 99, 235, 0.10)" },
      { x: 0.84, y: 0.22, r: 0.62, c0: "rgba(129, 140, 248, 0.36)", c1: "rgba(99, 102, 241, 0.10)" },
      { x: 0.56, y: 0.82, r: 0.70, c0: "rgba(244, 114, 182, 0.22)", c1: "rgba(139, 92, 246, 0.08)" },
      { x: 0.88, y: 0.86, r: 0.55, c0: "rgba(45, 212, 191, 0.22)", c1: "rgba(14, 116, 144, 0.06)" },
    ];
    for (const b of washes) {
      const g = ctx.createRadialGradient(w * b.x, h * b.y, 10, w * b.x, h * b.y, w * b.r);
      g.addColorStop(0, b.c0);
      g.addColorStop(0.55, b.c1);
      g.addColorStop(1, "rgba(0, 0, 0, 0)");
      ctx.fillStyle = g;
      ctx.fillRect(0, 0, w, h);
    }

    // Layered luminous macOS silk folds (smooth filled gradient curves, no wireframe strokes)
    const folds = [
      { y0: 0.58, c1y: 0.28, c2y: 0.74, y1: 0.42, top: "rgba(99, 102, 241, 0.26)", bot: "rgba(15, 23, 42, 0.0)" },
      { y0: 0.72, c1y: 0.44, c2y: 0.84, y1: 0.56, top: "rgba(56, 189, 248, 0.24)", bot: "rgba(17, 24, 39, 0.0)" },
      { y0: 0.86, c1y: 0.62, c2y: 0.96, y1: 0.70, top: "rgba(192, 132, 252, 0.20)", bot: "rgba(11, 15, 30, 0.45)" },
    ];
    for (const f of folds) {
      ctx.beginPath();
      ctx.moveTo(0, h * f.y0);
      ctx.bezierCurveTo(w * 0.34, h * f.c1y, w * 0.66, h * f.c2y, w, h * f.y1);
      ctx.lineTo(w, h);
      ctx.lineTo(0, h);
      ctx.closePath();
      const fg = ctx.createLinearGradient(0, h * Math.min(f.c1y, f.y0), 0, h);
      fg.addColorStop(0, f.top);
      fg.addColorStop(1, f.bot);
      ctx.fillStyle = fg;
      ctx.fill();
    }

    // Subtle film-grain anti-banding pass
    const tile = document.createElement("canvas");
    tile.width = 96;
    tile.height = 96;
    const tctx = tile.getContext("2d");
    if (tctx) {
      const img = tctx.createImageData(96, 96);
      const d = img.data;
      let s = 4242;
      for (let i = 0; i < d.length; i += 4) {
        s = (s * 16807) % 2147483647;
        const v = s & 255;
        d[i] = v; d[i + 1] = v; d[i + 2] = v; d[i + 3] = 5;
      }
      tctx.putImageData(img, 0, 0);
      const pat = ctx.createPattern(tile, "repeat");
      if (pat) {
        ctx.fillStyle = pat;
        ctx.fillRect(0, 0, w, h);
      }
    }
  }

  /* ── 2. Authentic macOS Menu Bar Layout & AI Menu ──────────────────── */
  function makeSvgIcon(paths) {
    const svg = document.createElementNS(SVG_NS, "svg");
    svg.setAttribute("viewBox", "0 0 24 24");
    svg.setAttribute("aria-hidden", "true");
    for (const [tag, attrs] of paths) {
      const el = document.createElementNS(SVG_NS, tag);
      for (const [k, v] of Object.entries(attrs)) el.setAttribute(k, v);
      svg.appendChild(el);
    }
    return svg;
  }

  function arrangeMacosMenuBar() {
    const right = document.querySelector("#topbar .tb-right");
    const clock = document.getElementById("clock");
    if (right && clock && clock.parentElement !== right) {
      // Inject Spotlight magnifying glass icon right before clock
      if (!document.getElementById("macos-spotlight-btn")) {
        const spot = document.createElement("button");
        spot.type = "button";
        spot.id = "macos-spotlight-btn";
        spot.className = "macos-tray-btn";
        spot.title = "Spotlight Search (⌘K)";
        spot.setAttribute("aria-label", "Spotlight Search");
        spot.appendChild(makeSvgIcon([
          ["circle", { cx: "11", cy: "11", r: "6.5" }],
          ["line", { x1: "16.2", y1: "16.2", x2: "20.5", y2: "20.5" }],
        ]));
        spot.addEventListener("click", () => {
          document.dispatchEvent(new KeyboardEvent("keydown", { key: "k", metaKey: true, ctrlKey: true, bubbles: true }));
        });
        right.appendChild(spot);
      }
      right.appendChild(clock);
    }

    // Add "AI" topbar menu beside Window & View
    const nav = document.querySelector("#topbar .tb-menu");
    if (nav && !document.getElementById("macos-ai-menu")) {
      const wrap = document.createElement("div");
      wrap.id = "macos-ai-menu";
      wrap.className = "os-menu-wrap";

      const trigger = document.createElement("button");
      trigger.type = "button";
      trigger.className = "os-menu-btn";
      trigger.textContent = "AI";

      const drop = document.createElement("div");
      drop.className = "os-dropdown";

      const addItem = (label, kbd, fn) => {
        const b = document.createElement("button");
        b.type = "button";
        const l = document.createElement("span");
        l.textContent = label;
        b.appendChild(l);
        if (kbd) {
          const k = document.createElement("span");
          k.className = "os-kbd";
          k.textContent = kbd;
          b.appendChild(k);
        }
        b.addEventListener("click", (e) => {
          e.stopPropagation();
          wrap.classList.remove("open");
          fn();
        });
        drop.appendChild(b);
      };

      addItem("Open AI Studio", "⌘I", () => openAiStudio());
      addItem("Run MatMul Benchmark", "", () => { openAiStudio(); AiStudio.runBenchmark(); });
      addItem("Refresh Kernel AI Status", "", () => AiStudio.refreshAll());

      trigger.addEventListener("click", (e) => {
        e.stopPropagation();
        const wasOpen = wrap.classList.contains("open");
        nav.querySelectorAll(".os-menu-wrap.open").forEach((el) => el.classList.remove("open"));
        if (!wasOpen) wrap.classList.add("open");
      });

      wrap.appendChild(trigger);
      wrap.appendChild(drop);
      nav.insertBefore(wrap, nav.firstChild);
    }

    // Wire View -> Toggle Desktop Icons to toggle body.show-desktop-icons cleanly
    document.querySelectorAll(".os-dropdown button").forEach((btn) => {
      if (btn.textContent && btn.textContent.includes("Toggle Desktop Icons") && !btn.dataset.macosHooked) {
        btn.dataset.macosHooked = "1";
        btn.addEventListener("click", () => {
          document.body.classList.toggle("show-desktop-icons");
        });
      }
    });
  }

  /* ── 3. Flagship Two-Pane AI Studio App (#win-ai) ──────────────────── */
  const MODEL_PRESETS = {
    "tiny-mlp-xor": ["0,1", "1,0", "1,1", "0,0"],
    "tiny-linear-classifier": ["10,25,-5,40", "-20,15,5,-10", "30,-10,20,5"],
    "tiny-bigram-lm": ["mehta os", "kernel ai", "hello"],
  };

  function el(tag, cls, text) {
    const node = document.createElement(tag);
    if (cls) node.className = cls;
    if (text !== undefined) node.textContent = text;
    return node;
  }

  const AiStudio = {
    models: [],
    selected: null,
    status: null,

    mount() {
      const desk = document.getElementById("desktop");
      if (!desk || document.getElementById("win-ai")) return;

      const win = el("section", "window");
      win.id = "win-ai";
      win.dataset.app = "ai";
      win.style.left = "24px";
      win.style.top = "22px";
      win.style.width = "690px";
      win.style.height = "624px";

      // Titlebar
      const tb = el("div", "titlebar");
      const traffic = el("div", "traffic");
      for (const [cls, act, title] of [["close", "close", "Close"], ["min", "min", "Minimize"], ["max", "max", "Maximize"]]) {
        const b = el("button", "tl " + cls);
        b.dataset.act = act;
        b.title = title;
        b.addEventListener("click", (e) => {
          e.stopPropagation();
          if (act === "close") { win.classList.add("closed"); win.classList.remove("minimized"); }
          else if (act === "min") { win.classList.add("minimized"); }
          else if (act === "max") { win.classList.toggle("maximized"); }
          if (window.MehtaWM && window.MehtaWM.syncChrome) window.MehtaWM.syncChrome();
        });
        traffic.appendChild(b);
      }
      const wtitle = el("div", "wtitle", "AI Studio — Kernel Neural Engine");
      tb.append(traffic, wtitle);

      // Two-pane shell
      const shell = el("div", "ai-shell");

      // Left sidebar
      const side = el("aside", "ai-sidebar");
      side.appendChild(el("div", "ai-sec-label", "Kernel Models"));
      const list = el("div", "ai-model-list");
      list.id = "ai-model-list";
      side.appendChild(list);

      const arena = el("div", "ai-arena-box");
      const rowA = el("div", "ai-arena-row");
      rowA.append(el("span", "", "Tensor Arena"), el("strong", "", "—"));
      rowA.lastChild.id = "ai-arena-val";
      const bar = el("div", "ai-bar");
      const fill = el("div", "ai-bar-fill");
      fill.id = "ai-arena-fill";
      bar.appendChild(fill);
      const rowM = el("div", "ai-arena-row");
      rowM.append(el("span", "", "Total MACs"), el("strong", "", "0"));
      rowM.lastChild.id = "ai-macs-val";
      const rowJ = el("div", "ai-arena-row");
      rowJ.append(el("span", "", "Jobs Completed"), el("strong", "", "0"));
      rowJ.lastChild.id = "ai-jobs-val";
      arena.append(rowA, bar, rowM, rowJ);
      side.appendChild(arena);

      // Right main pane
      const main = el("div", "ai-main");

      const head = el("div", "ai-head");
      const headLeft = el("div");
      const hTitle = el("h2", "ai-title", "Kernel AI Engine");
      hTitle.id = "ai-sel-name";
      const hSub = el("div", "ai-sub", "Select a resident model from /models/");
      hSub.id = "ai-sel-sub";
      headLeft.append(hTitle, hSub);
      const engPill = el("span", "ai-engine-pill", "ABI v1.3 · Q8/int32");
      engPill.id = "ai-engine-pill";
      head.append(headLeft, engPill);

      // Input form
      const inpGroup = el("form", "ai-input-group");
      inpGroup.id = "ai-run-form";
      inpGroup.autocomplete = "off";
      const inpRow = el("div", "ai-input-row");
      const inp = el("input", "ai-input");
      inp.id = "ai-input";
      inp.spellcheck = false;
      inp.placeholder = "Enter model input (e.g. 10,25,-5,40)…";
      const runBtn = el("button", "btn primary ai-run-btn", "Run Inference");
      runBtn.type = "submit";
      runBtn.id = "ai-run-btn";
      inpRow.append(inp, runBtn);
      const presets = el("div", "ai-presets");
      presets.id = "ai-presets";
      inpGroup.append(inpRow, presets);
      inpGroup.addEventListener("submit", (e) => {
        e.preventDefault();
        this.runInference();
      });

      // Output panel
      const outWrap = el("div", "ai-output-wrap");
      const outHead = el("div", "ai-out-head");
      outHead.append(el("span", "", "INFERENCE OUTPUT"), el("span", "", "Ready"));
      outHead.lastChild.id = "ai-out-meta";
      const outBody = el("div", "ai-out-body");
      outBody.id = "ai-out-body";
      outBody.appendChild(el("div", "ai-out-mono", "Run a model to see live int32/Q8 kernel output."));
      outWrap.append(outHead, outBody);

      // Benchmark footer
      const benchWrap = el("div", "ai-bench-wrap");
      const benchInfo = el("div", "ai-bench-info");
      benchInfo.append(el("div", "ai-bench-title", "Kernel MatMul Benchmark"));
      const benchSub = el("div", "ai-bench-sub", "512× 16×16 int32 GEMM (2,097,152 MACs) inside the x86 kernel");
      benchSub.id = "ai-bench-sub";
      benchInfo.appendChild(benchSub);
      const benchBtn = el("button", "ai-bench-btn", "Run Benchmark");
      benchBtn.type = "button";
      benchBtn.id = "ai-bench-btn";
      benchBtn.addEventListener("click", () => this.runBenchmark());
      benchWrap.append(benchInfo, benchBtn);

      main.append(head, inpGroup, outWrap, benchWrap);
      shell.append(side, main);
      win.append(tb, shell, el("div", "resize"));
      desk.appendChild(win);

      // Add AI Studio as the FIRST icon in the Dock
      const dock = document.getElementById("dock");
      if (dock && !dock.querySelector('.dock-item[data-open="ai"]')) {
        const dbtn = el("button", "dock-item");
        dbtn.type = "button";
        dbtn.dataset.open = "ai";
        dbtn.setAttribute("data-tooltip", "AI Studio");
        dbtn.setAttribute("aria-label", "AI Studio");
        const glyph = el("span", "di-glyph");
        glyph.dataset.icon = "ai";
        glyph.appendChild(makeSvgIcon([
          ["path", { d: "M12 3l1.9 5.1L19 10l-5.1 1.9L12 17l-1.9-5.1L5 10l5.1-1.9Z" }],
          ["path", { d: "M19 3v3" }],
          ["path", { d: "M17.5 4.5h3" }],
          ["path", { d: "M5 17v3" }],
          ["path", { d: "M3.5 18.5h3" }],
        ]));
        const dot = el("i", "dot");
        dbtn.append(glyph, dot);
        dbtn.addEventListener("click", () => openAiStudio());
        dock.insertBefore(dbtn, dock.firstChild);
      }

      if (window.MehtaWM && typeof window.MehtaWM.enhanceWindow === "function") {
        window.MehtaWM.enhanceWindow(win);
      }
      if (window.MehtaWM && typeof window.MehtaWM.focus === "function") {
        window.MehtaWM.focus(win);
      }
    },

    renderModels() {
      const list = document.getElementById("ai-model-list");
      if (!list) return;
      list.textContent = "";
      for (const m of this.models) {
        const btn = el("button", "ai-model-item" + (this.selected && this.selected.name === m.name ? " selected" : ""));
        btn.type = "button";
        const top = el("div", "ai-m-top");
        top.append(el("span", "ai-m-name", m.name), el("span", "ai-m-kind", m.kind || "model"));
        const meta = el("div", "ai-m-meta", `${m.params} params · ${m.input_dim}→${m.output_dim}`);
        btn.append(top, meta);
        btn.addEventListener("click", () => this.selectModel(m));
        list.appendChild(btn);
      }
    },

    selectModel(m) {
      this.selected = m;
      this.renderModels();
      const title = document.getElementById("ai-sel-name");
      const sub = document.getElementById("ai-sel-sub");
      const inp = document.getElementById("ai-input");
      const presetsBox = document.getElementById("ai-presets");

      if (title) title.textContent = m.name;
      if (sub) sub.textContent = `${m.path} · ${m.kind} · ${m.params} params (${m.input_dim} → ${m.output_dim})`;

      const presets = MODEL_PRESETS[m.name] || [];
      if (inp && presets.length) inp.value = presets[0];

      if (presetsBox) {
        presetsBox.textContent = "";
        if (presets.length) {
          presetsBox.appendChild(el("span", "ai-preset-label", "Try:"));
          for (const ex of presets) {
            const pb = el("button", "ai-preset-btn", ex);
            pb.type = "button";
            pb.addEventListener("click", () => {
              if (inp) inp.value = ex;
              this.runInference();
            });
            presetsBox.appendChild(pb);
          }
        }
      }
    },

    renderStatus(st) {
      this.status = st;
      const arenaVal = document.getElementById("ai-arena-val");
      const arenaFill = document.getElementById("ai-arena-fill");
      const macsVal = document.getElementById("ai-macs-val");
      const jobsVal = document.getElementById("ai-jobs-val");
      const pill = document.getElementById("ai-engine-pill");

      const used = st.arena_used || 0;
      const total = st.arena_total || 65536;
      const pct = Math.min(100, Math.max(2, Math.round((used / total) * 100)));
      if (arenaVal) arenaVal.textContent = `${used.toLocaleString()} B / ${(total / 1024).toFixed(0)} KiB`;
      if (arenaFill) arenaFill.style.width = pct + "%";
      if (macsVal) macsVal.textContent = Number(st.total_macs || 0).toLocaleString();
      if (jobsVal) jobsVal.textContent = String(st.jobs_completed || 0);
      if (pill) pill.textContent = st.ready ? "ABI v1.3 · Engine Ready" : "Engine Offline";
    },

    renderOutput(data) {
      const meta = document.getElementById("ai-out-meta");
      const body = document.getElementById("ai-out-body");
      if (!body) return;
      body.textContent = "";

      const lat = data.latency_ms === 0 ? "<1 ms" : `${data.latency_ms} ms`;
      if (meta) meta.textContent = `Job #${data.job_id} · ${Number(data.macs || 0).toLocaleString()} MACs · ${lat}`;

      const out = data.output;
      if (out && typeof out === "object" && Array.isArray(out.scores)) {
        body.appendChild(el("div", "ai-out-primary", `Predicted: ${String(out.label)} (class ${out.index})`));
        const scoresWrap = el("div", "ai-scores");
        const maxAbs = Math.max(1, ...out.scores.map((s) => Math.abs(Number(s) || 0)));
        out.scores.forEach((sc, idx) => {
          const row = el("div", "ai-score-row");
          const track = el("div", "ai-score-track");
          const fill = el("div", "ai-score-fill");
          const norm = Math.max(8, Math.round(((Number(sc) + maxAbs) / (2 * maxAbs)) * 100));
          fill.style.width = norm + "%";
          track.appendChild(fill);
          row.append(el("span", "", `Class ${idx}`), track, el("span", "", String(sc)));
          scoresWrap.appendChild(row);
        });
        body.appendChild(scoresWrap);
      } else if (typeof out === "number") {
        body.appendChild(el("div", "ai-out-primary", `Output: ${out}`));
      } else {
        body.appendChild(el("div", "ai-out-primary", String(out)));
      }
    },

    async refreshStatus() {
      try {
        const r = await fetch("/api/ai/status", { cache: "no-store" });
        const j = await r.json();
        if (j && j.ok && j.data) this.renderStatus(j.data);
      } catch { /* ignore */ }
    },

    async refreshAll(autoDemo) {
      try {
        const [stRes, modRes] = await Promise.all([
          fetch("/api/ai/status", { cache: "no-store" }).then((r) => r.json()),
          fetch("/api/ai/models", { cache: "no-store" }).then((r) => r.json()),
        ]);
        if (stRes && stRes.ok && stRes.data) this.renderStatus(stRes.data);
        if (modRes && modRes.ok && Array.isArray(modRes.data)) {
          this.models = modRes.data;
          if (!this.selected && this.models.length) {
            const preferred = this.models.find((m) => m.name === "tiny-linear-classifier") || this.models[0];
            this.selectModel(preferred);
            if (autoDemo) await this.runInference();
          } else {
            this.renderModels();
          }
        }
      } catch { /* ignore */ }
    },

    async runInference() {
      if (!this.selected) return;
      const inp = document.getElementById("ai-input");
      const meta = document.getElementById("ai-out-meta");
      const body = document.getElementById("ai-out-body");
      const raw = inp ? inp.value.trim() : "";
      if (meta) meta.textContent = "Running on x86 kernel…";

      try {
        const r = await fetch("/api/ai/run", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ model: this.selected.name, input: raw }),
        });
        const j = await r.json();
        if (j && j.ok && j.data) {
          this.renderOutput(j.data);
          await this.refreshStatus();
        } else {
          if (meta) meta.textContent = "Inference error";
          if (body) {
            body.textContent = "";
            body.appendChild(el("div", "ai-out-mono", (j && j.error && j.error.message) || "Failed to run model"));
          }
        }
      } catch (err) {
        if (meta) meta.textContent = "Bridge error";
        if (body) {
          body.textContent = "";
          body.appendChild(el("div", "ai-out-mono", String(err)));
        }
      }
    },

    async runBenchmark() {
      const sub = document.getElementById("ai-bench-sub");
      const btn = document.getElementById("ai-bench-btn");
      if (sub) sub.textContent = "Running 512× 16×16 int32 matmuls inside kernel…";
      if (btn) btn.disabled = true;
      try {
        const r = await fetch("/api/ai/bench", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: "{}",
        });
        const j = await r.json();
        if (j && j.ok && j.data) {
          const d = j.data;
          const lat = d.latency_ms === 0 ? "<1 ms" : `${d.latency_ms} ms`;
          if (sub) {
            sub.textContent = `${d.dim}×${d.dim} GEMM · ${Number(d.macs || 0).toLocaleString()} MACs · ${lat} · ${Number(d.kmacs_per_sec || 0).toLocaleString()} kMACs/s`;
          }
          await this.refreshStatus();
        } else if (sub) {
          sub.textContent = "Benchmark failed: " + ((j && j.error && j.error.message) || "error");
        }
      } catch (err) {
        if (sub) sub.textContent = "Benchmark error: " + String(err);
      } finally {
        if (btn) btn.disabled = false;
      }
    },
  };

  function openAiStudio() {
    const win = document.getElementById("win-ai");
    if (!win) return;
    win.classList.remove("closed", "minimized");
    if (window.MehtaWM && window.MehtaWM.focus) window.MehtaWM.focus(win);
    AiStudio.refreshStatus();
  }

  function init() {
    renderMacosWallpaper();
    window.addEventListener("resize", renderMacosWallpaper);
    // Keep our macOS silk wallpaper if m2-polish also triggers resize
    if (window.MehtaM2Polish) {
      window.MehtaM2Polish.renderWallpaper = renderMacosWallpaper;
    }

    arrangeMacosMenuBar();
    AiStudio.mount();

    // Clean macOS default boot: ONLY AI Studio (left) + Terminal (right), balanced margins, zero overlap
    const applyCleanBootPair = () => {
      const desk = document.getElementById("desktop");
      const dw = desk ? desk.clientWidth : window.innerWidth;
      const dh = Math.max(460, (desk ? desk.clientHeight : window.innerHeight - 28) - 82);
      const margin = 24;
      const gap = 18;
      const aiW = Math.min(650, Math.max(540, Math.floor((dw - margin * 2 - gap) * 0.525)));
      const termW = Math.max(420, dw - margin * 2 - gap - aiW);
      const winH = Math.min(628, dh - 24);

      document.querySelectorAll("#desktop > .window").forEach((w) => {
        if (w.id !== "win-ai" && w.id !== "win-terminal") {
          w.classList.add("closed");
          w.classList.remove("minimized", "focused");
        }
      });

      const aiWin = document.getElementById("win-ai");
      if (aiWin) {
        aiWin.style.left = margin + "px";
        aiWin.style.top = "20px";
        aiWin.style.width = aiW + "px";
        aiWin.style.height = winH + "px";
        aiWin.classList.remove("closed", "minimized");
      }

      const term = document.getElementById("win-terminal");
      if (term) {
        term.style.left = (margin + aiW + gap) + "px";
        term.style.top = "20px";
        term.style.width = termW + "px";
        term.style.height = winH + "px";
        term.classList.remove("closed", "minimized");
      }
      if (window.MehtaWM && window.MehtaWM.syncChrome) window.MehtaWM.syncChrome();
    };
    applyCleanBootPair();
    requestAnimationFrame(applyCleanBootPair);

    // Re-sync dock & topbar chrome + run initial AI Studio load with live demo inference
    if (window.MehtaWM && window.MehtaWM.syncChrome) window.MehtaWM.syncChrome();
    AiStudio.refreshAll(true);

    document.addEventListener("keydown", (e) => {
      if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === "i") {
        e.preventDefault();
        openAiStudio();
      }
    });

    window.MehtaAIStudio = AiStudio;
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", init);
  } else {
    init();
  }
})();
