.pragma library

.import "Format.js" as Format

// What the widget reads off the status file (plugin/STATUS.md, schema v3):
// whether there is an app at all, which state the bar and the popup draw, and
// the words and calls of its blocks and rows. Pure
// functions over the parsed file, so tests/plugin/tst_Status.qml can hold them
// to the contract without a shell.

var SCHEMA = 3
var STALE_SECONDS = 30

// The parsed file, or null when it is not JSON or not an object.
function parse(text) {
  try {
    var value = JSON.parse(String(text || ""))
    return value && typeof value === "object" && !Array.isArray(value) ? value : null
  } catch (e) {
    return null
  }
}

// A file the widget may mirror: schema 3 (Q12: anything else reads as "not
// running"; C67 WT10), stamped within the last 30 s of `now` (unix seconds). A crashed
// app therefore goes quiet within half a minute.
function live(status, now) {
  if (!status || status.v !== SCHEMA) return false
  var t = Number(status.t)
  return isFinite(t) && now - t <= STALE_SECONDS
}

function obj(value) {
  return value && typeof value === "object" && !Array.isArray(value) ? value : {}
}

// An array, or a list that came through a C++ property (a sequence, not an Array): as an
// Array either way.
function list(value) {
  if (Array.isArray(value)) return value
  if (value && typeof value === "object" && typeof value.length === "number") return Array.prototype.slice.call(value)
  return []
}

function num(value) {
  return typeof value === "number" && isFinite(value) ? value : 0
}

// One word for what the widget draws:
//   "notRunning"   no live file
//   "unreachable"  the app cannot reach its server
//   "needsYou"     torrents need you (C24 H2's question: in error, or a problem or failure
//                  the log found; DECISIONS C67 WT8 widens docs/20 §2's error to it)
//   "moving"       something downloads or uploads
//   "idle"         connected, nothing moving
function state(status, now) {
  if (!live(status, now)) return "notRunning"
  if (obj(status.server).reachable === false) return "unreachable"
  if (needsYouCount(status) > 0) return "needsYou"
  return moving(status) ? "moving" : "idle"
}

// How many torrents need you (`needsYou.count`), 0 for none.
function needsYouCount(status) {
  return Math.max(0, Math.floor(num(obj(status && status.needsYou).count)))
}

// "1 needs you", "2 need you".
function needsYouWords(count) {
  return count + (count === 1 ? " needs you" : " need you")
}

// An agent's ask is open in omaseed's window (C45 V17, C67 WT7).
function askOpen(status) {
  return obj(status && status.ask).open === true
}

function moving(status) {
  var speed = obj(status && status.speed)
  return num(speed.dl) > 0 || num(speed.up) > 0
}

function altOn(status) {
  return obj(status && status.alt).on === true
}

// docs/31 D12: which way the alternative set goes, as the app works it out: "burst" (faster
// than the normal limits), "turtle" (slower), or "alt" (mixed, the same, not known, or an
// app from before alt.kind, which then reads as today's yellow alt-speed).
function altKind(status) {
  var kind = obj(status && status.alt).kind
  return kind === "burst" || kind === "turtle" ? kind : "alt"
}

// When the schedule ends the current state ("07:00", "Mon 07:00"), "" for none.
function altUntil(status) {
  var until = obj(status && status.alt).until
  return typeof until === "string" ? until : ""
}

// The alternative set in words: "Burst", "Turtle", or today's words (the bar's description,
// #80).
function altButtonName(status) {
  var kind = altKind(status)
  if (kind === "burst") return "Burst"
  if (kind === "turtle") return "Turtle"
  return "Alternative speed limits"
}

// The mark as the bar readout (contract §2, DECISIONS C67 WT8): which arrows are lit, what
// the square says and the count at its corner.
//   down, up   lit while that direction moves
//   square     "plain" | "alt" (outline, alt-speed colour) | "burst" (outline, green,
//              docs/31 W1) | "needsYou" (urgent) | "unreachable" (urgent outline)
//   badge      the corner's count: "?" while an agent asks, else how many need you ("2",
//              "99+"), "" for nothing; the widget's `showBadge` decides whether it is drawn
//   ask        the badge is the ask's "?" (drawn in the accent, a count in urgent)
//   dim        the app is not running: the whole mark at 45 %
function markState(status, now) {
  var s = state(status, now)
  if (s === "notRunning") return { down: false, up: false, square: "plain", badge: "", ask: false, dim: true }
  var speed = obj(status.speed)
  var reachable = s !== "unreachable"
  var count = needsYouCount(status)
  var ask = askOpen(status)
  return {
    down: reachable && num(speed.dl) > 0,
    up: reachable && num(speed.up) > 0,
    square: s === "unreachable" ? "unreachable" : (s === "needsYou" ? "needsYou"
      : (altOn(status) ? (altKind(status) === "burst" ? "burst" : "alt") : "plain")),
    badge: ask ? "?" : (count > 99 ? "99+" : (count > 0 ? String(count) : "")),
    ask: ask,
    dim: false
  }
}

// The console convention (omarchy-console DESIGN.md §6: consoleAwake, consoleState,
// consoleReason, consoleValue), read by its rail to move a widget into its running zone.
// What wakes it is the user's (docs/27 D14-D16, the "omarchy-console's rail" settings):
// downloads (on by default: there is something to wait for), what needs you and an agent's
// ask (on by default, DECISIONS C67 WT11: each wants a person), uploads (off by default: a
// library that seeds all day would never leave the running zone). An unreachable server
// always wakes it, and a failure wins over a download; an ask wins over what needs you, as
// an agent is waiting on it. "Downloads" and "uploads" mean data moving now (speed above
// 0), not a torrent's state. The value is both speeds, awake or not; nothing while the app
// is not running.
function consoleReading(status, now, options) {
  var o = options || barOptions({})
  var s = state(status, now)
  if (s === "notRunning") return { awake: false, state: "", reason: "", value: "" }
  var speed = obj(status.speed)
  var value = "↓ " + Format.barValue(num(speed.dl)) + " ↑ " + Format.barValue(num(speed.up))
  if (s === "unreachable") return { awake: true, state: "failed", reason: "qBittorrent unreachable", value: "" }
  if (o.wakeOnNeedsYou && askOpen(status))
    return { awake: true, state: "failed", reason: "an agent asks", value: value }
  var count = needsYouCount(status)
  if (o.wakeOnNeedsYou && count > 0)
    return { awake: true, state: "failed", reason: needsYouWords(count), value: value }
  if ((o.wakeOnDownload && num(speed.dl) > 0) || (o.wakeOnUpload && num(speed.up) > 0))
    return { awake: true, state: "running", reason: "", value: value }
  return { awake: false, state: "", reason: "", value: value }
}

