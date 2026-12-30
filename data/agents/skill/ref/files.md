# omaseed: which files are whose

In ~/.config/omaseed/:
- AGENTS.md, CLAUDE.md, skin.schema.json and layout.schema.json are
  omaseed's guide, rewritten on every start.
- skins/ and layouts/ are the person's: the first clone makes each, and
  each skin or layout is a folder in it. Settings writes the layout in
  force (a first edit of omarchy makes mine).
- state.json, servers.json, libraries/, moves/ and secrets/ are
  omaseed's: never open or edit them.

Passwords live in the keyring, or in secrets/ on a machine without one:
never read that folder.

check writes its pictures in ~/.cache/omaseed/check/, and nothing else.

The installed skill, /usr/share/omaseed/agents/skill/, is root's: never
edit it. An agent's skills folder links to it, so it follows each upgrade.
A copy a person made of it is theirs, and stays as they left it.

## Files two saved servers use

omaseed keeps where each saved server's torrents were when last seen.
- files' sharesWith[] {name, server} is a torrent there: do delete
  refuses those files (shares-files, with[] {name, server}).
- unsure is a line about servers that may use them too, "" for none:
  do delete asks with it, do move then keeps a copy's source.
