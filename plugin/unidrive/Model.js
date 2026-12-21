.pragma library

var MAX_TEXT_LEN = 240
var MAX_EVENTS = 20
var MAX_PROFILES = 16

function clampText(value, maxLen) {
  var s = String(value === undefined || value === null ? "" : value)
  var limit = maxLen || MAX_TEXT_LEN
  return s.length > limit ? s.slice(0, limit - 1) + "…" : s
}

// Neutralize HTML/markup characters before passing dynamic strings into shared
// components (such as tooltips) whose internal Text format is AutoText.
function sanitizeMarkup(value) {
  return clampText(value, 180)
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
}

function defaultStatus() {
  return {
    state: "idle",
    paused: false,
    nas: { host: "nas.local", mount: "/mnt/nas", reachable: false, mounted: false },
    active: { running: false, profile: "", phase: "", currentFile: "", direction: "", percent: 0, itemsDone: 0, itemsTotal: 0, rateText: "", etaText: "" },
    lastRunAt: "",
    nextRunAt: "",
    lastError: "",
    profiles: [],
    recentEvents: []
  }
}

function parseStatus(rawText) {
  var base = defaultStatus()
  if (!rawText || !String(rawText).trim()) return base
  try {
    var obj = JSON.parse(String(rawText))
    if (!obj || typeof obj !== "object") return base
    var validStates = { idle: true, syncing: true, offline: true, paused: true, warning: true, error: true }
    base.state = validStates[obj.state] ? obj.state : "idle"
    base.paused = Boolean(obj.paused)
    if (obj.nas && typeof obj.nas === "object") {
      base.nas = {
        host: clampText(obj.nas.host || "nas.local", 64),
        mount: clampText(obj.nas.mount || "/mnt/nas", 128),
        reachable: Boolean(obj.nas.reachable),
        mounted: Boolean(obj.nas.mounted)
      }
    }
    if (obj.active && typeof obj.active === "object") {
      base.active = {
        running: Boolean(obj.active.running),
        profile: clampText(obj.active.profile || "", 48),
        phase: clampText(obj.active.phase || "", 32),
        currentFile: clampText(obj.active.currentFile || "", 200),
        direction: clampText(obj.active.direction || "", 16),
        percent: Math.max(0, Math.min(100, Number(obj.active.percent) || 0)),
        itemsDone: Math.max(0, Number(obj.active.itemsDone) || 0),
        itemsTotal: Math.max(0, Number(obj.active.itemsTotal) || 0),
        rateText: clampText(obj.active.rateText || "", 32),
        etaText: clampText(obj.active.etaText || "", 32)
      }
    }
    base.lastRunAt = clampText(obj.lastRunAt || "", 40)
    base.nextRunAt = clampText(obj.nextRunAt || "", 40)
    base.lastError = clampText(obj.lastError || "", 200)

    if (Array.isArray(obj.profiles)) {
      var profs = []
      for (var i = 0; i < Math.min(obj.profiles.length, MAX_PROFILES); i++) {
        var p = obj.profiles[i]
        if (!p || typeof p !== "object") continue
        profs.push({
          name: clampText(p.name || "", 48),
          localRoot: clampText(p.localRoot || "", 256),
          remoteRoot: clampText(p.remoteRoot || "", 256),
          enabled: p.enabled !== false,
          state: clampText(p.state || "idle", 24),
          lastSyncAt: clampText(p.lastSyncAt || "", 40),
          lastError: clampText(p.lastError || "", 160)
        })
      }
      base.profiles = profs
    }

    if (Array.isArray(obj.recentEvents)) {
      var evs = []
      for (var j = 0; j < Math.min(obj.recentEvents.length, MAX_EVENTS); j++) {
        var e = obj.recentEvents[j]
        if (!e || typeof e !== "object") continue
        evs.push({
          ts: clampText(e.ts || "", 40),
          profile: clampText(e.profile || "", 48),
          action: clampText(e.action || "", 24),
          path: clampText(e.path || "", 240),
          message: clampText(e.message || "", 160)
        })
      }
      base.recentEvents = evs
    }
    return base
  } catch (err) {
    return base
  }
}

function fileName(relPath) {
  var s = String(relPath || "")
  var idx = s.lastIndexOf("/")
  return idx >= 0 ? s.slice(idx + 1) : s
}

function folderLabel(relPath) {
  var s = String(relPath || "")
  var idx = s.lastIndexOf("/")
  return idx > 0 ? s.slice(0, idx) : ""
}

function targetFolder(profiles, profileName, relPath) {
  var root = ""
  for (var i = 0; i < profiles.length; i++) {
    if (profiles[i].name === profileName) {
      root = profiles[i].localRoot
      break
    }
  }
  if (!root) return ""
  var dir = folderLabel(relPath)
  return dir ? (root + "/" + dir) : root
}

function primaryFolder(profiles, fallbackHome) {
  if (profiles && profiles.length > 0 && profiles[0].localRoot)
    return profiles[0].localRoot
  return fallbackHome || "/"
}

function actionGlyph(action) {
  if (action === "upload") return "↑"
  if (action === "download") return "↓"
  if (action === "delete") return "×"
  if (action === "failed" || action === "conflict") return "!"
  return "·"
}

function formatRelative(iso, nowMs, tFn, tnFn, formatNumberFn) {
  if (!iso) return tFn("meta.never")
  var parsed = Date.parse(iso)
  if (isNaN(parsed)) return clampText(iso, 24)
  var diffSec = Math.floor((nowMs - parsed) / 1000)
  if (diffSec < 0) {
    var d = new Date(parsed)
    var hh = String(d.getHours()).padStart(2, "0")
    var mm = String(d.getMinutes()).padStart(2, "0")
    return hh + ":" + mm
  }
  if (diffSec < 60) return tFn("time.justNow")
  var mins = Math.floor(diffSec / 60)
  if (mins < 60) return tnFn("time.minutesAgo", mins).arg(formatNumberFn(mins, 0))
  var hrs = Math.floor(mins / 60)
  if (hrs < 24) return tnFn("time.hoursAgo", hrs).arg(formatNumberFn(hrs, 0))
  var days = Math.floor(hrs / 24)
  return tnFn("time.daysAgo", days).arg(formatNumberFn(days, 0))
}