// `hideWhenIdle`: the widget leaves the bar while nothing moves. An unreachable server is
// news and stays; so do turtle or burst in force, anything that needs you and an agent's ask
// (DECISIONS C67 WT11).
function hiddenWhenIdle(status, now) {
  var s = state(status, now)
  if (s === "notRunning") return true
  if (s !== "idle") return false
  return speedMode(status) === "off" && !askOpen(status)
}

// The bar options with the one rule the shell's form cannot express: mark and
// speed may both be on, never both off. Both off reads as the mark alone.
// A switch's value as `omarchy bar set` may have stored it: true, or "true" when it was
// set without --json. null when it is not set at all.
function flag(value) {
  if (value === true || value === "true") return true
  if (value === false || value === "false") return false
  return null
}

function barOptions(settings) {
  var s = settings || {}
  var showMark = flag(s.showMark) !== false
  var showSpeed = flag(s.showSpeed) === true
  if (!showMark && !showSpeed) showMark = true
  var metric = ["down", "up", "both"].indexOf(s.speedMetric) >= 0 ? s.speedMetric : "both"
  return {
    showMark: showMark,
    showSpeed: showSpeed,
    speedMetric: metric,
    markColor: s.markColor === "single" ? "single" : "directions",
    hideWhenIdle: flag(s.hideWhenIdle) === true,
    showBadge: flag(s.showBadge) !== false,
    // C67 WT11: `recentCount` (Lately's rows) is read as `landedCount` until one is saved.
    landedCount: clampInt(s.landedCount !== undefined && s.landedCount !== null ? s.landedCount : s.recentCount, 0, 5, 3),
    middleClick: ["altSpeed", "openApp", "none"].indexOf(s.middleClick) >= 0 ? s.middleClick : "altSpeed",
    rightClick: ["openApp", "altSpeed", "none"].indexOf(s.rightClick) >= 0 ? s.rightClick : "openApp",
    wakeOnDownload: flag(s.wakeOnDownload) !== false,
    wakeOnUpload: flag(s.wakeOnUpload) === true,
    // C67 WT11: on unless switched off; a saved `wakeOnError` is read as it.
    wakeOnNeedsYou: (flag(s.wakeOnNeedsYou) !== null ? flag(s.wakeOnNeedsYou) : flag(s.wakeOnError)) !== false
  }
}

function clampInt(value, lo, hi, fallback) {
  var n = Number(value)
  if (value === undefined || value === null || value === "" || !isFinite(n)) return fallback
  return Math.max(lo, Math.min(hi, Math.round(n)))
}

// ------------------------------------------------------------------ settings page

// The widget's own settings page (docs/21, docs/27, DECISIONS C67 WT11): the manifest's
// twelve, in four groups. A row
// is a switch ("bool"), a pick of a few values ("enum") or a small number ("int"). `needs`
// names the switch a row only means something with.
function settingRows() {
  return [
    { key: "showMark", group: "In the bar", title: "Show the mark", type: "bool",
      detail: "lights its lower arm while downloading, the upper one while uploading" },
    { key: "showSpeed", group: "In the bar", title: "Show the speed", type: "bool",
      detail: "beside the mark, under it in a vertical bar" },
    { key: "speedMetric", group: "In the bar", title: "Speed shows", type: "enum", needs: "showSpeed",
      detail: "", options: [["down", "↓ down"], ["up", "↑ up"], ["both", "both"]] },
    { key: "markColor", group: "In the bar", title: "Colours", type: "enum",
      detail: "the theme's blue and green, or its accent for both",
      options: [["directions", "blue and green"], ["single", "one"]] },
    { key: "hideWhenIdle", group: "In the bar", title: "Hide while nothing moves", type: "bool",
      detail: "back when something moves; turtle or burst, anything that needs you, an agent's ask and an unreachable server still show" },
    { key: "showBadge", group: "In the bar", title: "Count at the mark's corner", type: "bool",
      detail: "how many need you; ? while an agent asks" },
    { key: "middleClick", group: "Clicks on the mark", title: "Middle click", type: "enum",
      detail: "", options: [["altSpeed", "alt-speed"], ["openApp", "omaseed"], ["none", "nothing"]] },
    { key: "rightClick", group: "Clicks on the mark", title: "Right click", type: "enum",
      detail: "", options: [["openApp", "omaseed"], ["altSpeed", "alt-speed"], ["none", "nothing"]] },
    { key: "landedCount", group: "In the popup", title: "Rows in landed today", type: "int", min: 0, max: 5,
      detail: "today's finished downloads; 0 hides the group" },
    { key: "wakeOnDownload", group: "omarchy-console's rail", title: "Downloads wake it", type: "bool",
      detail: "while anything receives data" },
    { key: "wakeOnUpload", group: "omarchy-console's rail", title: "Uploads wake it", type: "bool",
      detail: "while anything sends data; a library that always seeds stays up" },
    { key: "wakeOnNeedsYou", group: "omarchy-console's rail", title: "Needs you wakes it", type: "bool",
      detail: "as a failure, \"2 need you\", and \"an agent asks\" while an ask waits" }
  ]
}

// A dim line under a group's rows, "" for none. The rail's group says who reads it (stock
// Omarchy doesn't, and the widget can't tell which host it is in) and what always wakes it.
function settingGroupNote(group) {
  if (group === "omarchy-console's rail")
    return "Only omarchy-console's rail reads these. qBittorrent unreachable always wakes it, as a failure."
  return ""
}

