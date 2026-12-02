// ApiSens bring-up wizard (RF-09, F8). Talks to /api/setup, /api/time,
// /api/selftest and /api/setup/finish on the same device. No libraries.
"use strict";

const $ = (s) => document.querySelector(s);
const steps = ["s1", "s2", "s3", "s4"];
let configured = false;

function show(id) {
  for (const s of document.querySelectorAll(".step")) s.hidden = s.id !== id;
  const i = steps.indexOf(id);
  $("#stepnum").textContent = i >= 0 ? `Paso ${i + 1} de ${steps.length}` : "";
  window.scrollTo(0, 0);
  if (id === "s4") selftest();
}

async function api(path, form) {
  const opt = form ? { method: "POST", body: new URLSearchParams(form), cache: "no-store" } : { cache: "no-store" };
  const r = await fetch(path, opt);
  let j = null;
  try { j = await r.json(); } catch (e) { /* not JSON */ }
  return { status: r.status, j };
}

async function load() {
  const { j } = await api("api/setup");
  if (!j) return;
  configured = j.configured;
  if (configured) {
    $("#title").textContent = "Ajustes de ApiSens";
    $("#subtitle").textContent = "Cambie los nombres o los avisos. Los cambios se aplican enseguida.";
    $("#back").hidden = false;
    $("#settings-links").hidden = false;
    $("#reset-link").hidden = false;
  }
  api("api/wifi").then(({ j: w }) => {
    if (!w) return;
    $("#ssid").textContent = w.ssid;
    $("#ssid2").textContent = w.ssid;
    for (const e of document.querySelectorAll(".ssid")) e.textContent = w.ssid;
    if (!w.can_change) { $("#settings-links").hidden = true; for (const b of document.querySelectorAll('[data-next="wifi"]')) b.hidden = true; }
  });
  $("#apiary").value = j.apiary;
  $("#hive").value = j.hive;
  $("#temp_max_c").value = j.temp_max_c;
  $("#temp_min_c").value = j.temp_min_c;
  $("#weight_rate_kg").value = j.weight_rate_kg;
  $("#weight_window_min").value = Math.round(j.weight_window_s / 60);
  $("#weight_max_kg").value = j.weight_max_kg;
  // RF-14: the phone's clock, if the device has no better source
  const t = await api("api/time", { ms: String(Date.now()) });
  const why = t.j && t.j.reason ? t.j.reason.charAt(0).toUpperCase() + t.j.reason.slice(1) : "";
  $("#clock").textContent = t.j
    ? (t.j.set ? "El equipo tomó la hora de su celular." : `${why}.`)
    : "No se pudo comprobar la hora.";
}

function validName(s) { return s.trim().length > 0 && !s.includes("#"); }

for (const b of document.querySelectorAll("[data-next]")) {
  b.addEventListener("click", () => {
    if (b.closest(".step").id === "s2") {
      if (!validName($("#apiary").value) || !validName($("#hive").value)) {
        $("#e2").textContent = "Escriba los dos nombres (sin el símbolo #).";
        return;
      }
      $("#e2").textContent = "";
    }
    show(b.dataset.next);
  });
}
for (const b of document.querySelectorAll("[data-prev]")) b.addEventListener("click", () => show(b.dataset.prev));

$("#save").addEventListener("click", async () => {
  const min = Number($("#temp_min_c").value), max = Number($("#temp_max_c").value);
  if (!(min < max)) { $("#e3").textContent = "La temperatura mínima debe ser menor que la máxima."; return; }
  const form = {
    apiary: $("#apiary").value.trim(), hive: $("#hive").value.trim(),
    temp_max_c: $("#temp_max_c").value, temp_min_c: $("#temp_min_c").value,
    weight_rate_kg: $("#weight_rate_kg").value,
    weight_window_s: String(Math.max(1, Number($("#weight_window_min").value)) * 60),
    weight_max_kg: $("#weight_max_kg").value,
  };
  $("#save").disabled = true;
  try {
    const r = await api("api/setup", form);
    if (r.status !== 200 || !r.j || !r.j.ok) {
      $("#e3").textContent = (r.j && r.j.error) || "No se pudo guardar. Intente de nuevo.";
      return;
    }
    $("#e3").textContent = "";
    show("s4");
  } catch (e) {
    $("#e3").textContent = "Sin conexión con el equipo. Revise que su celular siga conectado a su red.";
  } finally {
    $("#save").disabled = false;
  }
});

