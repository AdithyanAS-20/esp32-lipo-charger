#pragma once
#include <Arduino.h>

static const char DASHBOARD_HTML[] PROGMEM = R"rawhtml(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32 Charger Log</title>
<style>
  :root { --bg:#0d1117; --surface:#161b22; --border:#30363d; --green:#3fb950; --yellow:#d29922; --red:#f85149; --text:#c9d1d9; --dim:#6e7681; --accent:#58a6ff; --font:'Courier New',Courier,monospace; }
  * { box-sizing:border-box; margin:0; padding:0; }
  body { background:var(--bg); color:var(--text); font-family:var(--font); font-size:13px; height:100vh; display:flex; flex-direction:column; }
  header { background:var(--surface); border-bottom:1px solid var(--border); padding:10px 16px; display:flex; align-items:center; gap:12px; flex-shrink:0; }
  header h1 { font-size:14px; font-weight:bold; color:var(--accent); letter-spacing:0.05em; }
  #status-dot { width:9px; height:9px; border-radius:50%; background:var(--dim); flex-shrink:0; transition:background 0.3s; }
  #status-dot.live { background:var(--green); box-shadow:0 0 6px var(--green); }
  #status-dot.error { background:var(--red); box-shadow:0 0 6px var(--red); }
  #status-text { color:var(--dim); font-size:12px; }
  .spacer { flex:1; }
  #auto-label { color:var(--dim); font-size:12px; }
  #auto-scroll-btn { background:none; border:1px solid var(--border); color:var(--text); font-family:var(--font); font-size:12px; padding:3px 10px; cursor:pointer; border-radius:4px; }
  #auto-scroll-btn.on { border-color:var(--accent); color:var(--accent); }
  #clear-btn { background:none; border:1px solid var(--border); color:var(--dim); font-family:var(--font); font-size:12px; padding:3px 10px; cursor:pointer; border-radius:4px; }
  #log-container { flex:1; overflow-y:auto; padding:10px 14px; }
  .line { white-space:pre-wrap; word-break:break-all; line-height:1.6; padding:1px 0; }
  .line.emergency { color:var(--red); font-weight:bold; }
  .line.warning { color:var(--yellow); }
  .line.ok { color:var(--green); }
  .line.live { color:var(--accent); }
  .line.sep { color:var(--border); }
  footer { background:var(--surface); border-top:1px solid var(--border); padding:5px 16px; color:var(--dim); font-size:11px; display:flex; gap:20px; flex-shrink:0; }
</style>
</head>
<body>
<header>
  <div id="status-dot"></div>
  <h1>ESP32 · LiPo Charger Log</h1>
  <span id="status-text">connecting…</span>
  <div class="spacer"></div>
  <span id="auto-label">auto-scroll</span>
  <button id="auto-scroll-btn" class="on" onclick="toggleAutoScroll()">ON</button>
  <button id="clear-btn" onclick="clearLocal()">clear</button>
</header>
<div id="log-container"></div>
<footer><span id="line-count">0 lines</span><span id="last-update">—</span><span>poll: 2 s</span></footer>
<script>
  let autoScroll = true, prevText = "", localClear = false;
  const container = document.getElementById('log-container');
  const dot = document.getElementById('status-dot');
  const statusText = document.getElementById('status-text');
  const lineCount = document.getElementById('line-count');
  const lastUpdate = document.getElementById('last-update');
  const autoBtn = document.getElementById('auto-scroll-btn');

  function classify(line) {
    const u = line.toUpperCase();
    if (u.includes('EMERGENCY') || u.includes('FATAL') || u.includes('FAULT')) return 'emergency';
    if (u.includes('WARNING') || u.includes('ERROR') || u.includes('SAFETY')) return 'warning';
    if (u.includes('[LIVE]')) return 'live';
    if (u.includes('OK') || u.includes('CONFIRMED') || u.includes('STARTED') || u.includes('CONNECTED')) return 'ok';
    if (u.startsWith('===') || u.startsWith('---')) return 'sep';
    return '';
  }
  function renderLines(text) {
    if (localClear || text === prevText) return;
    prevText = text;
    container.innerHTML = '';
    const lines = text.split('\n').filter(l => l.length > 0);
    lines.forEach(l => {
      const div = document.createElement('div');
      div.className = 'line ' + classify(l);
      div.textContent = l;
      container.appendChild(div);
    });
    lineCount.textContent = lines.length + ' lines';
    if (autoScroll) container.scrollTop = container.scrollHeight;
  }
  async function fetchLogs() {
    try {
      const r = await fetch('/logs');
      if (!r.ok) throw new Error('HTTP ' + r.status);
      const text = await r.text();
      dot.className = 'live'; statusText.textContent = 'live';
      lastUpdate.textContent = 'updated ' + new Date().toLocaleTimeString();
      renderLines(text);
    } catch(e) { dot.className = 'error'; statusText.textContent = 'unreachable'; }
  }
  function toggleAutoScroll() {
    autoScroll = !autoScroll;
    autoBtn.textContent = autoScroll ? 'ON' : 'OFF';
    autoBtn.className = autoScroll ? 'on' : '';
    if (autoScroll) container.scrollTop = container.scrollHeight;
  }
  function clearLocal() {
    localClear = true; container.innerHTML = ''; prevText = '';
    lineCount.textContent = '0 lines';
    setTimeout(() => { localClear = false; }, 100);
  }
  fetchLogs(); setInterval(fetchLogs, 2000);
</script>
</body>
</html>
)rawhtml";