// Mark and speed: one of them stays on (docs/21 S2). True for the one that is the last on.
function settingLocked(row, cfg) {
  var o = obj(cfg)
  if (!row || row.type !== "bool") return false
  if (row.key === "showMark") return o.showMark === true && o.showSpeed !== true
  if (row.key === "showSpeed") return o.showSpeed === true && o.showMark !== true
  return false
}

// A row that means nothing as things are (the speed's direction with the speed off).
function settingInactive(row, cfg) {
  return !!(row && row.needs && obj(cfg)[row.needs] !== true)
}

// The line under a row's name: why it cannot change, or what it does.
function settingDetail(row, cfg) {
  if (settingLocked(row, cfg))
    return "one of mark and speed stays on: switch the " + (row.key === "showMark" ? "speed" : "mark") + " on first"
  if (settingInactive(row, cfg)) return "with the speed on"
  return row ? String(row.detail || "") : ""
}

// The row's value after a step: a switch flips, a pick or a number moves by `dir` (a
// pick wraps, a number stops at its ends). null when nothing changes.
function settingStep(row, cfg, dir) {
  var o = obj(cfg)
  if (!row || settingLocked(row, o) || settingInactive(row, o)) return null
  var current = o[row.key]
  if (row.type === "bool") return current !== true
  if (row.type === "enum") {
    var values = row.options.map(function(opt) { return opt[0] })
    var i = values.indexOf(current)
    var next = values[((i < 0 ? 0 : i) + (dir < 0 ? -1 : 1) + values.length) % values.length]
    return next === current ? null : next
  }
  if (row.type === "int") {
    var n = Math.max(row.min, Math.min(row.max, num(current) + (dir < 0 ? -1 : 1)))
    return n === current ? null : n
  }
  return null
}

// A value as the page's "saved" line says it: the chip's label, on / off, or the number.
function settingValueText(row, value) {
  if (!row) return String(value)
  if (row.type === "bool") return value === true ? "on" : "off"
  if (row.type === "enum") {
    for (var i = 0; i < row.options.length; i++) if (row.options[i][0] === value) return row.options[i][1]
  }
  return String(value)
}

// The widget's whole entry with one setting changed, as the shell's updateEntryInline
// wants it (it replaces the entry). Everything else the entry holds is kept.
function settingsWith(current, key, value) {
  var out = {}
  var c = obj(current)
  for (var k in c) if (k !== "id") out[k] = c[k]
  out[key] = value
  return out
}

// ------------------------------------------------------------------ tooltip

var CLICK_WORDS = { altSpeed: "alt-speed", openApp: "omaseed", none: "" }

// A click's words in the tooltip: the alt-speed click named by what it does now (DECISIONS
// C67 WT3: it flips the last pick), "normal" while turtle or burst is on, else "burst" or
// "turtle" (docs/31 W3); "alt-speed" when the app doesn't say. Widget Settings keeps
// "alt-speed" as the option's name.
function clickWord(action, status) {
  if (action === "altSpeed" && status) {
    if (speedMode(status) !== "off") return "normal"
    if (altKind(status) !== "alt") return altKind(status)
  }
  return CLICK_WORDS[action] || ""
}

// The mode in force and its end, for the tooltip's first line (board 74 §4): "turtle until
// 07:00, by the schedule", "burst until 00:40, by hand", "turtle, by hand"; "" for normal.
function modeWords(status) {
  var mode = speedMode(status)
  if (mode === "off") return ""
  var word = altKind(status) === "alt" && mode === "turtle" ? "alternative limits" : mode
  var until = altUntil(status)
  var byHand = obj(status && status.alt).byHand === true || mode === "burst"
  return word + (until !== "" ? " until " + until : "") + (byHand ? ", by hand" : (until !== "" ? ", by the schedule" : ""))
}

// Board 74 §4: the server, the mode and its end, the speeds; then the news (unreachable, the
// library's sentence, an agent's ask); the click map last.
function tooltip(status, now, options) {
  var lines = []
  var s = state(status, now)
  if (s === "notRunning") {
    lines.push("omaseed is not running")
  } else {
    var server = obj(status.server)
    var speed = obj(status.speed)
    var first = [String(server.name || "omaseed")]
    var mode = modeWords(status)
    if (mode !== "") first.push(mode)
    if (s !== "unreachable") first.push("↓ " + Format.speed(num(speed.dl)) + " · ↑ " + Format.speed(num(speed.up)))
    lines.push(first.join(" · "))
    if (s === "unreachable") lines.push(unreachableLine(server))
    else if (typeof status.sentence === "string" && status.sentence !== "") lines.push(status.sentence)
    if (askOpen(status)) lines.push(askWords(status))
  }
  var clicks = ["L: popup"]
  var o = options || barOptions({})
  var known = s === "notRunning" ? null : status
  if (clickWord(o.middleClick, known)) clicks.push("M: " + clickWord(o.middleClick, known))
  if (clickWord(o.rightClick, known)) clicks.push("R: " + clickWord(o.rightClick, known))
  lines.push(clicks.join(" · "))
  return lines.join("\n")
}

// The bar button's accessible description (#80): what the tooltip says, coarse, so a
// screen reader is not told it again as the speeds change. "home: downloading, uploading",
// "home: idle, burst on", "home: unreachable", "not running".
function barDescription(status, now) {
  var s = state(status, now)
  if (s === "notRunning") return "not running"
  var parts = []
  if (s === "unreachable") {
    parts.push("unreachable")
  } else {
    var speed = obj(status.speed)
    if (askOpen(status)) parts.push("an agent asks")
    if (s === "needsYou") parts.push(needsYouWords(needsYouCount(status)))
    if (num(speed.dl) > 0) parts.push("downloading")
    if (num(speed.up) > 0) parts.push("uploading")
    if (s === "idle") parts.push("idle")
    if (altOn(status)) parts.push(altButtonName(status).toLowerCase() + " on")
  }
  return String(obj(status.server).name || "omaseed") + ": " + parts.join(", ")
}

