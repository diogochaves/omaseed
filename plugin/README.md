# omaseed in the bar (`chaves.omaseed`)

An Omarchy bar widget for [omaseed](https://github.com/diogochaves/omaseed), the native
qBittorrent, Transmission and Deluge client for Omarchy. omaseed's mark is the activity
readout: the lower arrow lights while something downloads, the upper one while something
uploads, and the square says the speed mode and the link. A count at its corner says how many
torrents need you. A click opens omaseed's menu under the mouse: Normal · Turtle · Burst, the
launcher's rows (pause, add, search, settings), then what needs you, what is arriving and what
landed today, and an agent's ask when one waits.

The widget is a mirror. It reads the status file omaseed writes and asks omaseed to act
over D-Bus. It never talks to the torrent server, holds no credential and never runs a fix or
answers an ask: those stay in omaseed's window. When omaseed is not running it says so and
offers to start it.

## Install

The widget comes with omaseed: the package installs it at `/usr/share/omaseed/plugin/`.
omaseed's first run offers to put it in the bar, and Settings › Appearance › In the bar
switches it on and off (widget, tray icon, both or none). From a terminal:

```
omaseed --install-bar-widget
```

Each of these links `~/.config/omarchy/plugins/chaves.omaseed` to the installed widget and
enables it (`omarchy plugin enable chaves.omaseed`). Because it is a link, upgrading omaseed
upgrades the widget with it, so the two always agree on the status file. `omarchy update`
restarts the shell after the packages, which is when the bar picks up the new widget; after a
bare `pacman -Syu`, run `omarchy restart shell` or log in again.

While the widget runs, omaseed hides its own tray icon (Settings › Appearance › In the bar:
widget). Remove the widget and the icon is back within 90 s. Nothing is lost either way: the
popup has the tray menu's rows (the speed mode, pause or resume, add, search, settings, the
servers, quit).

## In the bar

| The mark | Means |
|---|---|
| lower arrow lit (blue) | downloading |
| upper arrow lit (green) | uploading |
| square outlined in yellow | turtle (or alternative limits) in force |
| square outlined in green | burst in force |
| square in the urgent colour | something needs you |
| square outlined in the urgent colour | the server is unreachable |
| a count at the corner (urgent) | how many torrents need you (option `showBadge`) |
| `?` at the corner (accent) | an agent asks, in omaseed's ask window |
| the whole mark faint | omaseed is not running |

Blue, green and yellow are the current theme's, as omaseed uses them; the rest of the
widget follows the shell's colours. Nothing blinks, and the count never changes the widget's
size.

