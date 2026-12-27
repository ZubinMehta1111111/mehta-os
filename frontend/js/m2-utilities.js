/* Mehta OS — Interactive Desktop Utilities
 * Provides:
 *   1. Quick Notes (#win-notes) — persisted to kernel VFS /home/notes.txt with 1023 B UTF-8 guard
 *   2. Calculator (#win-calc) — safe recursive-descent expression parser (no eval / no Function)
 *   3. Notification Center (#m2-notif-drawer) — topbar bell + live toast history drawer
 * Strictly CSP-safe (default-src 'self') and XSS-safe (textContent / DOM nodes only).
 */
(() => {
  "use strict";

  const NOTES_PATH = "/home/notes.txt";
  const VFS_MAX_BYTES = 1023;
  const ESCAPED_MAX_BYTES = 1960;
  const SVG_NS = "http://www.w3.org/2000/svg";
  const encoder = new TextEncoder();

  function el(tag, attrs, text) {
    const node = document.createElement(tag);
    if (attrs) {
      for (const [k, v] of Object.entries(attrs)) {
        if (k === "className") node.className = v;
        else if (k === "dataset") {
          for (const [dk, dv] of Object.entries(v)) node.dataset[dk] = dv;
        } else if (v !== undefined && v !== null) {
          node.setAttribute(k, String(v));
        }
      }
    }
    if (text !== undefined && text !== null) node.textContent = String(text);
    return node;
  }

  function makeSvg(shapes) {
    const svg = document.createElementNS(SVG_NS, "svg");
    svg.setAttribute("viewBox", "0 0 24 24");
    svg.setAttribute("aria-hidden", "true");
    for (const [tag, attrs] of shapes) {
      const child = document.createElementNS(SVG_NS, tag);
      for (const [k, v] of Object.entries(attrs)) child.setAttribute(k, v);
      svg.appendChild(child);
    }
    return svg;
  }

  function utf8Len(str) {
    return encoder.encode(str || "").length;
  }

  function escapedUtf8Len(str) {
    const esc = String(str || "")
      .replace(/\\/g, "\\\\")
      .replace(/\n/g, "\\n")
      .replace(/\r/g, "\\r")
      .replace(/\t/g, "\\t")
      .replace(/"/g, '\\"');
    return utf8Len(esc);
  }

  function emitToast(msg, kind) {
    const host = document.getElementById("toasts");
    if (!host) return;
    const node = el("div", { className: "toast" + (kind ? " " + kind : "") }, msg);
    host.appendChild(node);
    setTimeout(() => node.remove(), 3200);
  }

  /* ── Shared Window Chrome & Opening Helpers ────────────────────────── */
  function focusWindow(win) {
    if (!win) return;
    if (window.MehtaWM && typeof window.MehtaWM.focus === "function") {
      window.MehtaWM.focus(win);
      return;
    }
    document.querySelectorAll(".window").forEach((w) => w.classList.remove("focused"));
    win.classList.add("focused");
    const maxZ = Array.from(document.querySelectorAll(".window"))
      .reduce((m, w) => Math.max(m, parseInt(w.style.zIndex || "10", 10) || 10), 20);
    win.style.zIndex = String(maxZ + 1);
  }

  function syncWM() {
    if (window.MehtaWM && typeof window.MehtaWM.syncChrome === "function") {
      window.MehtaWM.syncChrome();
    }
  }

  function openUtilityWindow(appId, onOpen) {
    const win = document.getElementById("win-" + appId);
    if (!win) return;
    const isOpen = !win.classList.contains("closed");
    const isMin = win.classList.contains("minimized");
    const isFocused = win.classList.contains("focused");

    if (isOpen && !isMin && isFocused) {
      win.classList.add("minimized");
      win.classList.remove("focused");
      syncWM();
      return;
    }
    win.classList.remove("closed", "minimized");
    if (window.MehtaWM && typeof window.MehtaWM.clampWindow === "function") {
      window.MehtaWM.clampWindow(win);
    }
    focusWindow(win);
    syncWM();
    if (typeof onOpen === "function") onOpen();
  }

  function bindUtilityChrome(win, minW, minH) {
    const tb = win.querySelector(".titlebar");
    win.addEventListener("mousedown", () => focusWindow(win));

    win.querySelectorAll(".tl").forEach((btn) => {
      btn.addEventListener("click", (e) => {
        e.stopPropagation();
        const act = btn.dataset.act;
        if (act === "close") {
          win.classList.add("closed");
          win.classList.remove("minimized", "focused");
        } else if (act === "min") {
          win.classList.add("minimized");
          win.classList.remove("focused");
        } else if (act === "max") {
          win.classList.remove("snap-left", "snap-right");
          win.classList.toggle("maximized");
        }
        syncWM();
      });
    });

    if (tb) {
      tb.addEventListener("dblclick", (e) => {
        if (!e.target.closest("button, input, label")) {
          win.classList.toggle("maximized");
          syncWM();
        }
      });
      tb.addEventListener("mousedown", (e) => {
        if (e.target.closest("button, input, label")) return;
        if (win.classList.contains("maximized")) return;
        const sx = e.clientX;
        const sy = e.clientY;
        const ox = win.offsetLeft;
        const oy = win.offsetTop;
        const onMove = (ev) => {
          const desk = document.getElementById("desktop");
          const dw = desk ? desk.clientWidth : window.innerWidth;
          const dh = desk ? desk.clientHeight : window.innerHeight - 32;
          const nx = Math.max(-win.offsetWidth + 80, Math.min(dw - 80, ox + ev.clientX - sx));
          const ny = Math.max(0, Math.min(dh - 90, oy + ev.clientY - sy));
          win.style.left = nx + "px";
          win.style.top = ny + "px";
        };
        const onUp = () => {
          document.removeEventListener("mousemove", onMove);
          document.removeEventListener("mouseup", onUp);
        };
        document.addEventListener("mousemove", onMove);
        document.addEventListener("mouseup", onUp);
        e.preventDefault();
      });
    }

    const rz = win.querySelector(".resize");
    if (rz) {
      rz.addEventListener("mousedown", (e) => {
        e.stopPropagation();
        e.preventDefault();
        const sx = e.clientX;
        const sy = e.clientY;
        const ow = win.offsetWidth;
        const oh = win.offsetHeight;
        const onMove = (ev) => {
          win.style.width = Math.max(minW || 300, ow + ev.clientX - sx) + "px";
          win.style.height = Math.max(minH || 260, oh + ev.clientY - sy) + "px";
        };
        const onUp = () => {
          document.removeEventListener("mousemove", onMove);
          document.removeEventListener("mouseup", onUp);
        };
        document.addEventListener("mousemove", onMove);
        document.addEventListener("mouseup", onUp);
      });
    }
  }

  function makeTitlebar(titleText, extraButtons) {
    const tb = el("div", { className: "titlebar" });
    const traffic = el("div", { className: "traffic" });
    traffic.appendChild(el("button", { className: "tl close", type: "button", dataset: { act: "close" }, title: "Close" }));
    traffic.appendChild(el("button", { className: "tl min", type: "button", dataset: { act: "min" }, title: "Minimize" }));
    traffic.appendChild(el("button", { className: "tl max", type: "button", dataset: { act: "max" }, title: "Maximize" }));
    tb.appendChild(traffic);
    tb.appendChild(el("div", { className: "wtitle" }, titleText));
    if (extraButtons && extraButtons.length) {
      const actions = el("div", { className: "tb-actions" });
      extraButtons.forEach((b) => actions.appendChild(b));
      tb.appendChild(actions);
    }
    return tb;
  }

  /* ── 1. Safe Recursive-Descent Math Parser (Zero eval / Zero Function) ── */
  function tokenizeExpr(raw) {
    const s = String(raw || "")
      .replace(/×/g, "*")
      .replace(/÷/g, "/")
      .replace(/−/g, "-")
      .replace(/√/g, "sqrt");
    const tokens = [];
    let i = 0;
    while (i < s.length) {
      const ch = s[i];
      if (/\s/.test(ch)) {
        i++;
        continue;
      }
      if (/[0-9.]/.test(ch)) {
        let start = i;
        let dots = 0;
        while (i < s.length && /[0-9.]/.test(s[i])) {
          if (s[i] === ".") dots++;
          if (dots > 1) throw new Error("Invalid number");
          i++;
        }
        // Optional scientific exponent e.g. 1e-5
        if (i < s.length && (s[i] === "e" || s[i] === "E")) {
          const expStart = i;
          i++;
          if (i < s.length && (s[i] === "+" || s[i] === "-")) i++;
          let digits = 0;
          while (i < s.length && /[0-9]/.test(s[i])) {
            digits++;
            i++;
          }
          if (digits === 0) i = expStart;
        }
        const num = Number(s.slice(start, i));
        if (!Number.isFinite(num)) throw new Error("Invalid number");
        tokens.push({ type: "num", value: num });
        continue;
      }
      if (/[A-Za-z]/.test(ch)) {
        let start = i;
        while (i < s.length && /[A-Za-z]/.test(s[i])) i++;
        const ident = s.slice(start, i).toLowerCase();
        if (ident === "sqrt" || ident === "ans" || ident === "pi") {
          tokens.push({ type: "id", value: ident });
        } else {
          throw new Error("Unknown token");
        }
        continue;
      }
      if ("+-*/%^()".includes(ch)) {
        tokens.push({ type: "op", value: ch });
        i++;
        continue;
      }
      throw new Error("Unexpected character");
    }

    // Insert implicit multiplication: 2(3), )(, 2pi, 2ans, 2sqrt(9), )2
    const out = [];
    for (let j = 0; j < tokens.length; j++) {
      const prev = out[out.length - 1];
      const cur = tokens[j];
      const prevVal = prev && (prev.type === "num" || (prev.type === "id" && prev.value !== "sqrt") || (prev.type === "op" && prev.value === ")"));
      const curVal = cur.type === "num" || cur.type === "id" || (cur.type === "op" && cur.value === "(");
      if (prevVal && curVal) {
        out.push({ type: "op", value: "*" });
      }
      out.push(cur);
    }
    return out;
  }

  function evaluateExpression(raw, lastAns) {
    const tokens = tokenizeExpr(raw);
    if (!tokens.length) return 0;
    let pos = 0;
    const peek = () => tokens[pos];
    const consume = () => tokens[pos++];

    function parseExpr() {
      let left = parseTerm();
      while (peek() && peek().type === "op" && (peek().value === "+" || peek().value === "-")) {
        const op = consume().value;
        const right = parseTerm();
        left = op === "+" ? left + right : left - right;
      }
      return left;
    }

    function parseTerm() {
      let left = parseUnary();
      while (peek() && peek().type === "op" && (peek().value === "*" || peek().value === "/" || peek().value === "%")) {
        const op = consume().value;
        const right = parseUnary();
        if (op === "*") left = left * right;
        else if (op === "/") {
          if (right === 0) throw new Error("Division by zero");
          left = left / right;
        } else {
          if (right === 0) throw new Error("Division by zero");
          left = left % right;
        }
      }
      return left;
    }

    function parseUnary() {
      if (peek() && peek().type === "op" && (peek().value === "+" || peek().value === "-")) {
        const op = consume().value;
        const val = parseUnary();
        return op === "-" ? -val : val;
      }
      return parsePower();
    }

    function parsePower() {
      let base = parsePrimary();
      if (peek() && peek().type === "op" && peek().value === "^") {
        consume();
        const exp = parseUnary(); // right-associative, supports 2^-3 and 2^3^2
        base = Math.pow(base, exp);
      }
      return base;
    }

    function parsePrimary() {
      const tok = peek();
      if (!tok) throw new Error("Syntax error");
      if (tok.type === "num") {
        consume();
        return tok.value;
      }
      if (tok.type === "id") {
        consume();
        if (tok.value === "pi") return Math.PI;
        if (tok.value === "ans") return Number.isFinite(lastAns) ? lastAns : 0;
        if (tok.value === "sqrt") {
          let arg;
          if (peek() && peek().type === "op" && peek().value === "(") {
            consume();
            arg = parseExpr();
            if (!peek() || peek().type !== "op" || peek().value !== ")") {
              throw new Error("Missing ')'");
            }
            consume();
          } else {
            arg = parseUnary();
          }
          if (arg < 0) throw new Error("Negative sqrt");
          return Math.sqrt(arg);
        }
      }
      if (tok.type === "op" && tok.value === "(") {
        consume();
        const val = parseExpr();
        if (!peek() || peek().type !== "op" || peek().value !== ")") {
          throw new Error("Missing ')'");
        }
        consume();
        return val;
      }
      throw new Error("Syntax error");
    }

    const result = parseExpr();
    if (pos < tokens.length) throw new Error("Syntax error");
    if (!Number.isFinite(result)) throw new Error("Overflow");
    return result;
  }

  function formatNumber(n) {
    if (Object.is(n, -0)) n = 0;
    const rounded = Number(n.toPrecision(12));
    if (Math.abs(rounded) >= 1e12 || (rounded !== 0 && Math.abs(rounded) < 1e-7)) {
      return rounded.toExponential(6).replace(/\.?0+e/, "e");
    }
    return String(rounded);
  }

  /* ── 2. Quick Notes App (/home/notes.txt) ──────────────────────────── */
  const QuickNotes = {
    win: null,
    textarea: null,
    statusEl: null,
    bytesEl: null,
    saveBtn: null,
    dirty: false,
    loadedOnce: false,

    mount() {
      const saveHeadBtn = el("button", { className: "btn primary", type: "button", id: "m2-notes-save" }, "Save");
      this.saveBtn = saveHeadBtn;

      const win = el("section", {
        className: "window closed",
        id: "win-notes",
        dataset: { app: "notes" },
      });
      win.style.left = "140px";
      win.style.top = "64px";
      win.style.width = "470px";
      win.style.height = "430px";

      win.appendChild(makeTitlebar("Quick Notes — /home/notes.txt", [saveHeadBtn]));

      const bar = el("div", { className: "m2-notes-bar" });
      bar.appendChild(el("span", { className: "m2-notes-path" }, NOTES_PATH));
      this.statusEl = el("span", { className: "m2-notes-status", id: "m2-notes-status" }, "Ready");
      bar.appendChild(this.statusEl);

      const reloadBtn = el("button", { className: "btn", type: "button", id: "m2-notes-reload" }, "Reload");
      const stampBtn = el("button", { className: "btn", type: "button", id: "m2-notes-stamp" }, "+ Time");
      const clearBtn = el("button", { className: "btn", type: "button", id: "m2-notes-clear" }, "Clear");
      bar.appendChild(reloadBtn);
      bar.appendChild(stampBtn);
      bar.appendChild(clearBtn);
      win.appendChild(bar);

      const wrap = el("div", { className: "m2-notes-wrap" });
      this.textarea = el("textarea", {
        id: "m2-notes-text",
        spellcheck: "false",
        placeholder: "Jot quick notes here — saved directly to kernel VFS /home/notes.txt…",
      });
      wrap.appendChild(this.textarea);
      win.appendChild(wrap);

      const foot = el("div", { className: "m2-notes-foot" });
      foot.appendChild(el("span", null, "Ctrl/Cmd+S to save · UTF-8 VFS limit"));
      this.bytesEl = el("span", { id: "m2-notes-bytes" }, "0 / 1023 B");
      foot.appendChild(this.bytesEl);
      win.appendChild(foot);
      win.appendChild(el("div", { className: "resize" }));

      document.getElementById("desktop").appendChild(win);
      this.win = win;
      bindUtilityChrome(win, 340, 280);

      this.textarea.addEventListener("input", () => {
        this.dirty = true;
        this.setStatus("Unsaved changes", "dirty");
        this.updateMeter();
      });
      saveHeadBtn.addEventListener("click", () => this.save());
      reloadBtn.addEventListener("click", () => this.load(true));
      stampBtn.addEventListener("click", () => {
        const stamp = "[" + new Date().toLocaleTimeString([], { hour: "2-digit", minute: "2-digit" }) + "] ";
        const cur = this.textarea.value;
        this.textarea.value = cur + (cur && !cur.endsWith("\n") ? "\n" : "") + stamp;
        this.dirty = true;
        this.setStatus("Unsaved changes", "dirty");
        this.updateMeter();
        this.textarea.focus();
      });
      clearBtn.addEventListener("click", () => {
        this.textarea.value = "";
        this.dirty = true;
        this.setStatus("Cleared (unsaved)", "dirty");
        this.updateMeter();
        this.textarea.focus();
      });
      this.updateMeter();
    },

    setStatus(text, cls) {
      if (!this.statusEl) return;
      this.statusEl.textContent = text;
      this.statusEl.className = "m2-notes-status" + (cls ? " " + cls : "");
    },

    updateMeter() {
      const val = this.textarea ? this.textarea.value : "";
      const bytes = utf8Len(val);
      const escBytes = escapedUtf8Len(val);
      const over = bytes > VFS_MAX_BYTES || escBytes > ESCAPED_MAX_BYTES;
      if (this.bytesEl) {
        this.bytesEl.textContent = bytes + " / " + VFS_MAX_BYTES + " B" + (escBytes > ESCAPED_MAX_BYTES ? " (escaped >1960 B)" : "");
        this.bytesEl.className = over ? "bad" : (bytes >= 850 ? "warn" : "");
      }
      if (this.saveBtn) this.saveBtn.disabled = over;
      return { bytes, escBytes, over };
    },

    async load(force) {
      if (this.loadedOnce && !force && this.dirty) return;
      this.setStatus("Loading…", "");
      try {
        const r = await fetch("/api/cat?path=" + encodeURIComponent(NOTES_PATH), { cache: "no-store" });
        const json = await r.json();
        if (r.ok && json && json.ok && json.data) {
          this.textarea.value = String(json.data.content || "");
          this.dirty = false;
          this.loadedOnce = true;
          this.setStatus("Loaded from VFS", "ok");
          this.updateMeter();
        } else if (json && json.error && json.error.code === "ENOENT") {
          this.textarea.value = "";
          this.dirty = false;
          this.loadedOnce = true;
          this.setStatus("New note (not yet saved)", "");
          this.updateMeter();
        } else {
          const msg = (json && json.error && json.error.message) || "Could not load notes";
          this.setStatus(msg, "err");
          emitToast("Quick Notes: " + msg, "err");
        }
      } catch {
        this.setStatus("Bridge unreachable", "err");
        emitToast("Quick Notes: bridge unreachable", "err");
      }
    },

    async save() {
      const content = this.textarea ? this.textarea.value : "";
      const { bytes, escBytes, over } = this.updateMeter();
      if (over) {
        const reason = bytes > VFS_MAX_BYTES
          ? "Exceeds 1023 B VFS limit (" + bytes + " B)"
          : "Escaped content exceeds 1960 B serial limit (" + escBytes + " B)";
        this.setStatus(reason, "err");
        emitToast("Quick Notes: " + reason, "err");
        return;
      }
      this.setStatus("Saving…", "");
      try {
        const r = await fetch("/api/write", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ path: NOTES_PATH, content }),
        });
        const json = await r.json();
        if (r.ok && json && json.ok) {
          this.dirty = false;
          this.loadedOnce = true;
          const savedBytes = (json.data && json.data.bytes != null) ? json.data.bytes : bytes;
          this.setStatus("Saved (" + savedBytes + " B)", "ok");
          emitToast("Saved " + NOTES_PATH + " (" + savedBytes + " B)", "ok");
        } else {
          const msg = (json && json.error && json.error.message) || "Save failed";
          this.setStatus(msg, "err");
          emitToast("Quick Notes: " + msg, "err");
        }
      } catch {
        this.setStatus("Save failed (bridge error)", "err");
        emitToast("Quick Notes: save failed", "err");
      }
    },
  };

  /* ── 3. Calculator App (Safe Parser, Zero eval) ────────────────────── */
  const CalculatorApp = {
    win: null,
    exprEl: null,
    outEl: null,
    histEl: null,
    expr: "",
    lastAns: 0,
    justEvaluated: false,
    history: [],

    mount() {
      const win = el("section", {
        className: "window closed",
        id: "win-calc",
        dataset: { app: "calc" },
      });
      win.style.left = "520px";
      win.style.top = "78px";
      win.style.width = "336px";
      win.style.height = "486px";

      win.appendChild(makeTitlebar("Calculator"));

      const body = el("div", { className: "m2-calc-body" });
      this.histEl = el("div", { className: "m2-calc-hist", id: "m2-calc-hist" });
      body.appendChild(this.histEl);

      const screen = el("div", { className: "m2-calc-screen" });
      this.exprEl = el("div", { id: "m2-calc-expr" }, "");
      this.outEl = el("div", { id: "m2-calc-out" }, "0");
      screen.appendChild(this.exprEl);
      screen.appendChild(this.outEl);
      body.appendChild(screen);

      const fnRow = el("div", { className: "m2-calc-fn-row" });
      [
        ["Ans", "Ans"],
        ["√", "sqrt("],
        ["^", "^"],
        ["%", "%"],
        ["(", "("],
        [")", ")"],
      ].forEach(([label, val]) => {
        const b = el("button", { className: "m2-calc-key fn", type: "button", dataset: { val } }, label);
        b.addEventListener("click", () => this.append(val));
        fnRow.appendChild(b);
      });
      body.appendChild(fnRow);

      const grid = el("div", { className: "m2-calc-grid" });
      const keys = [
        { label: "C", act: "clear", cls: "muted-key" },
        { label: "⌫", act: "back", cls: "muted-key" },
        { label: "±", act: "neg", cls: "muted-key" },
        { label: "÷", val: "/", cls: "op" },
        { label: "7", val: "7" },
        { label: "8", val: "8" },
        { label: "9", val: "9" },
        { label: "×", val: "*", cls: "op" },
        { label: "4", val: "4" },
        { label: "5", val: "5" },
        { label: "6", val: "6" },
        { label: "−", val: "-", cls: "op" },
        { label: "1", val: "1" },
        { label: "2", val: "2" },
        { label: "3", val: "3" },
        { label: "+", val: "+", cls: "op" },
        { label: "0", val: "0", cls: "span2" },
        { label: ".", val: "." },
        { label: "=", act: "eval", cls: "eq" },
      ];
      keys.forEach((k) => {
        const b = el("button", {
          className: "m2-calc-key" + (k.cls ? " " + k.cls : ""),
          type: "button",
        }, k.label);
        b.addEventListener("click", () => {
          if (k.act === "clear") this.clear();
          else if (k.act === "back") this.backspace();
          else if (k.act === "neg") this.toggleSign();
          else if (k.act === "eval") this.evaluate();
          else this.append(k.val);
        });
        grid.appendChild(b);
      });
      body.appendChild(grid);

      win.appendChild(body);
      win.appendChild(el("div", { className: "resize" }));
      document.getElementById("desktop").appendChild(win);
      this.win = win;
      bindUtilityChrome(win, 290, 420);
    },

    render() {
      this.outEl.classList.remove("err");
      this.outEl.textContent = this.expr || "0";
    },

    append(token) {
      const isOp = "+-*/%^".includes(token);
      if (this.justEvaluated) {
        this.expr = isOp ? formatNumber(this.lastAns) + token : token;
        this.justEvaluated = false;
      } else {
        this.expr += token;
      }
      this.render();
    },

    clear() {
      this.expr = "";
      this.justEvaluated = false;
      this.exprEl.textContent = "";
      this.render();
    },

    backspace() {
      if (this.justEvaluated) {
        this.clear();
        return;
      }
      if (this.expr.endsWith("sqrt(")) this.expr = this.expr.slice(0, -5);
      else if (this.expr.endsWith("Ans")) this.expr = this.expr.slice(0, -3);
      else this.expr = this.expr.slice(0, -1);
      this.render();
    },

    toggleSign() {
      if (!this.expr) {
        this.expr = "-";
      } else if (this.expr.startsWith("-")) {
        this.expr = this.expr.slice(1);
      } else {
        this.expr = "-(" + this.expr + ")";
      }
      this.justEvaluated = false;
      this.render();
    },

    evaluate() {
      if (!this.expr.trim()) return;
      const sourceExpr = this.expr;
      try {
        const val = evaluateExpression(sourceExpr, this.lastAns);
        const formatted = formatNumber(val);
        this.lastAns = val;
        this.exprEl.textContent = sourceExpr + " =";
        this.outEl.classList.remove("err");
        this.outEl.textContent = formatted;
        this.expr = formatted;
        this.justEvaluated = true;
        this.history.unshift({ expr: sourceExpr, result: formatted });
        if (this.history.length > 8) this.history.pop();
        this.renderHistory();
      } catch (e) {
        this.exprEl.textContent = sourceExpr;
        this.outEl.classList.add("err");
        this.outEl.textContent = e && e.message ? e.message : "Error";
        this.justEvaluated = false;
      }
    },

    renderHistory() {
      this.histEl.textContent = "";
      this.history.forEach((item) => {
        const btn = el("button", { className: "m2-calc-hist-item", type: "button" });
        btn.appendChild(el("span", null, item.expr));
        btn.appendChild(el("span", null, "= " + item.result));
        btn.addEventListener("click", () => {
          this.expr = item.result;
          this.justEvaluated = false;
          this.render();
        });
        this.histEl.appendChild(btn);
      });
    },

    handleKey(e) {
      if (!this.win || this.win.classList.contains("closed") || this.win.classList.contains("minimized") || !this.win.classList.contains("focused")) {
        return;
      }
      if (e.target && /^(INPUT|TEXTAREA|SELECT)$/.test(e.target.tagName)) return;
      if (e.metaKey || e.ctrlKey || e.altKey) return;
      const k = e.key;
      if (/^[0-9.]$/.test(k) || "+-*/%^()".includes(k)) {
        e.preventDefault();
        this.append(k);
      } else if (k === "Enter" || k === "=") {
        e.preventDefault();
        this.evaluate();
      } else if (k === "Backspace") {
        e.preventDefault();
        this.backspace();
      } else if (k === "Escape" || k === "Delete" || k.toLowerCase() === "c") {
        e.preventDefault();
        this.clear();
      }
    },
  };

  /* ── 4. Notification Center / Toast History Drawer ─────────────────── */
  const NotificationCenter = {
    btn: null,
    badge: null,
    drawer: null,
    listEl: null,
    countEl: null,
    open: false,
    filter: "all",
    items: [],
    unread: 0,

    mount() {
      const right = document.querySelector("#topbar .tb-right");
      if (right && !document.getElementById("m2-notif-btn")) {
        const btn = el("button", {
          id: "m2-notif-btn",
          type: "button",
          title: "Notification Center (Alt+N)",
          "aria-label": "Notification Center",
          "aria-expanded": "false",
        });
        btn.appendChild(makeSvg([
          ["path", { d: "M18 8A6 6 0 0 0 6 8c0 7-3 9-3 9h18s-3-2-3-9" }],
          ["path", { d: "M13.73 21a2 2 0 0 1-3.46 0" }],
        ]));
        this.badge = el("span", { id: "m2-notif-badge", className: "hidden" }, "0");
        btn.appendChild(this.badge);
        btn.addEventListener("click", (e) => {
          e.stopPropagation();
          this.toggle();
        });
        const connBadge = document.getElementById("conn-badge");
        right.insertBefore(btn, connBadge || null);
        this.btn = btn;
      }

      const drawer = el("aside", {
        id: "m2-notif-drawer",
        className: "hidden",
        role: "region",
        "aria-label": "Notification Center",
      });

      const head = el("div", { className: "m2-nd-head" });
      const titleWrap = el("div", { className: "m2-nd-title" });
      titleWrap.appendChild(el("span", null, "Notifications"));
      this.countEl = el("span", { className: "m2-nd-count" }, "0");
      titleWrap.appendChild(this.countEl);
      head.appendChild(titleWrap);

      const actions = el("div", { className: "m2-nd-actions" });
      const clearBtn = el("button", { className: "btn", type: "button", id: "m2-nd-clear" }, "Clear");
      const closeBtn = el("button", { className: "btn", type: "button", id: "m2-nd-close", "aria-label": "Close" }, "×");
      clearBtn.addEventListener("click", () => this.clearAll());
      closeBtn.addEventListener("click", () => this.hide());
      actions.appendChild(clearBtn);
      actions.appendChild(closeBtn);
      head.appendChild(actions);
      drawer.appendChild(head);

      const filters = el("div", { className: "m2-nd-filters" });
      [
        ["all", "All"],
        ["err", "Errors"],
        ["ok", "Success"],
      ].forEach(([key, label]) => {
        const fb = el("button", {
          className: "m2-nd-filter" + (key === "all" ? " active" : ""),
          type: "button",
          dataset: { filter: key },
        }, label);
        fb.addEventListener("click", () => {
          this.filter = key;
          filters.querySelectorAll(".m2-nd-filter").forEach((b) => {
            b.classList.toggle("active", b.dataset.filter === key);
          });
          this.render();
        });
        filters.appendChild(fb);
      });
      drawer.appendChild(filters);

      this.listEl = el("div", { className: "m2-nd-list", id: "m2-nd-list" });
      drawer.appendChild(this.listEl);
      document.body.appendChild(drawer);
      this.drawer = drawer;

      // Capture all toasts emitted by app.js, m2-apps.js, and m2-utilities.js
      const toastHost = document.getElementById("toasts");
      if (toastHost) {
        const obs = new MutationObserver((muts) => {
          for (const mut of muts) {
            mut.addedNodes.forEach((n) => {
              if (n.nodeType !== 1 || !n.classList.contains("toast")) return;
              const text = (n.textContent || "").trim();
              if (!text) return;
              let kind = "info";
              if (n.classList.contains("err") || n.classList.contains("bad")) kind = "err";
              else if (n.classList.contains("ok")) kind = "ok";
              else if (n.classList.contains("warn")) kind = "warn";
              this.record(text, kind);
            });
          }
        });
        obs.observe(toastHost, { childList: true });
      }

      document.addEventListener("mousedown", (e) => {
        if (!this.open) return;
        if (this.drawer.contains(e.target) || (this.btn && this.btn.contains(e.target))) return;
        this.hide();
      });

      this.render();
    },

    record(message, kind) {
      const time = new Date().toLocaleTimeString([], { hour: "2-digit", minute: "2-digit", second: "2-digit" });
      this.items.unshift({ message: String(message), kind: kind || "info", time });
      if (this.items.length > 60) this.items.pop();
      if (!this.open) {
        this.unread++;
        this.syncBadge();
      }
      this.render();
    },

    syncBadge() {
      if (!this.badge) return;
      if (this.unread > 0) {
        this.badge.textContent = this.unread > 99 ? "99+" : String(this.unread);
        this.badge.classList.remove("hidden");
      } else {
        this.badge.textContent = "0";
        this.badge.classList.add("hidden");
      }
    },

    toggle() {
      if (this.open) this.hide();
      else this.show();
    },

    show() {
      this.open = true;
      this.unread = 0;
      this.syncBadge();
      if (this.drawer) this.drawer.classList.remove("hidden");
      if (this.btn) {
        this.btn.classList.add("open");
        this.btn.setAttribute("aria-expanded", "true");
      }
      this.render();
    },

    hide() {
      this.open = false;
      if (this.drawer) this.drawer.classList.add("hidden");
      if (this.btn) {
        this.btn.classList.remove("open");
        this.btn.setAttribute("aria-expanded", "false");
      }
    },

    clearAll() {
      this.items = [];
      this.unread = 0;
      this.syncBadge();
      this.render();
    },

    render() {
      if (!this.listEl) return;
      if (this.countEl) this.countEl.textContent = String(this.items.length);
      const filtered = this.filter === "all"
        ? this.items
        : this.items.filter((it) => it.kind === this.filter);
      this.listEl.textContent = "";
      if (!filtered.length) {
        this.listEl.appendChild(el("div", { className: "m2-nd-empty" },
          this.items.length ? "No matching notifications." : "No notifications yet."));
        return;
      }
      filtered.forEach((it) => {
        const row = el("div", { className: "m2-nd-item " + it.kind });
        row.appendChild(el("div", { className: "m2-nd-msg" }, it.message));
        const meta = el("div", { className: "m2-nd-meta" });
        const label = it.kind === "err" ? "Error" : (it.kind === "ok" ? "Success" : (it.kind === "warn" ? "Warning" : "System"));
        meta.appendChild(el("span", null, label));
        meta.appendChild(el("span", null, it.time));
        row.appendChild(meta);
        this.listEl.appendChild(row);
      });
    },
  };

  /* ── 5. Dock & Command Palette Wiring ──────────────────────────────── */
  function injectDockUtilities() {
    const dock = document.getElementById("dock");
    if (!dock) return;
    const anchor = dock.querySelector(".dock-sep") || document.getElementById("m2-dock-tile") || null;

    const specs = [
      { id: "notes", label: "Quick Notes", fallback: "✎", onOpen: () => QuickNotes.load(false) },
      { id: "calc", label: "Calculator", fallback: "⊞", onOpen: null },
    ];

    specs.forEach((sp) => {
      if (dock.querySelector('.dock-item[data-open="' + sp.id + '"]')) return;
      const btn = el("button", {
        className: "dock-item",
        type: "button",
        dataset: { open: sp.id, tooltip: sp.label },
        "aria-label": sp.label,
      });
      const glyph = el("span", { className: "di-glyph g-" + sp.id }, sp.fallback);
      const dot = el("i", { className: "dot" });
      btn.appendChild(glyph);
      btn.appendChild(dot);
      btn.addEventListener("click", () => openUtilityWindow(sp.id, sp.onOpen));
      dock.insertBefore(btn, anchor);
    });

    if (window.MehtaM2Polish) {
      if (typeof window.MehtaM2Polish.upgradeDockTooltips === "function") {
        window.MehtaM2Polish.upgradeDockTooltips(dock);
      }
      if (typeof window.MehtaM2Polish.upgradeIcons === "function") {
        window.MehtaM2Polish.upgradeIcons(dock);
      }
    }
  }

  function wireCommandPalette() {
    const pal = window.MehtaM2 && window.MehtaM2.Palette;
    if (!pal || pal._m2UtilsPatched) return;
    pal._m2UtilsPatched = true;
    const origShow = pal.show.bind(pal);
    pal.show = async function () {
      await origShow();
      const extra = [
        { label: "Open Quick Notes", sub: "Utility · /home/notes.txt", run: () => openUtilityWindow("notes", () => QuickNotes.load(false)) },
        { label: "Open Calculator", sub: "Utility", run: () => openUtilityWindow("calc") },
        { label: "Toggle Notification Center", sub: "Utility · Alt+N", run: () => NotificationCenter.toggle() },
      ];
      pal.items = extra.concat(pal.items || []);
      pal.render();
    };
  }

  function bindShortcuts() {
    window.addEventListener("keydown", (e) => {
      if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === "s") {
        const win = QuickNotes.win;
        if (win && win.classList.contains("focused") && !win.classList.contains("closed") && !win.classList.contains("minimized")) {
          e.preventDefault();
          QuickNotes.save();
          return;
        }
      }
      if (e.altKey && e.key.toLowerCase() === "n") {
        e.preventDefault();
        NotificationCenter.toggle();
        return;
      }
      if (e.key === "Escape" && NotificationCenter.open) {
        e.preventDefault();
        NotificationCenter.hide();
        return;
      }
      CalculatorApp.handleKey(e);
    });
  }

  function init() {
    if (!document.getElementById("desktop")) return;
    QuickNotes.mount();
    CalculatorApp.mount();
    NotificationCenter.mount();
    injectDockUtilities();
    wireCommandPalette();
    bindShortcuts();
    syncWM();

    window.MehtaUtils = {
      QuickNotes,
      CalculatorApp,
      NotificationCenter,
      evaluateExpression,
      openQuickNotes: () => openUtilityWindow("notes", () => QuickNotes.load(false)),
      openCalculator: () => openUtilityWindow("calc"),
      notify: emitToast,
    };
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", init);
  } else {
    init();
  }
})();