// A line the popup draws with arrows and dots, as a screen reader should hear it (#80):
// "burst · ↓ ∞ · ↑ ∞" → "burst, down unlimited, up unlimited".
function spoken(text) {
  return String(text || "")
    .replace(/\s*·\s*/g, ", ")
    .replace(/↓/g, "down")
    .replace(/↑/g, "up")
    .replace(/∞/g, "unlimited")
    .replace(/→\s*/g, "to ")
    .replace(/^,\s*|,\s*$/g, "")
    .trim()
}

function unreachableLine(server) {
  var parts = ["unreachable"]
  if (server.error) parts.push(String(server.error))
  if (num(server.retryIn) > 0) parts.push("retrying in " + num(server.retryIn) + " s")
  return parts.join(" · ")
}

// "alternative limits · ↓ 1 MB/s · ↑ 200 KB/s"; for a set that goes one way, its word and
// end: "burst · ↓ ∞ · ↑ ∞ · until 07:00" (docs/31 W2). `withUntil` false leaves the end off
// (the popup draws it dimmer, `altUntilText`).
function altLine(status, withUntil) {
  var alt = obj(status && status.alt)
  var limits = "↓ " + Format.limit(num(alt.dlLimit)) + " · ↑ " + Format.limit(num(alt.upLimit))
  var kind = altKind(status)
  if (kind === "alt") return "alternative limits · " + limits
  var line = kind + " · " + limits
  if (withUntil !== false && altUntilText(status) !== "") line += " " + altUntilText(status)
  return line
}

// "· until 07:00" for a burst or a turtle with an end, "" otherwise.
function altUntilText(status) {
  if (altKind(status) === "alt" || altUntil(status) === "") return ""
  return "· until " + altUntil(status)
}

// ------------------------------------------------------------------ the speed mode

// DECISIONS C67 WT1: the preset in force, "off", "turtle" or "burst", as `alt.pick` names it.
// An app from before `alt.pick` gives its on and kind: on and burst is burst, on otherwise
// turtle (the set at rest), off is off.
var SPEED_MODES = ["off", "turtle", "burst"]
var SPEED_MODE_NAMES = { off: "Normal", turtle: "Turtle", burst: "Burst" }

function speedMode(status) {
  var alt = obj(status && status.alt)
  if (SPEED_MODES.indexOf(alt.pick) >= 0) return alt.pick
  if (alt.on !== true) return "off"
  return altKind(status) === "burst" ? "burst" : "turtle"
}

// A preset's limits as the segment draws them: "↓ 2 MB/s ↑ 500 KB/s", ∞ for none. "" while
// the app writes no `alt.limits` (an app from before C67).
function presetLimits(status, mode) {
  var limits = obj(obj(status && status.alt).limits)
  if (!(mode in limits)) return ""
  var l = obj(limits[mode])
  return "↓ " + Format.limit(num(l.dl)) + " ↑ " + Format.limit(num(l.up))
}

// The same as the segment draws it since the amendment of 2026-12-08 (C67): ↓ on one line,
// ↑ on the next, always, so the three segments are one height. [] without `alt.limits`.
function presetLimitLines(status, mode) {
  var both = presetLimits(status, mode)
  if (both === "") return []
  var at = both.indexOf(" ↑ ")
  return [both.slice(0, at), both.slice(at + 1)]
}

// The server's burst length in minutes (Settings: 30, 60, 0 = until I stop it); 60 when the
// app writes none.
function burstMinutes(status) {
  var m = obj(status && status.alt).burstMinutes
  return typeof m === "number" && isFinite(m) && m >= 0 ? Math.floor(m) : 60
}

// The burst length chips (WT2): minutes and words, in the board's order.
var BURST_LENGTHS = [[30, "30 min"], [60, "1 h"], [0, "until I stop it"]]

// Which chip is lit while a burst runs: 0 when it runs until stopped (no end), else the
// length this popup last asked for (`asked`, -1 for none), else the server's length; -1 when
// none matches (not bursting).
function burstLengthLit(status, asked) {
  if (speedMode(status) !== "burst") return -1
  if (altUntil(status) === "") return 0
  var m = asked > 0 ? asked : burstMinutes(status)
  return m > 0 ? m : -1
}

// The line under the segments (board 74 §2, `endLine()`): when the mode ends and who chose
// it. A list of parts { text, tone }, tone "" (dim), "strong", "turtle" or "burst", so the
// popup can colour them; `endLineText` joins them.
function endLineParts(status) {
  var alt = obj(status && status.alt)
  var mode = speedMode(status)
  var until = altUntil(status)
  var byHand = alt.byHand === true
  var p = []
  function add(text, tone) { p.push({ text: text, tone: tone || "" }) }
  if (mode === "burst") {
    add("burst", "burst")
    add(" ")
    add(until !== "" ? "until " + until : "until you stop it", "strong")
    add(" · by hand · ")
    if (alt.then === "turtle") { add("then "); add("turtle", "turtle"); add(", as the schedule has it") }
    else add("then normal")
  } else if (mode === "turtle") {
    add("turtle", "turtle")
    if (until === "") { add(" · by hand · "); add("until you pick another", "strong") }
    else { add(" "); add("until " + until, "strong"); add(byHand ? " · by hand" : " · by the schedule") }
  } else if (until === "") {
    add("normal · no schedule")
  } else if (byHand) {
    add("normal "); add("until " + until, "strong"); add(" · by hand, against the schedule")
  } else {
    add("normal · the schedule turns "); add("turtle", "turtle"); add(" on at " + until)
  }
  return p
}

function endLineText(status) {
  return endLineParts(status).map(function(x) { return x.text }).join("")
}

// The line while the server doesn't answer: nothing can be picked (WT1).
var SPEED_DEAD_LINE = "the server isn't answering · nothing can be picked"

// "HOME · QBITTORRENT 5.2.3"
function serverLine(status) {
  return serverWords(status).toUpperCase()
}

// The server line as written, not as drawn: "home · qBittorrent 5.2.3" (in capitals a
// screen reader may spell it out, #80).
function serverWords(status) {
  var server = obj(status && status.server)
  var parts = [String(server.name || "omaseed")]
  if (server.version) parts.push("qBittorrent " + server.version)
  return parts.join(" · ")
}

