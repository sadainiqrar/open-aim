// Settings › General › Mouse: "Simulated ping" (net-ping-v1), saved as localStorage "aim-net-ping-v1".
// native-round.js puts it in the drill's rules for the next round. Same row look as scope-zoom-setting.js.
(() => {
  if (window.__aimPingSetting) return;
  window.__aimPingSetting = true;
  const KEY = "aim-net-ping-v1";
  const read = () => { try { const v = Number(localStorage.getItem(KEY)); return Number.isFinite(v) ? Math.min(150, Math.max(0, v)) : 0; } catch { return 0; } };

  function sync() {
    for (const anchor of document.querySelectorAll('[data-setting="adsMode"]')) {
      let row = anchor.parentElement?.querySelector(".aim-ping-row");
      if (!row) {
        const scope = [...anchor.attributes].filter((a) => a.name.startsWith("data-v-")).map((a) => a.name);
        row = document.createElement("div");
        row.className = "hall-field aim-ping-row";
        row.dataset.setting = "netPing";
        row.innerHTML = '<span class="hall-field-text"><b>Simulated ping</b><small>Everything you react to arrives this late, like an online match. Applies from the next round, in the native engine. Scores are not sent to leaderboards.</small></span>'
          + '<label style="display:flex;align-items:center;gap:12px"><input type="range" min="0" max="150" step="5" aria-label="Simulated ping"><output style="min-width:56px;text-align:right"></output></label>';
        row.querySelector("input").oninput = (event) => {
          try { localStorage.setItem(KEY, event.target.value); } catch {}
          sync();
        };
        for (const el of [row, ...row.querySelectorAll("*")]) for (const a of scope) el.setAttribute(a, "");
        anchor.parentElement.append(row);
      }
      const ping = read(), input = row.querySelector("input"), text = ping ? `${ping} ms` : "Off";
      if (Number(input.value) !== ping) input.value = String(ping);
      if (row.querySelector("output").textContent !== text) row.querySelector("output").textContent = text;
    }
  }
  let queued = false;
  const later = () => { if (queued) return; queued = true; requestAnimationFrame(() => { queued = false; sync(); }); };
  if (window.__aimWatchPage) window.__aimWatchPage(later, { childList: true, subtree: true });
  document.addEventListener("click", () => setTimeout(sync, 30), true);
  sync();
})();
