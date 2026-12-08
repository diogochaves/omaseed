import QtQuick

// omaseed's skin in the popup (board 74 §5, DECISIONS C67 WT9): the tokens a small popup
// needs, from the skin.json omaseed keeps beside the status file. omaseed writes that file
// resolved (a built-in's, a user skin's without what it dropped, Omarchy's for a broken one),
// so the widget reads it as it is: a key it doesn't know is ignored, and a token the file
// leaves out is Omarchy's, which is the popup as drawn without a skin. No file, or one that
// doesn't read as a skin, is Omarchy's too. Colours stay the theme's (C4): the skin's roles
// are not read here.
//
// Service.qml reads the file (`read(text)`, `clear()`); the popup's parts read the tokens.
// Each fallback is what that part drew before skins, so Omarchy's popup is unchanged.
QtObject {
  id: root

  // The file, parsed; {} for Omarchy's.
  property var tokens: ({})
  // The families this machine has (Qt.fontFamilies()); a family it lacks falls back.
  property var installedFonts: Qt.fontFamilies()

  readonly property string name: typeof tokens.skin === "string" && tokens.skin !== "" ? tokens.skin : "omarchy"

  // The file's text. Anything that isn't a JSON object with a numeric version reads as
  // Omarchy's: omaseed never writes one, so it is a file mid-write or someone else's.
  function read(text) {
    var parsed = null
    try { parsed = JSON.parse(String(text || "")) } catch (e) { parsed = null }
    tokens = parsed && typeof parsed === "object" && !Array.isArray(parsed) && typeof parsed.version === "number"
      ? parsed : ({})
  }

  function clear() { tokens = ({}) }

  // A token by group and key, the fallback when the file has none of the fallback's type.
  function token(group, key, fallback) {
    var values = tokens[group]
    if (!values || typeof values !== "object") return fallback
    var value = values[key]
    if (value === undefined || value === null) return fallback
    if (fallback !== undefined && fallback !== null && typeof value !== typeof fallback) return fallback
    return value
  }

  function value(key, fallback) {
    var v = tokens[key]
    return v === undefined || v === null || (fallback !== undefined && typeof v !== typeof fallback) ? fallback : v
  }

  // ---- type (the app's Theme: labelFamily, valueFamily, kanaFamily) ----------------------

  function family(role, fallback) {
    var f = token("font", role, "")
    if (f === "") return fallback
    for (var i = 0; i < installedFonts.length; i++)
      if (String(installedFonts[i]).toLowerCase() === f.toLowerCase()) return f
    return fallback
  }
  function labelFamily(fallback) { return family("label", fallback) }
  function valueFamily(fallback) { return family("value", fallback) }
  function kanaFamily(fallback) { return family("kana", fallback) }

  // A label's voice: the segments' and the launcher's words (board 74 `.mrow .lb`, `.seg .nm`).
  readonly property bool labelUpper: token("label", "controlCase", "none") === "upper"
  readonly property real labelTrack: token("label", "controlTrack", 0)
  readonly property int labelWeight: token("label", "controlWeight", Font.Normal)
  // A heading (the popup's title, `.ttl`).
  readonly property bool titleUpper: token("label", "titleCase", "none") === "upper"
  readonly property real titleTrack: token("label", "trackTitle", 0)
  readonly property int titleWeight: token("label", "titleWeight", Font.Bold)
  // A row's name (`.row .nm`).
  readonly property bool rowUpper: token("label", "rowCase", "none") === "upper"
  readonly property real nameTrack: token("label", "nameTrack", 0)
  readonly property int nameWeight: token("label", "nameWeight", Font.Normal)
  // A caption (a group's head `.gh`, a fact's caption `.fx .c`).
  readonly property bool captionUpper: token("label", "captionCase", "none") === "upper"
  function captionTrack(fallback) { return token("label", "captionTrack", fallback) }
  function captionWeight(fallback) { return token("label", "captionWeight", fallback) }

  // `text` in a voice's case.
  function cased(text, upper) { return upper ? String(text).toUpperCase() : String(text) }
  // Tracking in em as Qt's letter spacing in pixels.
  function track(em, pixelSize) { return Math.round(em * pixelSize * 10) / 10 }

  // ---- kana (`label.kana`, `labels`) -----------------------------------------------------

  readonly property bool kanaOn: token("label", "kana", false)
  // The skin's word for a label id (`needsYou`, `add`…), "" when it draws none or has none:
  // the widget invents no kana.
  function kana(id) {
    if (!kanaOn || !id) return ""
    var word = token("labels", id, "")
    return typeof word === "string" ? word : ""
  }

  // ---- form --------------------------------------------------------------------------------

  // The clipped corner (`cut.panel`, `cut.key`), 0 for none.
  readonly property int cutPanel: Math.max(0, Number(token("cut", "panel", 0)) || 0)
  readonly property int cutKey: Math.max(0, Number(token("cut", "key", 0)) || 0)
  // `radius`, -1 when the skin leaves it to the shell (Style.cornerRadius).
  readonly property int radius: typeof tokens.radius === "number" ? Math.max(0, tokens.radius) : -1
  function cornerRadius(shell) { return radius >= 0 ? radius : shell }

  // The cursor drawn as brackets at two corners (`select.cursorMark`).
  readonly property bool cursorMark: token("select", "cursorMark", false)
  // A fix as a filled tag (`label.fixTag`).
  readonly property bool fixTag: token("label", "fixTag", false)
  // A progress line as cells, never a bar (the Console Meter face, `faces.Meter`).
  readonly property bool meterDots: token("faces", "Meter", "omarchy") === "console"
  // Small counts padded to two digits (`numerals: "pad"`).
  readonly property bool padNumerals: value("numerals", "plain") === "pad"
  function numeral(count) {
    var n = Number(count)
    return padNumerals && n >= 0 && n < 10 && Math.floor(n) === n ? "0" + n : String(count)
  }
  // What needs you is edged in the alert (`line.needsEdge`).
  readonly property bool needsEdge: token("line", "needsEdge", false)
  // A group head's bar before its title (`density.libraryGroupHeadBar`, board 74 `.gh::before`).
  readonly property int headBar: Math.max(0, Number(token("density", "libraryGroupHeadBar", 0)) || 0)
  readonly property int headBarHeight: Math.max(0, Number(token("density", "libraryGroupHeadBarHeight", 11)) || 0)
}
