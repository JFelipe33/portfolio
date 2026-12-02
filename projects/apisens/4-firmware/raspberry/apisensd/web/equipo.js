// ApiSens technical panel (RF-11, L-07), behind the technician PIN: /api/metrics,
// /api/events and the self-test with its technical cause. No libraries.
"use strict";

const $ = (s) => document.querySelector(s);
const STATE = { ok: "operando", no_data: "sin dato", unreachable: "sin conexión", unknown: "esperando" };
const NODE = { temp: "Temperatura", weight: "Peso" };
const IFDESC = { wlan0: "Wi-Fi cliente (mantenimiento)", uap0: "Wi-Fi propia ApiSens", wpan0: "Thread (nodos)", lo: "Interna" };
const PORTDESC = { 22: "SSH", 53: "DNS de la red ApiSens (dnsmasq)", 67: "DHCP de la red ApiSens (dnsmasq)", 80: "web de otro proyecto (nginx)", 111: "rpcbind", 5353: "mDNS (avahi)", 8000: "otro proyecto (local)", 8080: "web de ApiSens" };
let lastOk = 0;

function bytes(n) {
  if (n == null) return "—";
  const u = ["B", "KiB", "MiB", "GiB"];
  let i = 0;
  while (n >= 1024 && i < u.length - 1) { n /= 1024; i++; }
  return `${n.toFixed(i ? 1 : 0)} ${u[i]}`;
}
function dur(s) {
  if (s == null) return "—";
  if (s < 120) return `${Math.round(s)} s`;
  if (s < 7200) return `${Math.round(s / 60)} min`;
  if (s < 172800) return `${(s / 3600).toFixed(1)} h`;
  return `${(s / 86400).toFixed(1)} d`;
}
function cell(tr, text, cls) {
  const td = document.createElement("td");
  td.textContent = text;
  if (cls) td.className = cls;
  tr.append(td);
}
function bar(el, pct) {
  el.style.width = `${Math.max(0, Math.min(100, pct))}%`;
  el.className = pct >= 90 ? "bad" : pct >= 75 ? "warn" : "";
}

