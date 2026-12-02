// ApiSens, page for the beekeeper (RF-07; simplified after S-01: only the
// hive, in plain words). Reads /api/status, /api/readings and /api/alerts from
// apisensd on the same device. No external libraries: works without Internet.
// The technical view (metrics, full log) is equipo.html, behind the PIN.
"use strict";

const POLL_MS = 5000;
const WHAT = { temp: "la temperatura", weight: "el peso" };
const OF = { temp: "de la temperatura", weight: "del peso" };
let kind = "temp";
let lastOk = 0;
let lastPoints = [];

const $ = (sel, root = document) => root.querySelector(sel);

function fmtClock(ms) {
  return new Date(ms).toLocaleTimeString("es-CO", { hour: "2-digit", minute: "2-digit" });
}
function fmtDay(ms) {
  const d = new Date(ms), today = new Date();
  const same = d.toDateString() === today.toDateString();
  return same ? `hoy ${fmtClock(ms)}` : `${d.toLocaleDateString("es-CO", { day: "numeric", month: "short" })} ${fmtClock(ms)}`;
}
function fmtAgo(s) {
  if (s == null) return "";
  if (s < 90) return "hace un momento";
  if (s < 3600) return `hace ${Math.round(s / 60)} min`;
  return `hace ${Math.round(s / 3600)} h`;
}
function cap(s) { return s.charAt(0).toUpperCase() + s.slice(1); }

async function getJSON(url) {
  const r = await fetch(url, { cache: "no-store" });
  if (!r.ok) throw new Error(`${url}: ${r.status}`);
  return r.json();
}

// What the beekeeper needs to know, in one sentence
function renderStatus(s) {
  if (s.configured === false) { // RF-09: not installed yet: the wizard first
    location.replace("setup.html");
    return;
  }
  $("#hive").textContent = s.hive || "Mi colmena";
  $("#apiary").textContent = s.apiary || "";
  const alerts = [], silent = [], waiting = [];
  let ledOn = false;
  for (const n of s.nodes) {
    const card = $(`#card-${n.kind}`);
    if (!card) continue;
    card.hidden = !n.installed;
    if (!n.installed) continue;
    const f = (name) => $(`[data-f="${name}"]`, card);
    const digits = n.kind === "weight" ? 2 : 1;
    const has = n.value != null && n.fresh;
    f("value").textContent = has ? n.value.toFixed(digits) : "—";
    card.style.opacity = has ? 1 : 0.75;
    if (n.state === "unreachable") {
      f("when").textContent = "El sensor no contesta.";
      silent.push(WHAT[n.kind]);
    } else if (!has) {
      f("when").textContent = n.kind === "weight" ? "Falta un dato válido de la báscula."
        : "Todavía sin medición.";
      waiting.push(OF[n.kind]);
    } else {
      f("when").textContent = `Medido ${fmtAgo(n.age_s)}`;
    }
    const on = n.alerts.filter((a) => a.active).map((a) => a.name);
    card.classList.toggle("alerting", on.length > 0);
    alerts.push(...on);
    if (on.length && n.led_alert) ledOn = true; // only a node that confirmed its LED (the weight node has none)
  }
  const box = $("#summary");
  box.className = "summary";
  if (alerts.length) {
    box.classList.add("bad");
    $("#summary-title").textContent = alerts.length === 1 ? `Aviso: ${alerts[0]}` : `Hay ${alerts.length} avisos`;
    $("#summary-text").textContent = (alerts.length > 1 ? `${alerts.map(cap).join(" · ")}. ` : "") +
      "Puede ser momento de revisar la colmena." + (ledOn ? " La luz del sensor parpadea en rojo." : "");
  } else if (silent.length) {
    box.classList.add("warn");
    $("#summary-title").textContent = `No llega ${silent.join(" ni ")}`;
    $("#summary-text").textContent = "Revise que el sensor esté enchufado y cerca del equipo.";
  } else {
    box.classList.add("ok");
    $("#summary-title").textContent = "Todo normal";
    $("#summary-text").textContent = waiting.length
      ? `Sin avisos. Aún no hay medición ${waiting.join(" ni ")}.`
      : "Sin avisos. Le avisaremos aquí y con la luz del sensor si algo cambia.";
  }
}