The tooltip says the server, the mode and when it ends ("turtle until 07:00, by the
schedule"), the speeds; then the library's sentence ("2 need you · 2 arriving · giving back
0.49 MB/s") and an agent's ask; the clicks last.

| Click | Does |
|---|---|
| left | the popup |
| middle | flip the last speed mode picked (option) |
| right | open omaseed (option) |

Scrolling does nothing, on purpose.

## The popup

From the top:

- **The head:** the mark, the server line, open omaseed and the gear beside it (the widget's
  settings; on that page it is the way back). With two servers or more the
  server line ends in ▾ and opens the servers; a pick switches omaseed, and the popup stays
  open with the new server's figures.
- **An agent's ask**, while one waits: its words as the ask window has them, how long it has
  waited, and **show the ask ↵**, which brings that window forward. The answer is given
  there, never here.
- **The speed mode** (head **SPEEDS**): ↓ and ↑, then **Normal · Turtle · Burst**, one height,
  each with its limits, ↓ on one line and ↑ on the next, the one
  in force lit, and a line saying when it ends and who chose it (the schedule or you). A
  click, or `1` `2` `3`, picks one; Burst starts at once for the server's length, and while it
  runs, **30 min · 1 h · until I stop it** move its end. `A` flips the last pick. Under it, the
  library's sentence.
- **The launcher's rows** (head **TORRENTS**), in its words: **Pause Torrents** (or **Resume Torrents · N held**
  while a pause is held), **Add Torrent**, **Search Torrents** and **Settings** (omaseed's).
  Add Torrent says what is ready (today's `.torrent` files in ~/Downloads, a magnet on the
  clipboard) and opens omaseed's add window with them; `ctrl+v` anywhere in the popup opens
  it with what you paste.
- **Needs you**, in red, only while anything does: up to three torrents with their cause, then
  **and N more in omaseed ›**, which raises omaseed on its needs-you group. ↵ on a torrent
  raises omaseed on it, where its details carry every fix.
- **Arriving:** the downloads, fastest first, with their bars; a move and the failures'
  rechecks as rows of their own.
- **Landed today:** up to three (the `landedCount` option); ↵ opens its folder.
- With nothing in any of the three, one calm line: "nothing arriving · 2 landed today".
- **The foot:** one row, **keys ?** at the left and the **quit omaseed** button at the right
  (while omaseed runs; the last `j` `k` stop, ↵ quits). **keys ?** (or `?` anywhere in the
  popup) shows or hides the key lines under it. They are hidden at first; while hidden,
  nothing of them is drawn. The widget remembers the choice in `folds.json` (`keys`). The key
  lines never change with the cursor, so the popup doesn't jump as it moves.

Every block folds from its head (▾ open, ▸ folded): a click, or `space` with the cursor on
the head; `z` folds them all, or opens them all when all are folded. A folded block keeps its
head and one dim line: the speed mode, its end and ↓ ↑ ("turtle until 07:00 · ↓ 1.98 ↑ 0.49
MB/s"); "Pause · Add · Search · Settings" (Resume while a pause is held); a group's count and
first name. A group with nothing in it stays hidden, folded or not. The widget remembers how
each was left, across openings and shell restarts, in `folds.json` beside its state
(`~/.local/state/omarchy/omaseed/`).

| Key | Does |
|---|---|
| `1` `2` `3` | Normal, Turtle, Burst |
| `A` | flip the last pick |
| `p` | Pause Torrents, or Resume Torrents while a pause is held |
| `a` / `ctrl+v` | Add Torrent: the add window with what is ready, or what you paste |
| `/` | Search Torrents |
| `,` | omaseed's Settings |
| `shift ,` | the widget's settings |
| `j` `k` | move through the ask, the heads, the segments, the rows, the groups and quit |
| `↵` | press what has the cursor: pick the mode, run the row, show the torrent, open a landed one's folder, bring the ask forward, fold a head, quit omaseed (the key lines say "↵ press" everywhere) |
| `space` | fold or unfold the block whose head has the cursor |
| `z` | fold all, or unfold all |
| `s` | show the torrent in omaseed |
| `n` | omaseed on its needs-you group, while anything needs you |
| `o` | open omaseed |
| `r` | retry, while the server is unreachable |
| `ctrl+s` | the servers, with two or more (the server line's ▾) |
| `tab` | the next bar widget |
| `?` | show or hide the key lines (hidden at first; remembered) |
| `esc` | close |

The cursor opens on Add Torrent, so ↵ right after opening never changes the speed mode or
stops anything; with the rows folded, it opens on the first head. `omarchy-shell chaves.omaseed toggle` opens the popup from a key binding.

## Settings

The gear in the popup's head (or `shift ,`) opens the widget's own settings page:
show the mark, show the speed and which, the colours, hide while nothing moves, the count at
the mark's corner, what middle and right click do, how many rows landed today has, and what
wakes omarchy-console's rail. Each change is saved at once in the widget's entry in
`~/.config/omarchy/shell.json`, and the bar follows. The page's last row opens omaseed's own
Settings; omaseed's Settings › Appearance › Widget has a **customize** button that opens this
page (`omarchy-shell chaves.omaseed settings`).

From a terminal, the same settings: `omarchy bar set chaves.omaseed showSpeed true --json`.

## Options

Set in the shell's widget settings.

| Option | Default | |
|---|---|---|
| `showMark` | on | the mark as the readout |
| `showSpeed` | off | the speeds beside the mark, or under it in a vertical bar |
| `speedMetric` | both | down · up · both |
| `markColor` | directions | directions (blue in, green out) · single (the accent) |
| `hideWhenIdle` | off | leave the bar while nothing moves; turtle or burst in force, anything that needs you, an agent's ask and an unreachable server still show |
| `showBadge` | on | the count at the mark's corner, and its `?` while an agent asks |
| `landedCount` | 3 | rows in landed today (0–5, 0 hides it); a saved `recentCount` is read as it |
| `middleClick` | altSpeed | altSpeed (flip the last pick) · openApp · none |
| `rightClick` | openApp | openApp · altSpeed · none |
| `wakeOnDownload` | on | omarchy-console's rail: awake while anything receives data |
| `wakeOnUpload` | off | omarchy-console's rail: awake while anything sends data |
| `wakeOnNeedsYou` | on | omarchy-console's rail: awake as a failure ("2 need you") while anything needs you, and ("an agent asks") while an ask waits; a saved `wakeOnError` is read as it |

Mark and speed can both be on, never both off: with both off the mark shows.

## omarchy-console's rail

The widget speaks omarchy-console's widget convention (`consoleAwake`, `consoleState`,
`consoleReason`, `consoleValue`): a rail with omaseed in `right.wake` moves it to its running
zone while it is awake. The three `wakeOn…` options choose what counts; qBittorrent
unreachable always wakes it as a failure, a failure wins over a download, and an agent's ask
wins over what needs you. Stock Omarchy's bar reads none of this.

## How it works

`STATUS.md` is the contract with the app: the file, its schema and its rules. The widget
watches `$XDG_RUNTIME_DIR/omaseed/status.json` (no polling), and treats a missing file, one
older than 30 s, or another schema version as "not running". Everything it draws below the
rows comes in the app's own words (the file's `sentence`, `needsYou`, `arriving`, `landed`,
`ask`), so the popup says a torrent as the window's rows display does. It acts through
`io.github.diogochaves.omaseed.Status` (`PickAltSpeed`, `PickAltSpeedFor`, `Invoke`,
`OpenAddSheet`, `ShowTorrent`, `OpenFolder`, `SwitchServer`) and raises the app through
`org.freedesktop.Application` (`Activate`, and `ActivateAction` with `settings`, `search`,
`retry`, `ask` and `needs-you`). It touches `$XDG_RUNTIME_DIR/omaseed/widget.alive` every
30 s so omaseed knows it is there.

## License

MIT, like omaseed.