// The server line's shorter forms, longest first, in capitals (DECISIONS C20, #127). Since
// the head has four buttons the whole line rarely fits: the engine's version gives way
// first, then the word "qBittorrent"; the name stays, and the popup keeps the state dot
// and ▾ beside it.
function serverLineForms(status) {
  var server = obj(status && status.server)
  var name = String(server.name || "omaseed").toUpperCase()
  if (!server.version) return [name]
  return [serverLine(status), name + " · QBITTORRENT", name]
}

// The first of `forms` whose drawn width (`widths`, the same order) fits in `room`; the
// last, the name alone, when none does: the popup elides that one.
function fittingForm(forms, widths, room) {
  var all = list(forms)
  if (all.length === 0) return ""
  for (var i = 0; i < all.length; i++)
    if (Number(list(widths)[i]) <= room) return all[i]
  return all[all.length - 1]
}

// ------------------------------------------------------------------ the shared menu

// docs/33 §11 (D24, DECISIONS C13): the app writes its servers and the menu the tray shows
// too (`servers`, `menu`, added within v2). An app that does not write them leaves both
// empty, and the popup is as it was: no ⋯, no ▾.

// Every server the app knows, in its Settings' order.
function servers(status) {
  return list(status && status.servers).filter(function(s) { return s && typeof s.id === "string" && s.id !== "" })
}

// D19: one server never offers to switch.
function canSwitch(status) {
  return servers(status).length >= 2
}

// The menu's rows as written, minus anything the widget cannot draw. `part` "servers" keeps
// the server rows only (the server line's ▾, W2); anything else is the whole menu (⋯, W1).
// Separators never lead, trail or come twice.
var MENU_KINDS = { action: true, check: true, radio: true, caption: true, separator: true }

function menuRows(status, part) {
  var rows = list(status && status.menu).filter(function(r) {
    return r && typeof r.id === "string" && MENU_KINDS[r.kind] === true
  })
  if (part === "servers")
    rows = rows.filter(function(r) { return r.kind === "radio" && r.id.indexOf("server:") === 0 })
  var out = []
  for (var i = 0; i < rows.length; i++) {
    var r = rows[i]
    if (r.kind === "separator" && (out.length === 0 || out[out.length - 1].kind === "separator")) continue
    out.push(r)
  }
  while (out.length > 0 && out[out.length - 1].kind === "separator") out.pop()
  return out
}

// The rows a cursor stops on: enabled actions, checks and radios.
function menuTargets(rows) {
  var out = []
  for (var i = 0; i < rows.length; i++) {
    var r = rows[i]
    if ((r.kind === "action" || r.kind === "check" || r.kind === "radio") && r.enabled !== false) out.push(i)
  }
  return out
}

// The popup's own key for a row, shown at its right: A alt-speed.
function menuKey(id) {
  if (id === "alt-speed") return "A"
  return ""
}

// What picking a row does: "switch" (a server: the popup stays and refills, W1), "stay"
// (alt-speed, pause and resume torrents: the menu closes, the popup stays), "close" (anything
// that brings the window up or quits: the popup closes too). stop-all and start-all are the
// rows an app before DECISIONS C36 M10 writes in pause's and resume's place.
function menuEffect(id) {
  var key = String(id || "")
  if (key.indexOf("server:") === 0) return "switch"
  if (key === "alt-speed" || key === "pause" || key === "resume" ||
      key === "stop-all" || key === "start-all") return "stay"
  return "close"
}

// The id a server row stands for, "" for any other row.
function menuServerId(id) {
  var key = String(id || "")
  return key.indexOf("server:") === 0 ? key.slice(7) : ""
}

// ------------------------------------------------------------------ add

