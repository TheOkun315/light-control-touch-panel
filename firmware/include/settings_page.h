// The panel's own settings page, served at its Wi-Fi address (program version 6). It asks for the same PIN as
// HouseLights' web remote, which HouseLights gave the panel with the Wi-Fi settings.
// In Spanish when the phone's language is Spanish (version 37), like HouseLights' phone remote; the words are swapped
// in the browser, so the panel serves one page.
#pragma once

static const char SETTINGS_PAGE[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>HouseLights panel</title>
<style>
  :root { --bg: #111317; --panel: #1d2026; --raised: #292e36; --line: #3c424c; --text: #f2f1ed; --muted: #aeb5bf;
          --accent: #ffb84d; --bad: #ff7777; }
  * { box-sizing: border-box; }
  body { margin: 0; background: var(--bg); color: var(--text); font: 16px/1.4 -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; }
  main { max-width: 480px; margin: 0 auto; padding: 28px 16px 48px; display: grid; gap: 16px; }
  header { padding: 0 2px 8px; }
  h1 { font-size: 24px; margin: 0 0 4px; letter-spacing: -.02em; }
  h2 { font-size: 16px; margin: 0 0 12px; }
  p { margin: 0; color: var(--muted); }
  button, input { font: inherit; color: inherit; border-radius: 9px; border: 1px solid var(--line); min-height: 44px; }
  /* Dark boxes: Safari draws a text box white by default, which hid the light text on an iPad. */
  input { width: 100%; background: #12151a; padding: 10px 12px; }
  button { background: var(--raised); padding: 11px 12px; cursor: pointer; }
  select { width: 100%; min-height: 44px; padding: 10px 12px; font: inherit; color: inherit; background: var(--raised); border: 1px solid var(--line); border-radius: 9px; }
  button.on, #open { background: var(--accent); border-color: var(--accent); color: #211709; font-weight: 700; }
  button:focus-visible, input:focus-visible, select:focus-visible { outline: 2px solid var(--accent); outline-offset: 2px; }
  .pair { display: grid; grid-template-columns: 1fr 1fr; gap: 8px; }
  #pin { text-align: center; letter-spacing: 8px; font-size: 24px; }
  .card { display: grid; gap: 12px; padding: 18px; background: var(--panel); border: 1px solid var(--line); border-radius: 14px; }
  .stack { display: grid; gap: 10px; }
  .subhead { margin: 8px 0 0; font-weight: 600; }
  .hint { font-size: 14px; }
  .error { color: var(--bad); font-size: 14px; }
  .error:empty { display: none; }
  #info { gap: 4px; font-size: 13px; opacity: .75; }
  #info h2 { font-size: 13px; margin: 0 0 4px; }
  #infoLines { display: grid; gap: 4px; }
  [hidden] { display: none !important; }
</style></head>
<body><main>
  <header><h1>HouseLights panel</h1><p id="panelName">Panel settings</p></header>
  <form id="lock" class="card" onsubmit="event.preventDefault(); load(document.getElementById('pin').value)">
    <h2>Unlock settings</h2>
    <p>Enter the PIN of HouseLights' web remote.</p>
    <input id="pin" type="password" inputmode="numeric" autocomplete="off" aria-label="PIN">
    <p class="error" id="error" role="alert"></p>
    <button id="open">Open</button>
  </form>
  <div id="settings" class="stack" hidden>
    <section class="card"><h2>Name and description</h2>
      <form class="stack" onsubmit="event.preventDefault(); change('name=' + encodeURIComponent(document.getElementById('name').value) + '&about=' + encodeURIComponent(document.getElementById('about').value), 'nameError')">
        <input id="name" maxlength="24" placeholder="Name, such as Booth left" aria-label="Panel name">
        <input id="about" maxlength="60" placeholder="Description, such as By the stage door" aria-label="Panel description">
        <p class="error" id="nameError" role="alert"></p>
        <button>Save name</button>
      </form></section>
    <section class="card"><h2>Screen</h2><p class="subhead">Orientation</p>
      <div class="pair"><button data-set="upright=0">Landscape</button><button data-set="upright=1">Portrait</button></div>
      <p class="hint">Portrait stands the panel up with its right edge at the bottom, for a wall.</p>
      <p class="subhead">Turn around</p><div class="pair"><button data-set="turned=0">Normal</button><button data-set="turned=1">Upside down</button></div>
      <p class="error" id="screenError" role="alert"></p></section>
    <section class="card"><h2>Lock after</h2>
      <select id="minutes" aria-label="Lock after">
        <option value="0">Never by itself</option><option value="1">1 minute</option><option value="2">2 minutes</option>
        <option value="5">5 minutes</option><option value="10">10 minutes</option><option value="15">15 minutes</option>
        <option value="30">30 minutes</option><option value="60">1 hour</option>
      </select><p class="error" id="minutesError" role="alert"></p></section>
    <section class="card"><h2>PIN lock: <b id="lockState"></b></h2>
      <p>To set or turn off the PIN lock, use HouseLights (Remote, Touch panels) or the panel's own Settings (swipe up).</p>
      <p class="hint">Locked, the panel shows a dimmed clock. Without a PIN lock, a touch brings the buttons back and they wait 2 seconds before taking a tap.</p>
    </section>
    <section id="wifiBox" class="card" hidden><h2>Wi-Fi</h2>
      <p id="wifiHelp"></p>
      <form id="wifiForm" class="stack">
        <button type="button" id="scan">Find networks</button>
        <select id="networks" aria-label="Nearby networks" hidden></select>
        <input id="network" maxlength="32" placeholder="Network name" aria-label="Network name" required>
        <input id="password" type="password" maxlength="63" placeholder="Wi-Fi password" aria-label="Wi-Fi password" autocomplete="new-password">
        <button>Save Wi-Fi</button>
      </form>
      <p id="wifiResult" aria-live="polite"></p>
    </section>
  </div>
  <section id="info" class="card" hidden><h2>Panel info</h2><div id="infoLines"></div></section>
</main>
<script>
  // Spanish, when the phone is in Spanish (version 37). Keys are the English exactly as it appears.
  const ES = {
    "HouseLights panel": "Panel de HouseLights", "Panel settings": "Ajustes del panel", "Unlock settings": "Abrir los ajustes",
    "Enter the PIN of HouseLights' web remote.": "Escribe el PIN del control web de HouseLights.", "Open": "Abrir",
    "Name and description": "Nombre y descripción", "Name, such as Booth left": "Nombre, como Cabina izquierda",
    "Description, such as By the stage door": "Descripción, como Junto a la puerta del escenario",
    "Panel name": "Nombre del panel", "Panel description": "Descripción del panel", "Save name": "Guardar nombre",
    "Screen": "Pantalla", "Orientation": "Orientación", "Landscape": "Horizontal", "Portrait": "Vertical",
    "Portrait stands the panel up with its right edge at the bottom, for a wall.": "Vertical pone el panel de pie, con su borde derecho abajo, para una pared.",
    "Turn around": "Girar", "Normal": "Normal", "Upside down": "Al revés", "Lock after": "Bloquear después de",
    "Never by itself": "Nunca solo", "1 minute": "1 minuto", "2 minutes": "2 minutos", "5 minutes": "5 minutos",
    "10 minutes": "10 minutos", "15 minutes": "15 minutos", "30 minutes": "30 minutos", "1 hour": "1 hora",
    "PIN lock:": "Bloqueo con PIN:", "on": "activado", "off": "desactivado",
    "To set or turn off the PIN lock, use HouseLights (Remote, Touch panels) or the panel's own Settings (swipe up).": "Para poner o quitar el bloqueo con PIN, usa HouseLights (Remotos, Paneles táctiles) o los Ajustes del propio panel (desliza hacia arriba).",
    "Locked, the panel shows a dimmed clock. Without a PIN lock, a touch brings the buttons back and they wait 2 seconds before taking a tap.": "Bloqueado, el panel muestra un reloj tenue. Sin bloqueo con PIN, un toque hace volver los botones, que esperan 2 segundos antes de aceptar un toque.",
    "Wi-Fi": "Wi-Fi", "Find networks": "Buscar redes", "Nearby networks": "Redes cercanas", "Network name": "Nombre de la red",
    "Wi-Fi password": "Contraseña del Wi-Fi", "Save Wi-Fi": "Guardar Wi-Fi", "Panel info": "Información del panel",
    "The panel could not join its network, so it opened this one. Choose the network it should join now. The Mac's address and the PIN stay as they are.": "El panel no pudo conectarse a su red, así que abrió esta. Elige la red a la que debe conectarse ahora. La dirección de la Mac y el PIN no cambian.",
    "No networks found. Type the name instead.": "No se encontraron redes. Escribe el nombre.", "Saving...": "Guardando...",
    "Program version": "Versión del programa", "built": "hecho el",
    "Too many wrong PINs. Try again in a minute.": "Demasiados PIN incorrectos. Intenta de nuevo en un minuto.",
    "Choose a PIN for the web remote in HouseLights, then set up the panel's Wi-Fi again.": "Elige un PIN para el control web en HouseLights y luego vuelve a configurar el Wi-Fi del panel.",
    "Wrong PIN": "PIN incorrecto",
    "Plug this panel into HouseLights by USB once; after that HouseLights can change this over Wi-Fi": "Conecta este panel a HouseLights por USB una vez; después HouseLights puede cambiar esto por Wi-Fi",
    "Only HouseLights can change that: use Remote, Touch panels, or the panel's own Settings": "Solo HouseLights puede cambiar eso: usa Remotos, Paneles táctiles, o los Ajustes del propio panel",
    "Finding networks works on the panel's own setup network only": "Buscar redes solo funciona en la red de configuración del propio panel",
    "Finding networks timed out. Try again.": "La búsqueda de redes tardó demasiado. Intenta de nuevo.",
    "Could not find networks. Try again.": "No se pudieron buscar redes. Intenta de nuevo.",
    "Network and password are required": "Faltan la red y la contraseña",
    "Use a network of up to 32 bytes and a password of 8 to 63 characters": "Usa una red de hasta 32 bytes y una contraseña de 8 a 63 caracteres",
    "Could not save Wi-Fi settings; the old ones are kept": "No se pudo guardar el Wi-Fi; se mantiene el anterior",
    "Saved. The panel is joining the new network.": "Guardado. El panel se está conectando a la nueva red.",
    "Not here": "No existe",
  };
  const spanish = (navigator.language || "").toLowerCase().startsWith("es");
  const t = (text) => (spanish && ES[text]) || text;
  if (spanish) {
    document.documentElement.lang = "es";
    const walk = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
    for (let node; (node = walk.nextNode());) {
      const text = node.nodeValue.trim();
      if (ES[text]) node.nodeValue = node.nodeValue.replace(text, ES[text]);
    }
    for (const el of document.querySelectorAll("[placeholder], [aria-label]"))
      for (const name of ["placeholder", "aria-label"]) if (el.hasAttribute(name)) el.setAttribute(name, t(el.getAttribute(name)));
    document.title = t(document.title);
  }
  let pin = sessionStorage.getItem("pin") || "";
  let rescue = false;
  const $ = (id) => document.getElementById(id);
  async function ask(method, body) {
    const r = await fetch("/settings", { method, headers: { "X-PIN": pin, "Content-Type": "application/x-www-form-urlencoded" }, body });
    if (!r.ok) throw new Error(t(await r.text()));
    return r.json();
  }
  function show(s) {
    rescue = !!s.rescue;
    // Only on the panel's own setup network: on the church network, a new network is set from HouseLights.
    $("wifiBox").hidden = !rescue;
    $("wifiHelp").textContent = t("The panel could not join its network, so it opened this one. Choose the network it should join now. The Mac's address and the PIN stay as they are.");
    $("lock").hidden = true, $("settings").hidden = false, $("info").hidden = false, $("error").textContent = "";
    $("panelName").textContent = s.name || t("Panel settings");
    for (const b of document.querySelectorAll("[data-set]")) {
      const [key, value] = b.dataset.set.split("=");
      const selected = String(+s[key]) === value;
      b.classList.toggle("on", selected);
      b.setAttribute("aria-pressed", String(selected));
    }
    if (document.activeElement !== $("name") && document.activeElement !== $("about")) $("name").value = s.name || "", $("about").value = s.about || "";
    document.title = spanish ? "Ajustes de " + (s.name || "panel") : (s.name || "Panel") + " settings";
    $("minutes").value = String(s.lockMinutes);
    $("lockState").textContent = t(s.pinLock ? "on" : "off");
    $("infoLines").replaceChildren(...[s.connection, s.wifi, t("Program version") + " " + s.version + (s.built ? ", " + t("built") + " " + s.built : "") + ", " + s.board, s.id && "ID " + s.id].filter(Boolean).map((t) => {
      const p = document.createElement("p"); p.textContent = t; return p;
    }));
  }
  async function load(entered) {
    if (entered !== undefined) pin = entered;
    try { show(await ask("GET")); sessionStorage.setItem("pin", pin); }
    catch (e) { $("lock").hidden = false; if (entered !== undefined || pin) $("error").textContent = e.message; }
  }
  async function change(body, errorId) {
    $(errorId).textContent = "";
    try { show(await ask("POST", body)); }
    catch (e) { $(errorId).textContent = e.message; }
  }
  $("scan").onclick = async () => {
    $("wifiResult").classList.remove("error");
    try {
      const r = await fetch("/wifi/scan", {headers: {"X-PIN": pin}});
      if (!r.ok) throw new Error(t(await r.text()));
      const names = await r.json();
      $("networks").replaceChildren(...names.map(name => { const o = document.createElement("option"); o.value = o.textContent = name; return o; }));
      $("networks").hidden = !names.length;
      if (names.length) $("network").value = names[0];
      else $("wifiResult").textContent = t("No networks found. Type the name instead.");
    } catch (e) { $("wifiResult").classList.add("error"); $("wifiResult").textContent = e.message; }
  };
  $("networks").onchange = () => $("network").value = $("networks").value;
  $("wifiForm").onsubmit = async (event) => {
    event.preventDefault(); $("wifiResult").classList.remove("error"); $("wifiResult").textContent = t("Saving...");
    try {
      const headers = {"X-PIN": pin, "Content-Type": "application/x-www-form-urlencoded"};
      const body = new URLSearchParams({network: $("network").value, password: $("password").value});
      const r = await fetch("/wifi", {method: "POST", headers, body});
      if (!r.ok) throw new Error(t(await r.text()));
      $("password").value = "";
      $("wifiResult").textContent = t(await r.text());
    } catch (e) { $("wifiResult").classList.add("error"); $("wifiResult").textContent = e.message; }
  };
  for (const b of document.querySelectorAll("[data-set]")) b.onclick = () => change(b.dataset.set, "screenError");
  $("minutes").onchange = () => change("lockMinutes=" + $("minutes").value, "minutesError");
  if (pin) load();
</script>
</body></html>
)HTML";