const ICON = ["✓", "⚠", "✗"];
const CLS = ["ok", "warn", "bad"];

async function selftest() {
  const ul = $("#checks");
  ul.replaceChildren(Object.assign(document.createElement("li"), { textContent: "Comprobando…" }));
  $("#finish").disabled = true;
  let r;
  try { r = await api("api/selftest"); } catch (e) { r = { j: null }; }
  ul.replaceChildren();
  if (!r.j) { $("#verdict").textContent = "Sin conexión con el equipo."; return; }
  for (const c of r.j.checks) {
    const li = document.createElement("li");
    li.className = CLS[c.level];
    const head = document.createElement("strong");
    head.textContent = `${ICON[c.level]} ${c.name}: `;
    li.append(head, document.createTextNode(c.detail));
    if (c.hint) {
      const h = document.createElement("div");
      h.className = "hint";
      h.textContent = c.hint;
      li.append(h);
    }
    ul.append(li);
  }
  $("#verdict").textContent = r.j.blocking
    ? "Hay algo que impide terminar. Siga la indicación en rojo y pulse «Repetir prueba»."
    : (r.j.checks.some((c) => c.level === 1) ? "Puede terminar; revise los avisos en ámbar cuando pueda." : "Todo funciona.");
  $("#finish").disabled = r.j.blocking;
  $("#finish").textContent = configured ? "Listo" : "Terminar";
}

$("#retest").addEventListener("click", selftest);

$("#go-wifi").addEventListener("click", (ev) => { ev.preventDefault(); show("wifi"); });

// F9: factory reset, only with the word typed
$("#go-reset").addEventListener("click", (ev) => { ev.preventDefault(); show("reset"); });
$("#confirm").addEventListener("input", () => {
  $("#doreset").disabled = $("#confirm").value.trim().toUpperCase() !== "BORRAR";
});
$("#doreset").addEventListener("click", async () => {
  $("#doreset").disabled = true;
  try {
    const r = await api("api/reset", { confirm: $("#confirm").value.trim() });
    if (r.status === 200 && r.j && r.j.ok) { $("#reset-link").hidden = true; $("#settings-links").hidden = true; $("#back").hidden = true; show("resetdone"); return; }
    $("#er").textContent = (r.j && r.j.error) || "No se pudo borrar. Intente de nuevo.";
  } catch (e) {
    $("#er").textContent = "Sin conexión con el equipo.";
  }
  $("#doreset").disabled = false;
});
$("#savekey").addEventListener("click", async () => {
  const k = $("#key").value, k2 = $("#key2").value;
  if (k.length < 8) { $("#ew").textContent = "La clave debe tener al menos 8 caracteres."; return; }
  if (k !== k2) { $("#ew").textContent = "Las dos claves no coinciden."; return; }
  $("#savekey").disabled = true;
  try {
    const r = await api("api/wifi/key", { key: k, key2: k2 });
    if (r.status === 200 && r.j && r.j.ok) { $("#key").value = ""; $("#key2").value = ""; show("wifidone"); return; }
    $("#ew").textContent = (r.j && r.j.error) || "No se pudo cambiar la clave.";
  } catch (e) {
    $("#ew").textContent = "Sin conexión con el equipo.";
  } finally {
    $("#savekey").disabled = false;
  }
});
$("#finish").addEventListener("click", async () => {
  $("#finish").disabled = true;
  const r = await api("api/setup/finish", { confirm: "1" });
  if (r.j && r.j.finished) { show("done"); return; }
  if (configured && r.j && !r.j.blocking) { location.href = "./"; return; }
  await selftest();
});

load();