function render(m) {
  $("#cpu").textContent = m.cpu_pct == null ? "—" : m.cpu_pct.toFixed(1);
  $("#cpu-meta").textContent =
    `${m.ncpu} núcleos · carga ${m.load.map((x) => x.toFixed(2)).join(" / ")}` +
    (m.soc_temp_c == null ? "" : ` · ${m.soc_temp_c.toFixed(1)} °C`);

  const memUsed = m.mem.total_kb - m.mem.avail_kb;
  const memPct = m.mem.total_kb ? (100 * memUsed) / m.mem.total_kb : 0;
  $("#mem").textContent = memPct.toFixed(0);
  bar($("#mem-bar"), memPct);
  const swapUsed = m.mem.swap_total_kb - m.mem.swap_free_kb;
  $("#mem-meta").textContent =
    `${bytes(memUsed * 1024)} de ${bytes(m.mem.total_kb * 1024)} · disponible ${bytes(m.mem.avail_kb * 1024)} · swap ${bytes(swapUsed * 1024)}`;

  const diskUsed = m.disk.total_b - m.disk.free_b;
  const diskPct = m.disk.total_b ? (100 * diskUsed) / m.disk.total_b : 0;
  $("#disk").textContent = diskPct.toFixed(0);
  bar($("#disk-bar"), diskPct);
  $("#disk-meta").textContent = `libre ${bytes(m.disk.free_b)} de ${bytes(m.disk.total_b)} · base de datos ${bytes(m.disk.db_b)}`;

  $("#rss").textContent = (m.proc.rss_kb / 1024).toFixed(1);
  $("#proc-meta").textContent =
    `CPU ${m.proc_cpu_pct == null ? "—" : m.proc_cpu_pct.toFixed(2)} % · pico ${(m.proc.rss_peak_kb / 1024).toFixed(1)} MiB · ` +
    `${m.proc.threads} hilos · ${m.cycles} ciclos (el más lento ${Math.round(m.max_cycle_ms)} ms)`;

  const tb = $("#ifs");
  tb.replaceChildren();
  for (const i of m.ifs) {
    if (!i.present && i.name === "lo") continue;
    const tr = document.createElement("tr");
    cell(tr, `${i.name} · ${IFDESC[i.name] || ""}`);
    // tun/virtual interfaces (wpan0, lo) report "unknown": that means up for them
    const st = !i.present ? "no existe" : i.operstate === "up" || i.operstate === "unknown" ? "activa" : i.operstate;
    cell(tr, st, st === "activa" ? "ok" : "bad");
    cell(tr, `${bytes(i.rx_bytes)} · ${i.rx_packets} paq.` + (i.rx_errs || i.rx_drop ? ` · ${i.rx_errs} err / ${i.rx_drop} desc.` : ""));
    cell(tr, `${bytes(i.tx_bytes)} · ${i.tx_packets} paq.` + (i.tx_errs || i.tx_drop ? ` · ${i.tx_errs} err / ${i.tx_drop} desc.` : ""));
    cell(tr, `${bytes(i.rx_bps)}/s / ${bytes(i.tx_bps)}/s`);
    tb.append(tr);
  }
  $("#radio").textContent =
    `Border Router (otbr-agent): ${m.otbr_running ? "en marcha" : "DETENIDO"} · interfaz Thread wpan0: ` +
    `${m.wpan0 === "absent" ? "NO EXISTE" : "activa"} · ` +
    `encendido hace ${dur(m.uptime_s)}`;

  const nb = $("#nodes");
  nb.replaceChildren();
  for (const n of m.nodes) {
    if (!n.installed) continue;
    const tr = document.createElement("tr");
    const h = n.health;
    cell(tr, NODE[n.kind] || n.kind);
    cell(tr, STATE[n.state] || n.state, n.state === "unreachable" ? "bad" : n.state === "ok" ? "ok" : "warn");
    cell(tr, h ? `${h.rssi_dbm} dBm` : "—");
    cell(tr, h ? dur(h.up_s) : "—");
    cell(tr, h ? String(h.reboots) : "—", h && h.reboots ? "warn" : "");
    cell(tr, h ? String(h.hsfail) : "—", h && h.hsfail ? "warn" : "");
    cell(tr, h ? h.ver : "—");
    nb.append(tr);
  }

  const ul = $("#ports");
  ul.replaceChildren();
  const seen = new Set();
  for (const p of m.ports) {
    const key = `${p.proto.replace("6", "")}/${p.port}`;
    if (seen.has(key)) continue;
    seen.add(key);
    const li = document.createElement("li");
    li.textContent = `${p.proto.replace("6", "").toUpperCase()} ${p.port} — ${p.apisensd ? "ApiSens" : PORTDESC[p.port] || "otro programa"}`;
    ul.append(li);
  }
  $("#footer").textContent =
    `Datos leídos de /proc y /sys por el propio servicio · muestra de hace ${Math.round(m.sample_ms_ago / 1000)} s, ` +
    `tomada en ${m.sample_ms == null ? "—" : m.sample_ms.toFixed(1)} ms`;
}

// ---------- technician area (F8, after S-01): PIN, full log, self-test causes ----------
const EVENT = {
  alert_raised: "Alerta", alert_cleared: "Alerta resuelta", node_state: "Estado del nodo",
  led: "LED", service: "Servicio", config: "Ajustes", selftest: "Autoprueba", node_reboot: "Reinicio del nodo",
  wifi_key: "Wi-Fi",
};
const EVNODE = { temp: "temperatura", weight: "peso", apisensd: "equipo" };
const ICON = ["✓", "⚠", "✗"], CLS = ["ok", "warn", "bad"];
let timer = null;

