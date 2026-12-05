# Manual test: the window, judged by eye

Optional, and it never holds a release (DECISIONS C33): what it finds is an issue for the next
release that is ready.

The window's frame, library, details, sheets and menus, as a person judges them: does it read as
its board draws it, does it look right on light and dark themes, does it feel right under the
keys and the pointer, are the words the right ones. Every line asks only that. What the window
*does* (every row of a menu, every key, every order, every count) is checked by tests, walks and
the visual check on the same commit, and each line names where, so you don't check it again.
Run those first (`docs/TESTING.md`, "The order"); if one of them fails, stop here.

This page replaces sections 0–4 of the v0.5.0 pass ([v0.5.0.md](v0.5.0.md)), rewritten from
what that pass found about the page itself (#201 P1–P6): it restated mechanics the automated
layer checks, a step waited for a torrent a new box doesn't have, another checked a dismiss on a
torrent that can't be dismissed. Search, create, the held magnet, base size, fills and skins
keep their own sections there and in [skins.md](skins.md); moves are [moves.md](moves.md).

About 45 minutes, plus one more look per theme. Each section stands alone.

## Setup (about 10 minutes)

**host** is a terminal in this checkout; **box** is a terminal inside the box (**SUPER+RETURN**
there).

```sh
# host
scripts/dev/manual-box.sh          # a throwaway desktop, omaseed from this checkout, "public" (:8090) and "private" (:8091)
scripts/dev/move-library.sh        # 109 torrents in public under /home/sbx/library, /tmp/fast, and /tmp/locked/dest (read-only)
```

In the box: click into the window, **SUPER+ALT+ESC** (SUPER keys go to the box; again to give
them back), **SUPER+SPACE**, `omaseed`. First run finds public; the logins are in the box's
`~/qbittorrent-login.txt`. Then **,** › Servers, **a**: add private (`127.0.0.1:8091`). For
something that stays **arriving**: in **host** `scripts/dev/swarm.sh rate 256`, then **a** in
omaseed and add `distro-2026.09-x86_64.iso.torrent` from the add sheet's Downloads list
(`scripts/dev/swarm.sh rate 4096` puts the rate back at the end).

**Themes.** Walk the page once on the box's theme, then look at sections 1–3 again on one light
and one dark theme, in **box**: `omarchy-theme-set catppuccin-latte`, `omarchy-theme-set
tokyo-night`. **Narrow:** with omaseed focused, **SUPER+-** and **SUPER+=** take 100 px off or
give it back.

Each line: look, then tick it, or write what you saw instead.

## 1. The frame (board 46, board 51)

Mechanics: `tst_Rail.qml` (rows, drag, fold by itself, the tab, the foot, the tint, a server's
menu), `tst_TitleBar.qml` (the tools' order, the speeds, the filter's chips), `tst_StatusLine.qml`,
`tst_KeyWatch.qml` and `tst_Tooltip.qml`, `tst_AppMenu.qml` and `tst_Menu.qml`, `menu-walk.sh`
(the mark's menu, a server's menu from the rail), `servers-walk.sh` (switches with no red flash, a
new server counted); the visual check's `library`, `alt-keys`, `app-menu` and `servers-two`.

- [ ] **The rail.** Does it read top to bottom as one column (the mark, the views, the five
  questions, the places, the servers, the settings foot), or does any group look loose or
  crowded? Hover rows and fold headings: does each fill sit where you'd expect?
- [ ] **The title bar.** Library, then folders › games, then a question: does the sentence under
  each title say something worth reading, in words you would use? Do the tools (filter, display,
  + add) look like one set?
- [ ] **The status line.** Does it read as the server's state at a glance, and does the
  alternative speeds' chip look like a thing to click?
- [ ] **Keys on demand.** Hold **alt**: do the badges help you find a key, or clutter? Do they
  sit clear of the words they name?
- [ ] **The mark's menu** (**ctrl+.**): does it read as growing out of the mark, one shape?
- [ ] **The rail's width.** Drag its edge, let it fold, open it again; narrow the window until it
  folds by itself. Does it feel like a handle, and does the fold come at a moment that feels
  right, not too early, not too late?
- [ ] **Alternative speeds.** **A**, then the chip's choice of presets, burst picked: is it
  obvious that limits are on, and which set? Are "turtle" and "burst" clear words?
- [ ] **The filter.** **/**, type `cat:films set 0`: does the field feel roomy, and do the chips
  read as tokens, the plain words as words?
- [ ] **The ground and the tint.** **SUPER+BACKSPACE** (see-through and back), **,** ›
  Appearance's window ground and surface tint: does each look intended on both themes?
- [ ] **Tooltips.** Hover the mark, a long server name, the status line's server: are they
  readable over whatever is under them, and the right width for their words?

## 2. The library (board 46, board 51)

Mechanics: `tst_filtercounts` and `tst_filtermodel` (the questions, midnight, `is:`),
`tst_scopesentence` (waiting for a seed), `tst_rowwords`, `tst_librarydisplays` (rows, table,
space), `tst_Library.qml` (the keys in every display, the keys' column, a question replacing the
place, remembered displays), `swarm-walk.sh` (every state in the table and in rows); the visual
check's `rows`, `rows-needs-you`, `rows-picked`, `space`, `folder` and `library-resting`.

- [ ] **Rows.** The library on rows: do the group heads and their short lines read as answers to
  the questions? Does a row's caption ("ready in …", "landed …", "stopped") say the one thing you
  want to know about it?
- [ ] **Arriving with no seed.** In **host** `scripts/dev/swarm.sh break stall`, then
  `scripts/dev/swarm.sh fix`: does "waiting for a seed" read better than a time would?
- [ ] **Giving back** (P1). On a box set up today every finished torrent landed today, so giving
  back is empty. Look at it on a later day, or make omaseed's clock read just past a midnight:
  quit it (**ctrl+q**), and in **box**

  ```sh
  h=$(date -u +%-H); if [ "$h" -le 12 ]; then z="Etc/GMT+$h"; else z="Etc/GMT-$((24 - h))"; fi
  TZ="$z" omaseed
  ```

  What landed before that is giving back now. Do its ratio and "nobody is asking now" read as a
  torrent doing its share? Quit it and start omaseed from **SUPER+SPACE** again.
- [ ] **The table.** Does it still feel like the dense view for people who want columns?
- [ ] **Space.** Does the map tell you where the room goes at a glance? Are the small ones on the
  "under 1 %" line easy to find?
- [ ] **A question in place of the place** (P2, C32 F17). From folders › films, pick any question
  that has torrents (1–5). Does it feel natural that the question takes the whole library and
  films lets go, or would you expect the question to narrow films?
- [ ] **Where the keys are.** Details open, **l**, **h**, **h**: can you tell at a glance which
  column has the keys each time?
- [ ] **The display tool's sort.** Does a sort living in the display tool read as the place to
  look for it?
- [ ] **Narrow.** Details open, narrow step by step: do the names keep enough room to tell
  torrents apart? Does what gives way first feel like the right thing to lose?
- [ ] **Needs you.** On private, in **box** `chmod 000 ~/Downloads/private/"Sketchbook Scans
  (v1)"/"scan 01.raw"`, **:** `recheck` on it: does the row say what is wrong in words you
  would act on? Keep it for section 3.

## 3. Details as the story (board 46, board 50, board 51)

Mechanics: `tst_torrentstory` (the order, newest first), `tst_Details.qml`, `tst_Tabs.qml` (alt
badges, the keys' line), `error-walk.sh` (an error's block; a failed move's yellow block, its fixes
and **x** dismissing it), `tst_FreeSpaceSheet.qml`; the visual check's `needs-you`,
`details-files`, `details-pieces` and `details-trackers`.

- [ ] **The head.** **i** on the distro iso (arriving), then **I** for details at the bottom: does
  the one large fact feel like the right one, and does the sentence under it add to it?
- [ ] **The tabs.** story · files · swarm · trackers · facts: are those the words you'd look for?
  Hold **alt**: do the badges sit clear of the next tab?
- [ ] **What happened.** A torrent that moved (folders › games, **m**, `/tmp/fast/games`, enter):
  does the story read as its history, the move standing out, the plain events quiet?
- [ ] **An error** (P3). Private's Sketchbook Scans (v1) from section 2: does the red block say
  what to do, and does "added" below it stay plainly not the error? An error has no dismiss.
- [ ] **A failure** (P3). A failure is what **x** dismisses: on public, Short Film 06, **m**,
  `/tmp/locked/dest`, enter (the sheet warns; go ahead). Within about 15 s its story opens with a
  yellow block. Does it read as "this didn't happen, nothing is lost", softer than the error? Do
  its offers (set location, open folder, dismiss) cover what you'd want? **x**.
- [ ] **Files.** Back on private, `chmod 644` the file and use the fix; files tab, **x** on a
  file: does the band about space still on disk read clearly, and does "Why? ›" answer it?
- [ ] **Swarm, trackers, facts.** Anything that looks out of place next to the story's look?

## 4. Sheets and menus (board 46, board 51)

Mechanics: `tst_Sheet.qml` (heads, feet, buttons that wrap), `tst_HelpSheet.qml` (the "in a sheet"
block), `tst_Menu.qml` (submenus, icons, keys), `tst_SelectionBar.qml` (its buttons from the menu,
folding, the lists), `actions-walk.sh` (the action bar's category and tags on the server),
`tst_OutcomeStrip.qml`, `tst_Settings.qml` and `tst_FirstRun.qml` (tab as a form, the edit form,
"leave it as is"), `move-walk.sh`'s `loose` stage with `tst_loosecarry` and
`tst_MoveLooseList.qml` (move back's loose files); the visual check's `add`, `help`, `palette`,
`actions`, `selection`, `selection-alt-keys`, `outcome` and `settings-*`.

- [ ] **One sheet form.** **a**, **m**, **,**, **ctrl+n**, **d** (each closed with **esc**): do
  they look like one family? Is the main button obvious, the red action clearly a warning?
- [ ] **The torrent menu.** **enter** on a row: do the icons help you find a row, or crowd it? Do
  the submenus (transfer ›, queue ›, copy ›) open where your pointer expects them?
- [ ] **The action bar.** **space** on three rows: does the bar feel like it belongs over the
  list, and does the status line under it still read as the server's? Narrow the window: when it
  shows icons only, can you still tell the buttons apart?
- [ ] **The outcome strip.** Move a torrent out of the folder you're in: is "show" there when you
  want it, and does the strip leave before it gets in the way?
- [ ] **Move back's loose files.** After the move in section 3, the story's "move back…": does
  the list of what goes back and what stays (and why) read without a second look?
- [ ] **The menus' shape.** **ctrl+.**, a server's right-click in the rail, **enter** on a row,
  the display tool, "+ add ▾": one look across all of them?
- [ ] **Settings as a form.** **,** › Servers › **a**, **tab** through it: does it feel like any
  form you know?

When you're done: `scripts/dev/swarm.sh rate 4096`, then `scripts/dev/manual-box.sh down`.

Anything here that a walk could check becomes a walk step (`docs/TESTING.md`, "The order"), and
its line leaves this page.
