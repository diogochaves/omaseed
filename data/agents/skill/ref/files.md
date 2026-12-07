# omaseed: which files are whose

In ~/.config/omaseed/:
- AGENTS.md, CLAUDE.md, skin.schema.json and layout.schema.json are
  omaseed's guide, rewritten on every start.
- skins/ and layouts/ are the person's: the first clone makes each, and
  each skin or layout is a folder in it. Settings writes the layout in
  force (a first edit of omarchy makes mine).
- state.json, servers.json, moves/ and secrets/ are omaseed's: never open
  or edit them.

Passwords live in the keyring, or in secrets/ on a machine without one:
never read that folder.

check writes its pictures in ~/.cache/omaseed/check/, and nothing else.

The installed skill, /usr/share/omaseed/agents/skill/, is root's: never
edit it. An agent's skills folder links to it, so it follows each upgrade.
A copy a person made of it is theirs, and stays as they left it.
