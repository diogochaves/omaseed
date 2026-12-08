# omaseed in the bar (`chaves.omaseed`)

An Omarchy bar widget for [omaseed](https://github.com/diogochaves/omaseed), the native
qBittorrent, Transmission and Deluge client for Omarchy. omaseed's mark is the activity readout: the lower arrow
lights while something downloads, the upper one while something uploads, and the square
says how the link is. A click opens a popup with the speeds, an hour of upload, adding
torrents, your share, the torrents you keep alive, what is downloading and what finished.

The widget is a mirror. It reads the status file omaseed writes and asks omaseed to act
over D-Bus. It never talks to the torrent server and holds no credential. When omaseed is not
running it says so and offers to start it.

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
popup has the tray menu's rows (pause or resume, add, settings, the servers, quit).

## In the bar

| The mark | Means |
|---|---|
| lower arrow lit (blue) | downloading |
| upper arrow lit (green) | uploading |
| square outlined in yellow | alternative speed limits on |
| square in the urgent colour | torrents in error |
| square outlined in the urgent colour | the server is unreachable |
| the whole mark faint | omaseed is not running |

Blue, green and yellow are the current theme's, as omaseed uses them; the rest of the
widget follows the shell's colours.

| Click | Does |
|---|---|
| left | the popup |
| middle | alternative speed limits (option) |
| right | open omaseed (option) |

Scrolling does nothing, on purpose.

## The popup

Under the head, the speed mode: ↓ and ↑, then **Normal · Turtle · Burst** with each one's
limits, the one in force lit, and a line saying when it ends and who chose it (the schedule or
you). A click, or `1` `2` `3`, picks one; Burst starts at once for the server's length, and
while it runs, **30 min · 1 h · until I stop it** move its end. `A` still flips the last pick.

Under it, the launcher's rows, in its words: **Pause Torrents** (or **Resume Torrents · N
held** while a pause is held), **Add Torrent**, **Search Torrents** and **Settings**
(omaseed's). Add Torrent says what is ready (today's `.torrent` files in ~/Downloads, a magnet
on the clipboard) and opens omaseed's add window with them; `ctrl+v` anywhere in the popup
opens it with what you paste.

The head has the server line and open omaseed. With two servers or more the server line ends
in ▾ and opens the servers; a pick switches omaseed, and the popup stays open with the new
server's figures. At the foot: **widget settings** and **quit omaseed**.

Sections fold by their header or `space`, and stay the way you leave them.

| Key | Does |
|---|---|
| `1` `2` `3` | Normal, Turtle, Burst |
| `A` | flip the last pick |
| `p` | Pause Torrents, or Resume Torrents while a pause is held |
| `a` / `ctrl+v` | Add Torrent: the add window with what is ready, or what you paste |
| `/` | Search Torrents |
| `,` | omaseed's Settings |
| `shift ,` | the widget's settings |
| `↵` | run the row, pick the speed, open the folder (Lately), show the torrent (other rows), fold (headers) |
| `o` | open omaseed |
| `j` `k` | move |
| `space` | fold the section |
| `z` | fold or unfold every section |
| `s` | show the torrent in omaseed |
| `r` | retry, while the server is unreachable |
| `ctrl+s` | the servers, with two or more (the server line's ▾) |
| `tab` | the next bar widget |
| `esc` | close |

`omarchy-shell chaves.omaseed toggle` opens it from a key binding.

## Settings

**widget settings** at the popup's foot (or `shift ,`) opens the widget's own settings page: show the mark, show
the speed and which, the colours, hide while nothing moves, what middle and right click do,
how few seeds counts as "keeping alive", how many rows Lately has, and what wakes
omarchy-console's rail. Each change is saved
at once in the widget's entry in `~/.config/omarchy/shell.json`, and the bar follows. The
page's last row opens omaseed's own Settings; omaseed's Settings › Appearance › Widget
has a **customize** button that opens this page (`omarchy-shell chaves.omaseed settings`).

From a terminal, the same settings: `omarchy bar set chaves.omaseed showSpeed true --json`.

## Options

Set in the shell's widget settings.

| Option | Default | |
|---|---|---|
| `showMark` | on | the mark as the readout |
| `showSpeed` | off | the speeds beside the mark, or under it in a vertical bar |
| `speedMetric` | both | down · up · both |
| `markColor` | directions | directions (blue in, green out) · single (the accent) |
| `hideWhenIdle` | off | leave the bar while nothing moves; an unreachable server still shows |
| `rareSeeds` | 2 | what "keeping alive" counts as few seeds (1–5) |
| `recentCount` | 3 | rows in Lately (0–5, 0 hides it) |
| `middleClick` | altSpeed | altSpeed · openApp · none |
| `rightClick` | openApp | openApp · altSpeed · none |
| `wakeOnDownload` | on | omarchy-console's rail: awake while anything receives data |
| `wakeOnUpload` | off | omarchy-console's rail: awake while anything sends data |
| `wakeOnError` | off | omarchy-console's rail: awake as a failure ("N errored") while torrents are in error |

Mark and speed can both be on, never both off: with both off the mark shows.

## omarchy-console's rail

The widget speaks omarchy-console's widget convention (`consoleAwake`, `consoleState`,
`consoleReason`, `consoleValue`): a rail with omaseed in `right.wake` moves it to its running
zone while it is awake. The three `wakeOn…` options choose what counts; qBittorrent
unreachable always wakes it as a failure, and a failure (errors) wins over a download. Stock
Omarchy's bar reads none of this.

## How it works

`STATUS.md` is the contract with the app: the file, its schema and its rules. The widget
watches `$XDG_RUNTIME_DIR/omaseed/status.json` (no polling), and treats a missing file, one
older than 30 s, or another schema version as "not running". It draws omaseed's menu from
the file's `menu` as it comes, and acts through `io.github.diogochaves.omaseed.Status`
(`Invoke` for a row, `SwitchServer` for a server) and raises the app through
`org.freedesktop.Application`. It touches `$XDG_RUNTIME_DIR/omaseed/widget.alive` every
30 s so omaseed knows it is there.

## License

MIT, like omaseed.
