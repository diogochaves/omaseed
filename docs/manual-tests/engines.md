# Manual test: Transmission and Deluge as people run them

What the walks can't judge: whether omaseed reads well and feels right against a Transmission
or a Deluge that isn't on this machine, asks for a login, sits behind HTTPS on a path of its
own, or is too old. Optional (DECISIONS C33): a release never waits for it. Run the walks first,
on the same commit; they check every mechanic below on the daemons and on disk, and this pass
asks only what a person judges.

```sh
scripts/dev/engines-walk.sh               # auth, https-path, old, remote (#252)
scripts/dev/transmission-walk.sh          # a Transmission in everyday use (:8085)
OMASEED_TRANSMISSION_WALK_FROM=podman scripts/dev/transmission-walk.sh   # in podman, with a path map
scripts/dev/deluge-walk.sh                # a Deluge in everyday use (:8086), its password included
```

Each step below names the walk stage that covers its mechanics. Note OK, or what you saw
instead; anything a walk could check becomes a walk step.

## Setup (about 5 minutes)

```sh
scripts/dev/engines-walk.sh --interactive
```

It starts the walk's own daemons (never the playgrounds, never your library), then opens one box
per stage as a window on workspace 9. At each step it says what it is about to do and waits for
enter; then it types, and you look. Click into the window to try things yourself; **SUPER+ALT+ESC**
gives SUPER keys to the box (again to give them back). When a stage is done it waits for enter
before closing its box, so take your time there.

The Deluge steps use the playground box instead:

```sh
scripts/dev/app-box.sh up --deluge --interactive    # deluge-web on :8086, signed in from the box's keyring
scripts/dev/app-box.sh down
```

What the walk uses, so you know what you are looking at:

| Stage | Daemon | Address omaseed is given |
|---|---|---|
| auth | Transmission 4.1 with a login (random, kept in its profile) | `http://127.0.0.1:8096/transmission/web/` |
| https-path | Transmission with `rpc-url` `/seedbox/`, behind an HTTPS proxy with a self-signed certificate | `https://127.0.0.1:8098/seedbox/web/` |
| old | Transmission 4.0.6 and 3.00 in podman | `http://127.0.0.1:8099/…`, `http://127.0.0.1:8093/…` |
| remote | the auth daemon, saving to a folder the box can't see, no path map | already saved |

## Transmission

1. **A login, asked for** (auth, step "No login"). First run, the address typed, no sign-in,
   test. Is "this server asks for a login" clear enough that you'd pick "username and password"
   next, without guessing? Does anything on the screen suggest the daemon is too old or broken?
2. **A wrong login** (auth, "A wrong login"). Does "wrong username or password", with "Transmission
   turned the login down" under it, read as Transmission's answer and not omaseed's fault? Is
   "save anyway" a temptation you'd want there?
3. **The right login** (auth, "The right login"). The green line, then the three steps after it
   and the library. Does the done screen say enough about where you are connected? After the
   restart, does anything flash that suggests it asked for the password again?
4. **An untrusted certificate** (https-path, "An untrusted certificate"). The SHA-256 in two lines,
   "trust this certificate". Would you know where to compare that fingerprint? Does the wording
   make the risk plain without scaring someone running their own seedbox?
5. **The web UI's address on a path of its own** (https-path, "Trust it"). You pasted the address
   your browser shows for the web UI, not the RPC's. Is it obvious, after the test, that omaseed
   found the RPC beside it? Is the address saved the one you typed (Settings › Servers)?
6. **An old Transmission** (old). 4.0.6, then 3.00. Read the red line and the one under it: do
   they tell you what to do (update the daemon), and is it clear omaseed won't save this server?
   Is the version named (#358)?
7. **A daemon whose disks omaseed can't see** (remote). In the library, try **o** (open folder):
   the note says where the folder is on the server (C52 S8): would you know what to do? Then
   **m**: does the Move… sheet make it clear the room and names are the daemon's word, not this
   machine's? Then **display › space**, by drive: does "omaseed can't see this drive" read right,
   and does the status line's free space read as the daemon's (and drop out when it can't tell,
   #357)?

## Deluge

8. **deluge-web's password** (deluge-walk.sh's first contact; the walk signs in from the box's
   keyring, so its password is never typed here). In the Deluge box, Settings › Servers › deluge
   › test, then type a wrong password and test: does "wrong password" read as deluge-web's
   answer? Put the right one back by leaving the field as it was and closing without saving.
9. **Deluge in everyday use** (deluge-walk.sh). Add a `.torrent` from `~/Downloads` with a label;
   rename it; move it. Does anything read as qBittorrent's when it is Deluge's (labels for
   categories and tags, K15's lower case, the rename keeping its folder)?

Done: each stage's box closes when you press enter at its end; the walk stops its daemons when
it ends. `scripts/dev/app-box.sh down` for the Deluge box.
