# omaseed: layouts

A layout is how omaseed's window is arranged: the library's display, the
rows' groups, the table's columns and widths, the rail's groups and width,
where the details sit and their tabs, the console's blocks, the speeds and
the add window. No colour, no font: that is the skin, and any skin goes
with any layout. Settings › Appearance edits the layout in force.

Each is a folder, ~/.config/omaseed/layouts/NAME/layout.json. A layout's
name follows the skins' rule (letters, digits, . _ and -, never omarchy,
console or desktop). omarchy is built in, never on disk: today's window.

## The file

Every key is optional; one left out is omarchy's. Widths are base-12
units, 32 to 1200, null the default. Grep
~/.config/omaseed/layout.schema.json for a key; never read it whole.

  version 1, $schema, cloned_from, description (one line, the row's)
  library    display: rows, table or space
  rows       order, hidden: needsYou arriving landed givingBack resting
  table      order, hidden: the columns; widths {column: units}
  rail       order, hidden: now categories folders tags trackers servers;
             width (wins over the skin's density.railWidth); side left or right
  details    placement auto, right or bottom; order, hidden: story files
             swarm trackers facts webSeeds; width, height
  console    columns: up to three lists of blocks; hidden
  statusLine bottom or top (the window's foot, or under the title bar)
  speeds     title or status (the title bar or the status line)
  addWindow  two or one (columns)

A list names blocks in their order; a block it leaves out keeps its place,
so a block a later omaseed adds still shows.

## The guards

Kept whatever the file says, each a drop with why: needs you is always
shown and first (rows, and attention in the console), Name stays in the
table, now stays in the rail, servers stays above its foot, and one
details tab always shows. Hiding a block hides it in that view only.

A key the reader can't use is dropped and the rest is drawn: an unknown
block, one named twice, a width out of range, a value not offered. A file
that doesn't parse, has no version or is newer is drawn as omarchy, the
choice kept; Settings won't write it till it is fixed.

## Change one

Clone before you change: never edit a layout you didn't make.

  omaseed layout list --json            the chosen one, pinned, theirs
  omaseed layout clone CHOSEN NAME      every key written out
  edit layouts/NAME/layout.json
  omaseed check --layout NAME --json    drops, and a picture of the window
  omaseed layout use NAME               arrange the open window; ask them

check --layout NAME [SKIN] needs no display, bus or server; its picture,
~/.cache/omaseed/check/NAME.layout.png, is drawn under the skin in force,
or SKIN; --display rows|table|space|console picks the display.
The open window follows each save of the chosen file.

Exit: 0 done (check: drawn) · 1 unreadable, drawn as omarchy · 2
unknown-layout, bad-name, layout-exists, usage · 3 can't be asked · 5
not-written (state.json that doesn't parse is never written over).

## The way back

  omaseed layout use omarchy        or Settings › Appearance › Layout
  OMASEED_LAYOUT=omarchy omaseed    one run, nothing saved

With no omaseed running, layout use saves the choice for its next start
("live": false).

## Sharing

A shared layout is a public folder, topic omaseed-layout: layout.json,
RECIPE.md and check --layout's picture as preview.png. To add one, read
every file, copy it to layouts/NAME/ (never over a name there), check it.