function renderAlerts(list) {
  const ol = $("#alerts");
  ol.replaceChildren();
  if (!list.length) {
    ol.append(Object.assign(document.createElement("li"), { textContent: "No ha habido avisos." }));
    return;
  }
  for (const a of list) {
    const li = document.createElement("li");
    const t = document.createElement("time");
    t.textContent = fmtDay(a.t);
    const what = document.createElement("span");
    what.className = a.raised ? "k-alert_raised" : "k-alert_cleared";
    // a node that stops answering comes as its own phrase (plan, tema 4)
    what.textContent = a.raised || a.node_event ? cap(a.what) : `Se normalizó: ${a.what}`;
    li.append(t, what);
    ol.append(li);
  }
}

function renderChart(points) {
  const svg = $("#chart");
  const W = Math.max(280, Math.round(svg.clientWidth || 600)), H = 220, L = 48, R = 10, T = 10, B = 26;
  svg.setAttribute("viewBox", `0 0 ${W} ${H}`);
  svg.replaceChildren();
  const note = $("#chart-note");
  if (points.length < 2) {
    note.textContent = "Todavía no hay suficientes mediciones para la gráfica.";
    return;
  }
  const xs = points.map((p) => p[0]), ys = points.map((p) => p[1]);
  const x0 = xs[0], x1 = xs[xs.length - 1];
  // E8: in the weight tab the hive's reference (set by hand) is drawn too, to see the gain
  const ref = kind === "weight" && lastScale && lastScale.ref && lastScale.ref.have ? lastScale.ref.kg : null;
  let y0 = Math.min(...ys, ...(ref != null ? [ref] : [])), y1 = Math.max(...ys, ...(ref != null ? [ref] : []));
  if (y1 - y0 < (kind === "temp" ? 1 : 0.2)) { const m = (y0 + y1) / 2, h = kind === "temp" ? 0.5 : 0.1; y0 = m - h; y1 = m + h; }
  const sx = (x) => L + ((x - x0) / Math.max(1, x1 - x0)) * (W - L - R);
  const sy = (y) => T + (1 - (y - y0) / (y1 - y0)) * (H - T - B);
  const ns = "http://www.w3.org/2000/svg";
  const el = (name, attrs, text) => {
    const e = document.createElementNS(ns, name);
    for (const [k, v] of Object.entries(attrs)) e.setAttribute(k, v);
    if (text != null) e.textContent = text;
    svg.append(e);
    return e;
  };
  const step = (y1 - y0) / 4;
  const digits = step >= 1 ? 0 : step >= 0.1 ? 1 : 2;
  for (let i = 0; i <= 4; i++) {
    const y = y0 + step * i;
    el("line", { class: "grid", x1: L, x2: W - R, y1: sy(y), y2: sy(y) });
    el("text", { class: "axis", x: L - 6, y: sy(y) + 4, "text-anchor": "end" }, y.toFixed(digits));
  }
  el("text", { class: "axis", x: L, y: H - 6 }, fmtDay(x0));
  el("text", { class: "axis", x: W - R, y: H - 6, "text-anchor": "end" }, fmtDay(x1));
  const d = points.map((p, i) => `${i ? "L" : "M"}${sx(p[0]).toFixed(1)},${sy(p[1]).toFixed(1)}`).join("");
  el("path", { class: "area", d: `${d}L${sx(x1).toFixed(1)},${H - B}L${sx(x0).toFixed(1)},${H - B}Z` });
  el("path", { class: "line", d });
  if (ref != null) {
    el("line", { class: "refline", x1: L, x2: W - R, y1: sy(ref), y2: sy(ref) });
    el("text", { class: "axis", x: W - R, y: sy(ref) - 4, "text-anchor": "end" }, `referencia ${ref.toFixed(2)} kg`);
  }
  const unit = kind === "temp" ? "°C" : "kg", dg = kind === "temp" ? 1 : 2;
  const gain = ref != null ? ys[ys.length - 1] - ref : null;
  note.textContent = `Entre ${Math.min(...ys).toFixed(dg)} y ${Math.max(...ys).toFixed(dg)} ${unit} desde ${fmtDay(x0)}` +
    (gain != null ? `. Ganancia desde la referencia: ${gain >= 0 ? "+" : ""}${gain.toFixed(2)} kg` : "");
}