function renderEvents(list) {
  const ol = $("#events");
  ol.replaceChildren();
  for (const e of list) {
    const li = document.createElement("li");
    const t = document.createElement("time");
    t.textContent = new Date(e.t).toLocaleString("es-CO");
    const what = document.createElement("span");
    what.className = `k-${e.kind}`;
    what.textContent = `${EVENT[e.kind] || e.kind} · ${EVNODE[e.node] || e.node}: `;
    li.append(t, what, document.createTextNode(e.detail));
    ol.append(li);
  }
  if (!list.length) ol.append(Object.assign(document.createElement("li"), { textContent: "Sin eventos." }));
}

async function selftest() {
  const ul = $("#checks");
  try {
    const r = await fetch("api/selftest", { cache: "no-store" });
    const j = await r.json();
    ul.replaceChildren();
    for (const c of j.checks) {
      const li = document.createElement("li");
      li.className = CLS[c.level];
      const head = document.createElement("strong");
      head.textContent = `${ICON[c.level]} ${c.name}: `;
      li.append(head, document.createTextNode(c.detail));
      if (c.raw) {
        const d = document.createElement("div");
        d.className = "hint";
        d.textContent = c.raw;
        li.append(d);
      }
      ul.append(li);
    }
  } catch (e) {
    ul.replaceChildren(Object.assign(document.createElement("li"), { textContent: "Sin conexión con el equipo." }));
  }
}

function showLogin(msg) {
  if (timer) { clearInterval(timer); timer = null; }
  $("#techarea").hidden = true;
  $("#login").hidden = false;
  $("#login-error").textContent = msg || "";
  $("#conn").textContent = "";
  $("#pin").focus();
}

async function refresh() {
  try {
    const [r, e] = await Promise.all([
      fetch("api/metrics", { cache: "no-store" }),
      fetch("api/events?limit=40", { cache: "no-store" }),
    ]);
    if (r.status === 401 || e.status === 401) { showLogin("La sesión terminó: ingrese el PIN otra vez."); return; }
    if (!r.ok || !e.ok) throw new Error(r.status);
    const m = await r.json();
    renderEvents((await e.json()).events);
    if (!m.enabled || !m.valid) {
      $("#conn").textContent = m.enabled ? "Esperando la primera muestra…" : "Métricas desactivadas en el servicio";
      return;
    }
    render(m);
    lastOk = Date.now();
    $("#conn").textContent = `Actualizado ${new Date(lastOk).toLocaleTimeString("es-CO")}`;
    $("#conn").classList.remove("off");
  } catch (err) {
    $("#conn").textContent = "Sin conexión con el equipo";
    $("#conn").classList.add("off");
  }
}

function showTech() {
  $("#login").hidden = true;
  $("#techarea").hidden = false;
  refresh();
  selftest();
  if (!timer) timer = setInterval(refresh, 5000);
}

$("#login-form").addEventListener("submit", async (ev) => {
  ev.preventDefault();
  const body = new URLSearchParams({ pin: $("#pin").value });
  $("#pin").value = "";
  try {
    const r = await fetch("api/tech/login", { method: "POST", body, cache: "no-store" });
    const j = await r.json().catch(() => null);
    if (r.ok) { showTech(); return; }
    $("#login-error").textContent = (j && j.error) || "No se pudo entrar.";
  } catch (e) {
    $("#login-error").textContent = "Sin conexión con el equipo.";
  }
});
$("#logout").addEventListener("click", async () => {
  await fetch("api/tech/logout", { method: "POST", body: new URLSearchParams({}), cache: "no-store" }).catch(() => null);
  showLogin("");
});
$("#retest").addEventListener("click", selftest);

(async () => {
  try {
    const j = await (await fetch("api/tech", { cache: "no-store" })).json();
    if (j.tech) { showTech(); return; }
    showLogin(j.enabled ? "" : "El acceso técnico no está activado en este equipo (falta el PIN del kit).");
  } catch (e) {
    showLogin("Sin conexión con el equipo.");
  }
})();
