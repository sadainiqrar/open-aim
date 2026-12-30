// net-ping-v1: simulated ping in milliseconds, saved by ping-setting.js. The engine reads it as rules.netPing.
"use strict";
const KEY = "aim-net-ping-v1";
const MAX = 150;
function readPing(storage) {
  const ms = Math.round(Number(storage?.[KEY]));
  return Number.isFinite(ms) ? Math.min(MAX, Math.max(0, ms)) : 0;
}
module.exports = { KEY, MAX, readPing };