// Every 5 s only the small status (~0.7 KB); the history (~17 KB) and the
// alerts every 30 s or when the tab changes. Several phones on the device's
// Wi-Fi share little airtime (S-01, 27 Nov: the page felt slow far from the Pi).
const SLOW_MS = 30000;
let lastSlow = 0;

async function refresh(force) {
  try {
    const slow = force === true || Date.now() - lastSlow >= SLOW_MS;
    const [s, r, a] = await Promise.all([
      getJSON("api/status"),
      slow ? getJSON(`api/readings?kind=${kind}&limit=720`) : null,
      slow ? getJSON("api/alerts") : null,
    ]);
    renderStatus(s);
    if (slow) {
      lastSlow = Date.now();
      lastPoints = r.points;
      renderChart(r.points);
      renderAlerts(a.alerts);
    }
    lastOk = Date.now();
    const c = $("#conn");
    c.textContent = `Actualizado ${fmtClock(lastOk)}`;
    c.classList.remove("off");
  } catch (err) {
    const c = $("#conn");
    c.textContent = "Sin conexión con el equipo: revise que su celular siga en la red ApiSens.";
    c.classList.add("off");
  }
}

for (const b of document.querySelectorAll(".tabs button")) {
  b.addEventListener("click", () => {
    kind = b.dataset.kind;
    for (const o of document.querySelectorAll(".tabs button")) o.setAttribute("aria-selected", String(o === b));
    refresh(true);
  });
}
window.addEventListener("resize", () => renderChart(lastPoints));

// How to come back: the phone's "sign in to network" notice goes away after
// the first tap, so the page explains the other ways (shown until dismissed).
function tipSeen() { try { return localStorage.getItem("apisens-tip") === "1"; } catch (e) { return false; } }
$("#reopen").hidden = tipSeen();
$("#hide-tip").addEventListener("click", () => {
  $("#reopen").hidden = true;
  try { localStorage.setItem("apisens-tip", "1"); } catch (e) { /* private mode: ask again next time */ }
});
$("#show-tip").addEventListener("click", (ev) => {
  ev.preventDefault();
  $("#reopen").hidden = false;
  $("#reopen").scrollIntoView({ behavior: "smooth" });
});
// «Calibración de la báscula», paso 1 (E5): «Ajustar cero». The page only
// asks; apisensd sends it to the weight node over CoAPS (PUT /cal/zero) and the
// node checks the readings are steady (noise and trend over 10 s windows)
// before saving the new tare. The factor k is never changed here.
const ZERO_FAST_MS = 2000;
let zeroTimer = null, zeroAsked = false;