// The sources in a piece of text, one per line: magnet links, http(s) links
// and .torrent files (a path or a file:// URI). Everything else is dropped.
// With `takeBareHash` (a paste, never the clipboard probe: a commit id looks
// the same), a line that is a bare info hash is the magnet it stands for (#148).
function addable(text, takeBareHash) {
  var out = []
  var lines = String(text || "").split(/[\r\n]+/)
  for (var i = 0; i < lines.length; i++) {
    var line = lines[i].trim()
    if (line === "") continue
    var hashMagnet = takeBareHash === true ? infoHashMagnet(line) : ""
    if (hashMagnet !== "") out.push(hashMagnet)
    else if (/^magnet:\?/i.test(line) || /^https?:\/\/\S+$/i.test(line)) out.push(line)
    else if (/^file:\/\/\S+\.torrent$/i.test(line)) out.push(decodeURIComponent(line.replace(/^file:\/\//i, "")))
    else if (/^\/.+\.torrent$/i.test(line)) out.push(line)
    if (out.length >= 20) break
  }
  return out
}

// #148: a bare info hash, the whole of `text`, as the magnet it stands for: 40
// hex or upper-case 32 base32 (v1), 64 hex (v2), the forms the app reads too.
// Base32 is upper case only, as clients print it. "" for anything else.
function infoHashMagnet(text) {
  var hash = String(text || "").trim()
  if (/^[0-9a-f]{64}$/i.test(hash)) return "magnet:?xt=urn:btmh:1220" + hash.toLowerCase()
  if (/^[0-9a-f]{40}$/i.test(hash)) return "magnet:?xt=urn:btih:" + hash.toLowerCase()
  if (/^[A-Z2-7]{32}$/.test(hash)) return "magnet:?xt=urn:btih:" + base32Hex(hash)
  return ""
}

// RFC 4648 base32 (upper case, no padding) as lowercase hex: 32 characters are
// exactly 20 bytes.
function base32Hex(text) {
  var alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"
  var hex = ""
  var buffer = 0
  var bits = 0
  for (var i = 0; i < text.length; i++) {
    buffer = ((buffer << 5) | alphabet.indexOf(text.charAt(i))) & 0xfff
    bits += 5
    if (bits >= 8) {
      bits -= 8
      var byte = (buffer >> bits) & 0xff
      hex += (byte < 16 ? "0" : "") + byte.toString(16)
    }
  }
  return hex
}

// The kind of a source: a magnet, a link, or a .torrent file.
function sourceKind(source) {
  if (/^magnet:/i.test(source)) return "magnet"
  if (/^https?:/i.test(source)) return "link"
  return "file"
}

// ------------------------------------------------------------------ the launcher's rows

// DECISIONS C67 WT4, board 74 `menuRows()`: the rows under the speed block, in the launcher's
// order and words (Trigger › Torrents): Pause Torrents (Resume Torrents while a pause is held,
// C36 M10), Add Torrent, Search Torrents, Settings. Each row:
//   id      "pause" · "resume" · "add" · "search" · "settings"
//   glyph   drawn at its left
//   label   the launcher's words
//   detail  at its right, before the key ("" for none)
//   ready   the detail is something waiting (Add's, in the accent)
//   key     the popup's key for it
//   live    false while it can't run (the server doesn't answer; pause on its way)

// Today's .torrent files in ~/Downloads that aren't on the server yet: their paths.
function readyDownloads(status) {
  var out = []
  var d = list(status && status.downloads)
  for (var i = 0; i < d.length; i++)
    if (d[i] && typeof d[i].path === "string" && d[i].path !== "" && d[i].inLibrary !== true) out.push(d[i].path)
  return out
}

// What Add hands the add window: the ready files, then what is on the clipboard.
function addReady(status, clipboard) {
  var out = readyDownloads(status)
  var clip = list(clipboard)
  for (var i = 0; i < clip.length; i++) if (out.indexOf(clip[i]) < 0) out.push(clip[i])
  return out
}

// Add's detail: "2 .torrent files from today", "a magnet on the clipboard", both with " · ".
function addDetail(status, clipboard) {
  var parts = []
  var files = readyDownloads(status).length
  if (files > 0) parts.push(files + (files === 1 ? " .torrent file" : " .torrent files") + " from today")
  var clip = list(clipboard)
  if (clip.length === 1) {
    var kind = sourceKind(clip[0])
    parts.push((kind === "magnet" ? "a magnet" : kind === "link" ? "a link" : "a .torrent file") + " on the clipboard")
  } else if (clip.length > 1) {
    var magnets = clip.every(function(s) { return sourceKind(s) === "magnet" })
    parts.push(clip.length + (magnets ? " magnets" : " links") + " on the clipboard")
  }
  return parts.join(" · ")
}

// How many torrents Pause Torrents holds (C36 M10); a missing field reads as 0.
function pausedCount(status) {
  return Math.max(0, Math.floor(num(obj(status && status.paused).count)))
}

// What Pause Torrents would stop: every torrent not stopped already.
function runningCount(status) {
  var c = obj(status && status.counts)
  return Math.max(0, num(c.all) - num(c.stopped))
}

// The app's own row says whether pause or resume can be picked now (`menu`, enabled false
// while one is on its way); an app that writes none leaves it to `reachable`.
function menuRowEnabled(status, id) {
  var rows = list(status && status.menu)
  for (var i = 0; i < rows.length; i++) if (rows[i] && rows[i].id === id) return rows[i].enabled !== false
  return true
}

function launcherRows(status, clipboard, reachable) {
  var held = pausedCount(status)
  var running = runningCount(status)
  var pause = held > 0
    ? { id: "resume", glyph: "▷", label: "Resume Torrents", detail: held + " held", ready: false, key: "p" }
    : { id: "pause", glyph: "‖", label: "Pause Torrents", detail: running > 0 ? "stops " + running + " running" : "",
        ready: false, key: "p" }
  pause.live = reachable === true && menuRowEnabled(status, pause.id)
  var add = addDetail(status, clipboard)
  return [
    pause,
    { id: "add", glyph: "＋", label: "Add Torrent", detail: add, ready: add !== "", key: "a", live: reachable === true },
    { id: "search", glyph: "⌕", label: "Search Torrents", detail: "", ready: false, key: "/", live: reachable === true },
    { id: "settings", glyph: "≡", label: "Settings", detail: "", ready: false, key: ",", live: true }
  ]
}

// The head's buttons at the right (C67, amended 2026-12-08), as the popup draws them: open
// omaseed (start it, while it doesn't run) on the main page, then the gear, which opens the
// widget's own settings and, on that page, is the way back. Each { id, icon, tooltip, name,
// description }: the tooltip says the key as the name's description does.
function headButtons(page, running) {
  var out = []
  if (page !== "settings")
    out.push(running === true
      ? { id: "open", icon: "mark", tooltip: "Open omaseed (o)", name: "Open omaseed", description: "shortcut o" }
      : { id: "open", icon: "mark", tooltip: "Start omaseed", name: "Start omaseed", description: "" })
  out.push(page === "settings"
    ? { id: "gear", icon: "gear", tooltip: "Back to the popup (esc)", name: "Back to the popup", description: "shortcut esc" }
    : { id: "gear", icon: "gear", tooltip: "Widget settings (shift+,)", name: "Widget settings", description: "shortcut shift+," })
  return out
}

// The key lines under the foot (the popup's hints), as [key, word] pairs: every key the popup
// answers on this page. C67, amended 2026-12-08: nothing in them follows the cursor, so they
// never re-wrap and the popup never jumps as the cursor moves. ↵ has one word for every stop
// (a head, a segment, a row, the ask, a torrent, quit), and `s` stays listed off a torrent.
// `p` { page, running, menuOpen, paused, needsYou, reachable, canSwitch }.
function popupKeys(p) {
  var o = obj(p)
  if (o.page === "settings")
    return [["j k", "move"], ["space ↵", "change"], ["h l", "step"], ["o", "omaseed settings"], ["?", "keys"], ["esc", "back"]]
  if (o.running !== true) return [["↵", "start"], ["?", "keys"], ["esc", "close"]]
  if (o.menuOpen === true) return [["j k", "move"], ["↵", "pick"], ["ctrl+s", "close"], ["?", "keys"], ["esc", "back"]]
  var out = [["1 2 3", "speeds"], ["p", o.paused === true ? "resume" : "pause"], ["a", "add"], ["/", "search"],
             ["o", "omaseed"], ["j k", "move"], ["↵", "press"], ["space", "fold"], ["z", "fold all"], ["s", "show"]]
  if (o.needsYou === true && o.reachable === true) out.push(["n", "needs you"])
  if (o.reachable !== true) out.push(["r", "retry"])
  if (o.canSwitch === true) out.push(["ctrl+s", "servers"])
  out.push(["?", "keys"])
  out.push(["esc", "close"])
  return out
}

// The popup's keys for the rows and the foot (board 74 §8), by the text a key typed:
// "row:<id>" for a row's key (`p` is pause or resume, whichever the row is), "widget-settings"
// for shift+, (the text "<" on most layouts, ";" on some; `shifted` says shift was held), ""
// for any other key.
function launcherKey(text, shifted, rows) {
  if (text === "<" || (shifted === true && (text === "," || text === ";"))) return "widget-settings"
  var r = list(rows)
  for (var i = 0; i < r.length; i++) if (r[i] && r[i].key === text) return "row:" + r[i].id
  return ""
}

// ------------------------------------------------------------------ below the rows

// DECISIONS C67 WT5–WT7, board 74 §3: needs you (only while any; up to 3 rows, then "and N
// more in omaseed ›"), arriving, landed today, each hidden while empty, one calm line when
// all are; the ask band at the top. Each row in the app's own words (RowWords), with:
//   key       the popup's cursor stop ("needs:<hash>", "arr:<hash>", "landed:<hash>"); ""
//             for a row ↵ does nothing on (a move, a recheck)
//   hash      for ShowTorrent (`s`)
//   glyph     "!" needs you, "↓" a download, "→" a move, "↻" a recheck, "✓" landed
//   progress  0..1, -1 for no bar

var NEEDS_YOU_ROWS = 3

// C67 WT9: the skin.json omaseed draws from, as it resolved it ("" for none: Omarchy's).
function skinPath(status) {
  var path = obj(status && status.skin).path
  return typeof path === "string" ? path : ""
}

function needsYouRows(status) {
  return list(obj(status && status.needsYou).rows).slice(0, NEEDS_YOU_ROWS).map(function(r) {
    var o = obj(r)
    var hash = String(o.hash || "")
    return { key: hash !== "" ? "needs:" + hash : "", hash: hash, glyph: "!", name: String(o.name || ""),
             meta: String(o.meta || ""), fact: String(o.fact || ""), caption: String(o.caption || ""),
             sentence: String(o.sentence || ""), progress: -1 }
  })
}

// How many need you past the rows shown: "and N more in omaseed ›" says them.
function needsYouMore(status) {
  return Math.max(0, needsYouCount(status) - needsYouRows(status).length)
}

function needsYouMoreText(status) {
  var n = needsYouMore(status)
  return n > 0 ? "and " + n + " more in omaseed ›" : ""
}

// The needs-you head's right side, the rail's words: "1 fix waits", "2 fixes wait".
function needsYouAside(status) {
  var n = needsYouCount(status)
  return n === 1 ? "1 fix waits" : n + " fixes wait"
}

var ARRIVING_GLYPHS = { download: "↓", move: "→", recheck: "↻" }

function arrivingRows(status) {
  return list(status && status.arriving).map(function(r) {
    var o = obj(r)
    var kind = String(o.kind || "")
    var hash = kind === "download" ? String(o.hash || "") : ""
    var p = typeof o.progress === "number" && isFinite(o.progress) && o.progress >= 0 ? Math.min(1, o.progress) : -1
    return { key: hash !== "" ? "arr:" + hash : "", hash: hash, kind: kind, glyph: ARRIVING_GLYPHS[kind] || "·",
             name: String(o.name || ""), meta: String(o.meta || ""), fact: String(o.fact || ""),
             caption: String(o.caption || ""), sentence: String(o.sentence || ""), progress: p }
  })
}

// "22:14", local time.
function clockTime(at) {
  var d = new Date(num(at) * 1000)
  function two(n) { return (n < 10 ? "0" : "") + n }
  return two(d.getHours()) + ":" + two(d.getMinutes())
}

// Today's landed rows, `count` of them (the widget's `landedCount`): at what time, and that ↵
// opens its folder ("in films · ↵ opens its folder" when its meta names a category).
function landedRows(status, count) {
  var n = Math.max(0, Math.floor(num(count)))
  return list(status && status.landed).slice(0, n).map(function(r) {
    var o = obj(r)
    var hash = String(o.hash || "")
    var meta = String(o.meta || "")
    var parts = meta.split(" · ")
    var where = parts.length > 1 && parts[0] !== "" ? "in " + parts[0] + " · " : ""
    return { key: hash !== "" ? "landed:" + hash : "", hash: hash, glyph: "✓", name: String(o.name || ""),
             meta: meta, fact: num(o.at) > 0 ? clockTime(o.at) : "", caption: "landed",
             sentence: where + "↵ opens its folder", progress: -1 }
  })
}

// The one line while needs you, arriving and landed today are all empty (or landed hidden):
// "nothing arriving · 2 landed today", "14 held by Pause Torrents · nothing arriving".
function calmLine(status) {
  var parts = []
  var held = pausedCount(status)
  if (held > 0) parts.push(held + " held by Pause Torrents")
  parts.push("nothing arriving")
  var landed = list(status && status.landed).length
  parts.push(landed > 0 ? landed + " landed today" : "nothing landed today")
  return parts.join(" · ")
}

// The ask band (C67 WT7): the ask window's own words, and how long it has waited.
function askWords(status) {
  var w = obj(status && status.ask).words
  return typeof w === "string" && w !== "" ? w : "an agent asks"
}

// "0:42", "12:05", "1:02:09" since the ask opened; "" when it doesn't say.
function askWait(status, now) {
  var since = num(obj(status && status.ask).since)
  if (since <= 0) return ""
  var s = Math.max(0, Math.floor(num(now) - since))
  function two(n) { return (n < 10 ? "0" : "") + n }
  var h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60), sec = s % 60
  return h > 0 ? h + ":" + two(m) + ":" + two(sec) : m + ":" + two(sec)
}

function askWaitLine(status, now) {
  var wait = askWait(status, now)
  return (wait !== "" ? "waiting " + wait + " · " : "") + "answered in the ask window"
}

// ------------------------------------------------------------------ folds

// DECISIONS C67, amended 2026-12-08: every block of the popup folds from its head and the
// widget remembers how each was left (folds.json beside its state, Service.qml), across
// openings and shell restarts. A folded block keeps its head and one dim line.
//   speed     the speed block (and the library's sentence under it), head "speeds"
//   torrents  the launcher's rows, head "torrents"
//   needs, arriving, landed   the groups, under their own heads
// A head's cursor stop is "fold:<id>". All open at first.
// The key lines under the foot fold the same way, under the foot's "keys" button and `?`
// (C67, amended 2026-12-08): `keys`, folded (hidden) at first, unlike the blocks.
var FOLD_IDS = ["speed", "torrents", "needs", "arriving", "landed"]
var KEYS_FOLD = "keys"
var FOLD_TITLES = { speed: "speeds", torrents: "torrents" }

// The folds as saved (folds.json's text parsed, or anything): one boolean per block, the
// missing ones open; the keys of the folds before C67 (share, alive, flight, lately) dropped.
function foldsFrom(saved) {
  var o = obj(saved)
  var out = {}
  for (var i = 0; i < FOLD_IDS.length; i++) out[FOLD_IDS[i]] = o[FOLD_IDS[i]] === true
  out[KEYS_FOLD] = o[KEYS_FOLD] !== false
  return out
}

function folded(folds, id) {
  return obj(folds)[id] === true
}

function foldKey(id) {
  return "fold:" + id
}

// The block a head's stop folds, "" for a stop that is not a head.
function foldOf(key) {
  return typeof key === "string" && key.indexOf("fold:") === 0 ? key.slice(5) : ""
}

function toggleFold(folds, id) {
  var next = foldsFrom(folds)
  if (FOLD_IDS.indexOf(id) >= 0 || id === KEYS_FOLD) next[id] = !next[id]
  return next
}

// `z`: fold every block in `ids` (the ones drawn), or open them all when all are folded.
function foldAll(folds, ids) {
  var next = foldsFrom(folds)
  var shown = list(ids).filter(function(id) { return FOLD_IDS.indexOf(id) >= 0 })
  var anyOpen = shown.some(function(id) { return !next[id] })
  for (var i = 0; i < shown.length; i++) next[shown[i]] = anyOpen
  return next
}

// The popup's cursor stops, in order: the ask band, the speed block's head then its stops
// while open, the rows' head then the rows while open, then the groups' (heads and rows, as
// Groups.qml gives them, already without a folded group's rows), then the foot's quit button
// while `quit` (omaseed runs). Each { key, section, block, hash }: section "fold" for a head,
// else "ask", "speed", "menu", "groups" or "foot".
function popupStops(parts) {
  var p = obj(parts)
  var folds = foldsFrom(p.folds)
  var out = []
  if (p.ask === true) out.push({ key: "ask", section: "ask", block: "", hash: "" })
  out.push({ key: foldKey("speed"), section: "fold", block: "speed", hash: "" })
  if (!folds.speed) list(p.speed).forEach(function(k) { out.push({ key: k, section: "speed", block: "speed", hash: "" }) })
  out.push({ key: foldKey("torrents"), section: "fold", block: "torrents", hash: "" })
  if (!folds.torrents) list(p.menu).forEach(function(k) { out.push({ key: k, section: "menu", block: "torrents", hash: "" }) })
  list(p.groups).forEach(function(g) {
    var o = obj(g)
    var head = foldOf(o.key)
    out.push({ key: String(o.key || ""), section: head !== "" ? "fold" : "groups", block: String(o.block || head),
               hash: String(o.hash || "") })
  })
  if (p.quit === true) out.push({ key: "quit", section: "foot", block: "", hash: "" })
  return out
}

// Where the cursor opens: the rows' opening stop (MenuRows.openingKey: Add Torrent) while
// the rows are open and it is a stop; otherwise the first head, never a row of another block.
function openingStop(stops, menuOpening, folds) {
  var s = list(stops)
  if (!folded(folds, "torrents") && menuOpening)
    for (var i = 0; i < s.length; i++) if (s[i].key === menuOpening) return menuOpening
  if (!folded(folds, "torrents")) return ""
  for (var j = 0; j < s.length; j++) if (s[j].section === "fold") return s[j].key
  return ""
}

// A folded speed block's line: the mode word, its end, then ↓ ↑ now. Parts { text, tone }
// as endLineParts has them ("turtle until 07:00 · ↓ 1.98 ↑ 0.49 MB/s").
function speedFoldParts(status, speed, reachable) {
  if (reachable === false) return [{ text: SPEED_DEAD_LINE, tone: "" }]
  var mode = speedMode(status)
  var until = altUntil(status)
  var word = mode === "off" ? "normal" : mode
  var p = [{ text: word, tone: mode === "off" ? "strong" : mode }]
  if (until !== "") p.push({ text: " until " + until, tone: "" })
  else if (mode === "burst") p.push({ text: " until you stop it", tone: "" })
  var sp = obj(speed)
  p.push({ text: " · " + Format.speedPair(num(sp.dl), num(sp.up)), tone: "" })
  return p
}

function speedFoldText(status, speed, reachable) {
  return speedFoldParts(status, speed, reachable).map(function(x) { return x.text }).join("")
}

// A folded rows block: each row's first word, "Pause · Add · Search · Settings" (Resume
// while a pause is held).
function menuFoldSummary(rows) {
  return list(rows).map(function(r) { return String(obj(r).label || "").split(" ")[0] })
    .filter(function(w) { return w !== "" }).join(" · ")
}

// A folded group: its count and its first row's name, "3 · Big Buck Bunny".
function groupFoldSummary(count, rows) {
  var first = list(rows).length > 0 ? String(obj(list(rows)[0]).name || "") : ""
  return Math.max(0, Math.floor(num(count))) + (first !== "" ? " · " + first : "")
}