function grams(uv, k) {
  return uv != null && k ? Math.abs(uv / k) * 1000 : null;
}
function zeroShow(part) {
  for (const id of ["zero-idle", "zero-ask", "zero-run"]) $(`#${id}`).hidden = id !== part;
}
async function zeroPost(path, body) {
  const r = await fetch(path, {
    method: "POST", cache: "no-store",
    headers: { "Content-Type": "application/x-www-form-urlencoded" }, body: body || "",
  });
  const j = await r.json().catch(() => ({}));
  if (!r.ok) throw new Error(j.error || `Error ${r.status}`);
  return j;
}
function renderZero(t) {
  $("#scale").hidden = !t.weight_installed;
  const running = t.pending === "start" || t.following;
  const res = $("#zero-result");
  if (running) {
    zeroShow("zero-run");
    const sd = grams(t.sd_uv, t.k_uv_per_kg), tr = grams(t.trend_uv, t.k_uv_per_kg);
    const sdx = grams(t.sd_max_uv, t.k_uv_per_kg), trx = grams(t.trend_max_uv, t.k_uv_per_kg);
    $("#zero-prog").max = t.max || 9;
    $("#zero-prog").value = t.windows || 0;
    let d;
    if (t.pending === "start" || !t.have || t.state !== "measuring") d = "Enviando el pedido a la báscula…";
    else if (t.windows < t.need) d = `Midiendo: ${t.windows * 10} s de al menos ${t.need * 10} s.`;
    else d = `Esperando que se quede quieta: fluctuación ${sd.toFixed(0)} g (máx. ${sdx.toFixed(0)}), ` +
      `deriva ${tr.toFixed(0)} g (máx. ${trx.toFixed(0)}). ${t.windows * 10} s de ${t.max * 10} s.`;
    if (t.unconfirmed) d = "Se perdió la comunicación con la báscula. Al reconectar se confirma qué cero quedó.";
    $("#zero-detail").textContent = d;
    res.textContent = "";
    return;
  }
  zeroShow(zeroAsked ? "zero-ask" : "zero-idle");
  // Only a job followed during this visit shows its result (not one from before)
  if (!zeroTimer || !t.have) return;
  const k = t.k_uv_per_kg;
  if (t.state === "saved") {
    const moved = t.new_uv != null && t.prev_uv != null && k ? ((t.new_uv - t.prev_uv) / k) * 1000 : null;
    res.textContent = "Cero ajustado y guardado en la báscula" +
      (moved != null ? ` (se corrigió ${moved >= 0 ? "+" : ""}${moved.toFixed(0)} g).` : ".");
    res.className = "ok-text";
  } else if (t.state === "unstable") {
    res.textContent = "La lectura no se quedó quieta: se conservó el cero anterior. Revise que nada toque la plataforma e intente de nuevo.";
    res.className = "warn-text";
  } else if (t.state === "cancelled") {
    res.textContent = "Ajuste cancelado: se conservó el cero anterior.";
    res.className = "";
  } else if (t.state === "failed") {
    res.textContent = "La báscula no pudo medir o guardar: se conservó el cero anterior.";
    res.className = "warn-text";
  }
  zeroStop();
}
async function zeroRefresh() {
  try { renderZero(await getJSON("api/tare")); } catch (e) { /* the status line already says it */ }
}
function zeroFast() {
  if (!zeroTimer) zeroTimer = setInterval(zeroRefresh, ZERO_FAST_MS);
}
function zeroStop() {
  if (zeroTimer) { clearInterval(zeroTimer); zeroTimer = null; }
  zeroAsked = false;
}
$("#zero-btn").addEventListener("click", () => { zeroAsked = true; $("#zero-result").textContent = ""; zeroShow("zero-ask"); });
$("#zero-no").addEventListener("click", () => { zeroAsked = false; zeroShow("zero-idle"); });
$("#zero-yes").addEventListener("click", async () => {
  try {
    await zeroPost("api/tare/start", "confirm=VACIA");
    zeroShow("zero-run");
    $("#zero-detail").textContent = "Enviando el pedido a la báscula…";
    zeroFast();
  } catch (e) {
    $("#zero-result").textContent = e.message;
    zeroShow("zero-idle");
  }
});
$("#zero-cancel").addEventListener("click", async () => {
  try { await zeroPost("api/tare/cancel"); } catch (e) { $("#zero-result").textContent = e.message; }
});
zeroRefresh().then(() => { if (!$("#zero-run").hidden) zeroFast(); });
setInterval(() => { if (!zeroTimer) zeroRefresh().then(() => { if (!$("#zero-run").hidden) zeroFast(); }); }, POLL_MS);

// «Calibración de la báscula» (E6): Modo Usuario, Modo Desarrollador and the
// hive's reference. The wizards run in apisensd (so a reload or a second phone
// sees the same step); the page shows GET api/scale and sends POST api/scale.
const ASK = new Set([1, 6, 8, 10, 14, 16, 18, 20]);
const P = { INPUT: 3, VERIFY: 5, REVIEW: 12, SAVING: 13, R_REVIEW: 22, PAUSED: 23, DONE: 24 };
let scaleTimer = null, lastScale = null;

function f1(v, d = 1) { return v == null ? "—" : Number(v).toFixed(d); }
async function scalePost(action, extra) {
  const body = new URLSearchParams(Object.assign({ action }, extra || {}));
  const r = await fetch("api/scale", { method: "POST", cache: "no-store", body });
  const j = await r.json().catch(() => ({}));
  if (!r.ok) throw new Error(j.error || `Error ${r.status}`);
  setTimeout(scaleRefresh, 400);
  setTimeout(scaleRefresh, 1500);
}
function btn(text, action, primary, extra) {
  const b = document.createElement("button");
  b.textContent = text;
  if (primary) b.className = "primary";
  b.addEventListener("click", () => {
    let body;
    try { body = typeof extra === "function" ? extra() : extra; } catch (e) { $("#wiz-note").textContent = e.message; return; }
    scalePost(action, body).catch((e) => { $("#wiz-note").textContent = e.message; });
  });
  return b;
}
function table(head, rows) {
  const t = document.createElement("table");
  t.className = "grid-table";
  const tr = document.createElement("tr");
  for (const h of head) tr.append(Object.assign(document.createElement("th"), { textContent: h }));
  t.append(tr);
  for (const r of rows) {
    const x = document.createElement("tr");
    for (const v of r) x.append(Object.assign(document.createElement("td"), { textContent: v }));
    t.append(x);
  }
  return t;
}
function devStats(rows) {
  const by = new Map();
  for (const r of rows.filter((r) => r.kind === "d")) {
    if (!by.has(r.mass_g)) by.set(r.mass_g, []);
    by.get(r.mass_g).push(r);
  }
  const out = [];
  let zmin = Infinity, zmax = -Infinity, worst = 0;
  for (const [m, rs] of by) {
    const loads = rs.map((r) => r.load_g), errs = rs.map((r) => Math.abs(r.err_g));
    const mean = loads.reduce((a, b) => a + b, 0) / loads.length;
    const sd = Math.sqrt(loads.reduce((a, b) => a + (b - mean) ** 2, 0) / Math.max(1, loads.length - 1));
    for (const r of rs) { zmin = Math.min(zmin, r.zero_g, r.ret_g); zmax = Math.max(zmax, r.zero_g, r.ret_g); }
    worst = Math.max(worst, ...errs);
    out.push([`${m} g${rs[0].cal ? " (calibración)" : ""}`, String(rs.length), f1(mean),
      f1(errs.reduce((a, b) => a + b, 0) / errs.length), f1(Math.max(...errs)), f1(sd)]);
  }
  return { table: out, drift: isFinite(zmax) ? zmax - zmin : null, worst };
}
function renderRef(s) {
  const panel = $("#ref-panel");
  panel.hidden = !s.weight_installed;
  const r = s.ref;
  $("#placed-hint").hidden = !r.placed_hint;
  const busy = s.mode && !s.done;
  $("#ref-btn").disabled = !!busy;
  const line = $("#ref-line");
  // in the beekeeper's words: what is saved and when we warn
  const hold = r.hold_s >= 60 ? `${f1(r.hold_s / 60, 0)} min` : `${f1(r.hold_s, 0)} s`;
  if (r.have) {
    const diff = r.diff_kg == null ? "falta una medición" : `${r.diff_kg >= 0 ? "+" : ""}${r.diff_kg.toFixed(2)} kg`;
    $("#ref-text").textContent = `Peso de referencia: ${r.kg.toFixed(2)} kg (${fmtDay(r.wall_ms)}). Cambio desde entonces: ${diff}. ` +
      `Le avisamos si el peso pasa de ${f1(r.max_kg, 2)} kg o si cambia de golpe más de ${f1(r.dev_kg, 2)} kg y se mantiene ${hold}.`;
    line.hidden = false;
    line.textContent = `Referencia ${r.kg.toFixed(2)} kg · cambio ${diff}`;
  } else {
    $("#ref-text").textContent = `Le avisamos si el peso pasa de ${f1(r.max_kg, 2)} kg. Cuando la colmena esté en su lugar, ` +
      `pulse «Establecer nueva referencia» para guardar su peso como referencia: así también le avisamos si cambia de golpe.`;
    line.hidden = true;
  }
}
// Bench history (E3, I-02, 30 nov 2026, same masses): to compare a new run
const HIST = {
  546: { mean: 532.2, abs: 13.8, max: 20.8 },
  687: { mean: 665.2, abs: 21.8, max: 25.0 },
  806: { mean: 773.2, abs: 32.8, max: 36.0 },
};
function histText(m) {
  const h = HIST[Math.round(m)];
  return h ? `${f1(h.mean)} g (error medio ${f1(h.abs)} g)` : "—";
}
function massOk(v) {
  const g = Number(v);
  return v !== "" && isFinite(g) && g > 0 && g <= 12000;
}
function renderWizard(s) {
  const active = !!s.mode;
  const dev = s.mode === "desarrollador";
  $("#wiz").hidden = !active;
  $("#wiz-start").hidden = active || !$("#dev-setup").hidden;
  if (!active) return;
  $("#dev-setup").hidden = true;
  $("#wiz-title").textContent = s.title;
  $("#wiz-prompt").textContent = s.prompt;
  $("#wiz-note").textContent = s.note || "";
  $("#wiz-meas").hidden = !s.measuring;
  if (s.measuring) {
    $("#wiz-prog").max = s.max_windows || 9;
    $("#wiz-prog").value = s.windows || 0;
    // Modo Usuario: grams only; the noise/drift figures stay internal
    $("#wiz-detail").textContent = !dev ? `Peso actual: ${f1(s.live_g, 0)} g.`
      : `Peso actual ${f1(s.live_g, 0)} g · variación de la señal ${f1(s.sd_g)} g (máx. ${f1(s.sd_max_g)} g) · ` +
        `deriva ${f1(s.trend_g)} g (máx. ${f1(s.trend_max_g)} g) · ventana ${s.windows} de ${s.max_windows}`;
  }
  const input = $("#wiz-input"), mass = $("#wiz-mass");
  const showInput = s.phase === P.INPUT || s.phase === P.VERIFY;
  if (showInput && input.hidden) mass.value = ""; // the user types the mass every time
  input.hidden = !showInput;
  const sum = $("#wiz-summary");
  sum.replaceChildren();
  if (s.mode === "usuario") {
    const rows = s.rows.filter((r) => r.kind === "c" || r.kind === "v");
    if (rows.length) {
      sum.append(table(["Uso", "Peso conocido (g)", "Peso medido (g)", "Diferencia (g)", "Cero al retirar (g)", "Histórico de banco"],
        rows.map((r) => r.kind === "c"
          ? ["Calibración (calcula el factor)", f1(r.mass_g, 0), `${f1(r.load_g)} antes de calibrar`, f1(r.err_g), "—", histText(r.mass_g)]
          : [`Comprobación, ciclo ${r.cycle}`, f1(r.mass_g, 0), f1(r.load_g), f1(r.err_g), f1(r.shift_g), histText(r.mass_g)])));
    }
  }
  if (dev) {
    const d = s.rows.filter((r) => r.kind === "d");
    if (d.length) {
      sum.append(table(["Masa (g)", "Ciclo", "Cero (µV)", "Carga (µV)", "Retorno (µV)", "Tara (µV)", "Factor (µV/kg)",
        "Variación señal (µV)", "Deriva (µV)", "Peso medido (g)", "Error (g)", "Retorno a cero (g)"],
        d.map((r) => [`${f1(r.mass_g, 0)}${r.cal ? " *" : ""}`, String(r.cycle), f1(r.zero_uv, 2), f1(r.load_uv, 2),
          f1(r.ret_uv, 2), f1(r.r0_uv, 2), f1(r.k, 3), f1(r.sd_uv, 2), f1(r.trend_uv, 2), f1(r.load_g), f1(r.err_g), f1(r.shift_g)])));
      const st = devStats(s.rows);
      sum.append(table(["Masa", "Ciclos", "Promedio (g)", "Error abs. medio (g)", "Error abs. máx. (g)", "Dispersión (g)", "Histórico de banco"],
        st.table.map((row, i) => row.concat([histText([...new Set(d.map((r) => r.mass_g))][i])]))));
      sum.append(Object.assign(document.createElement("p"), {
        textContent: `Deriva del cero durante la serie: ${f1(st.drift)} g. Peor error: ${f1(st.worst)} g. * masa usada para calibrar.`,
      }));
    }
  }
  const b = $("#wiz-buttons");
  b.replaceChildren();
  const withMass = (action) => () => {
    if (!massOk(mass.value)) throw new Error("Escribe un peso conocido entre 1 y 12000 g.");
    return { mass_g: mass.value };
  };
  if (ASK.has(s.phase)) b.append(btn("Continuar", "next", true));
  if (s.phase === P.INPUT) b.append(btn("Continuar", "next", true, withMass("next")));
  if (s.phase === P.VERIFY) {
    b.append(btn("Guardar calibración", "finish", true));
    b.append(btn("Comprobar con otra masa", "verify", false, withMass("verify")));
  }
  if (s.phase === P.REVIEW) b.append(btn("Guardar", "save", true));
  if (s.phase === P.R_REVIEW) b.append(btn("Guardar referencia", "save", true));
  if (s.phase === P.PAUSED) b.append(btn("Intentar de nuevo", "retry", true));
  if (s.phase === P.DONE) {
    if (dev && s.rows.some((r) => r.kind === "d")) {
      const a = Object.assign(document.createElement("a"), { href: "api/scale/report.csv", className: "button", textContent: "Descargar CSV" });
      a.download = "apisens_precision.csv";
      b.append(a);
    }
    b.append(btn("Cerrar", "close", false));
  } else if (s.phase !== P.SAVING) {
    b.append(btn("Cancelar", "cancel", false));
  }
}
async function scaleRefresh() {
  try {
    const s = await getJSON("api/scale");
    lastScale = s;
    renderRef(s);
    renderWizard(s);
    const fast = s.mode && !s.done;
    if (fast && !scaleTimer) scaleTimer = setInterval(scaleRefresh, 2000);
    if (!fast && scaleTimer) { clearInterval(scaleTimer); scaleTimer = null; }
  } catch (e) { /* the status line says it */ }
}
$("#user-btn").addEventListener("click", () => scalePost("usuario").catch((e) => { $("#zero-result").textContent = e.message; }));
$("#dev-btn").addEventListener("click", () => { $("#dev-setup").hidden = false; $("#wiz-start").hidden = true; });
$("#dev-back").addEventListener("click", () => { $("#dev-setup").hidden = true; $("#wiz-start").hidden = false; });
$("#dev-go").addEventListener("click", () => {
  const ms = $("#dev-masses").value.split(/[,; ]+/).filter((x) => x !== "");
  if (!ms.length || !ms.every(massOk) || ($("#dev-cal").value !== "" && !massOk($("#dev-cal").value))) {
    $("#zero-result").textContent = "Escribe pesos conocidos entre 1 y 12000 g, separados por comas.";
    return;
  }
  scalePost("desarrollador", { masses: $("#dev-masses").value, cal_g: $("#dev-cal").value })
    .then(() => { $("#dev-setup").hidden = true; })
    .catch((e) => { $("#zero-result").textContent = e.message; });
});
$("#ref-btn").addEventListener("click", () => {
  scalePost("referencia").then(() => $("#scale").scrollIntoView({ behavior: "smooth" }))
    .catch((e) => { $("#ref-text").textContent = e.message; });
});
$("#placed-later").addEventListener("click", () => scalePost("dismiss").catch(() => {}));
scaleRefresh();
setInterval(() => { if (!scaleTimer) scaleRefresh(); }, POLL_MS);

getJSON("api/wifi").then((w) => {
  for (const e of document.querySelectorAll(".ssid")) e.textContent = w.ssid;
}).catch(() => {});
// RF-14: after a power cut without Internet the Pi starts with the last time it
// saved; the phone's clock corrects it. The service ignores it when the Pi is
// synced by the network, already within 30 s, or when it would date data backwards.
zeroPost("api/time", `ms=${Date.now()}`).catch(() => {}).finally(() => refresh());
setInterval(refresh, POLL_MS);
