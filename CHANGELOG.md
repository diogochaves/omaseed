# Changelog

All notable changes to omaseed are logged here, newest first. Loosely follows
[Keep a Changelog](https://keepachangelog.com/); omaseed does not yet promise semantic
versioning stability (pre-1.0). `scripts/release.sh` requires a `## v<version>` section here
before it will tag a release.

## v0.31.1 — 2026-12-30

Fixes only, most of them for moves, Pause Torrents and imports into Transmission.

### Fixed

- Importing into Transmission a torrent whose files were renamed in a chain (02 to 01, 03 to 02) could rename another of
  its files on disk, when they already had their new names and the first one was missing. Those renames are
  now sent only where omaseed sees the files under their old names, in Transmission's incomplete folder too when
  it has one. Otherwise the torrent stays stopped and
  the result names it. (#422)
- Picking burst again after the alternative limits were changed somewhere else (qBittorrent's Web UI, another app)
  lost those limits. omaseed now reads them first, and puts them back when the burst ends. (#422)
- Resume Torrents started a torrent you had stopped yourself during the pause, and one you had removed and
  added again stopped. Both now stay stopped, also when you stop one while the resume is on its way. (#420)
- "Free the space…" started its torrent again even when you pressed Pause Torrents or stopped it meanwhile. It now
  waits for the resume, or stays stopped. (#420)
- A torrent you start yourself during Pause Torrents is no longer part of that pause. "Free the space…" starts it again
  at once instead of leaving it stopped until the resume. (#420)
- On Transmission, a move could start a torrent for a moment during Pause Torrents. It now waits for the resume. (#420)
- "Free the space…" cut off by a switch to another server could leave its torrent stopped. omaseed now starts it
  again when you are back on that server, if it was running and you haven't stopped it. If downloaded pieces went
  with the files, it is checked first, even if it was already started. That check is also asked again when the
  connection is lost before the server answers it. (#403)
- An agent could move torrents back out of a folder where another torrent uses the same files, and leave that one
  without them. omaseed now refuses, naming that torrent, as it already did for an agent's move. Your own move
  back in the window is as before. (#417)
- The import sheet now says how many damaged torrents were left out of the file when it was made. (#422)
- After a clean import into qBittorrent, a pack with a renamed file and a skipped one said "A file kept its old name". It no
  longer does. One logged before this version goes with "dismiss" or when qBittorrent restarts. (#425)
- Moving torrents that share files counted those files once for each torrent, so a move that fits could be refused for
  no room. They now count once, and the line about the other torrents says they move too when you pick "move
  both". (#426)
- Four small ones: "(1 torrents)" in the create sheet, "hybrids" for torrents that aren't in the import into
  Transmission, the commands palette's footer over its right margin, and a long path hiding when a torrent was
  removed in "Add back". (#427)
- A network share that stopped answering and was then mounted again stayed "doesn't answer" until omaseed was
  restarted. omaseed now asks the new mount. (#423)
- Many links into a share that doesn't answer made a delete wait 30 seconds for each of them. It now waits once for
  the share. (#423)

## v0.31.0 — 2026-12-30

Fixes only, most of them for people with more than one saved server, and for moves, checks and imports.
After installing it, open each saved server once: until then omaseed can only warn that the server may use the
same files.

### Fixed

- With two saved servers that use the same folders, a delete with files, "Free the space…", the loose files
  a folder's move carries and the old copy a move deletes could take files the other server still
  seeds. omaseed now remembers where each saved server's torrents have their files, as it last saw them,
  and keeps those files. The delete's question names that server and leaves those files out of what goes,
  and the line after it says they were kept; the move's sheet names it too. A server you haven't opened
  since this version is named as one that may use them, and the ticks that carry loose files or delete
  an old copy start off. An agent's delete of such files is refused, and `omaseed files` lists them. While
  omaseed can't know whether that server uses a torrent's files, the torrent isn't deleted, and the footer
  says why.
  One server saved at two addresses (at home and through a VPN, or a proxy) counts as one where its list says so; in
  any doubt, as with a copy of a qBittorrent on another port, they are two, and the files stay.
  A server moved into a container at the same address is named as one that may use the files too.
- A delete with files said "Checking…" for ever when a folder of the library, or a link in one, was on a network
  drive that no longer answers. omaseed now waits 30 seconds. A torrent whose files could be
  there too stays, and the footer names the folder; the others are deleted. A move that deletes the old copy looks
  twice more, half a minute apart, before it keeps it for such a folder.
- A delete with files that omaseed makes itself, to keep what isn't the torrent's in its folder, could remove the
  torrent and leave all its files with no word, or take the other files too, when the server's free space changed
  while the folder was checked.
- A library imported into a Deluge whose disks omaseed can't see could put a half-downloaded file in the
  place of a whole one: a link's files were renamed while it was downloading. omaseed now stops the
  torrent as soon as its details arrive, renames its files only if nothing was downloaded yet, and
  starts it again after its check. Otherwise the files keep their names, and the strip says so. If another
  file already had the new name, which omaseed can see, the torrent stays stopped instead of downloading over it.
- An imported link found whole on a Deluge started even while everything was paused with "Pause Torrents". It now
  waits for the pause to end.
- On Transmission, when omaseed can't see the server's disks, an agent's question to move torrents
  now says that a file already at the destination may be replaced, as the window's sheet does.
- A server whose default drive is full no longer holds back a move that waits its turn, the loose
  files a move carries, or the deletes after it. On Transmission such a waiting move was dropped.
  A qBittorrent older than 5.2 says 0 free until it has measured: omaseed waits for its figure after
  every restart of it, not only the first.
- A move that uses a copy already there no longer trusts a check that was cut short before omaseed
  restarted: the old copy is deleted only after a check that is known to have ended. A check that only
  went faster than the one before the restart isn't taken for a cut one.
- A torrent pointed at a copy already there while the server is still moving another one waits for its
  turn. After about 30 seconds omaseed called it failed, and it could land later without its check.
- On Transmission, a torrent that had lost its files and was pointed at a copy already there started by
  itself after its check, even when the copy wasn't whole, and downloaded over it. It now stays stopped.
- omaseed killed in the second after it stopped a torrent to check its copy no longer forgets to start it
  again.
- "Free the space…" on a torrent in error that nobody had stopped left it checking for ever on
  qBittorrent. It is now stopped for that check, and runs again once it is complete.
- A torrent whose copy checked short no longer says "Being pointed back at" its old folder once it is
  back there and checked.
- "Move both", for two torrents that share their files, now moves both. The first took the files and the
  second was left behind in error; it is now pointed at them in the new folder and checked there. In a
  bigger move the two are no longer sent at the same time, so the second is always checked. Two still
  downloading the same files move too, and go on downloading. A second one in error by then was called
  moved with no check, and stayed in error; it is checked as well.
  The second runs again unless you stopped it, even while it waited for the first.
  On Deluge, which can't check a torrent in error, a second one in error still fails.
  And "End the move" while the first is on its way takes the second along, where it was left behind with
  no files.
- Deleting one of those two with its files, while the second still waited to be pointed at them in the new
  folder, deleted the only copy of both. omaseed now counts a torrent where a move is taking its files too:
  the delete says that they are shared, and keeps them.
- On Transmission with its default folder missing (a drive not mounted, for example), a new move went
  without a look at the names where it goes, and one that waited its turn was dropped. Both are now
  checked at the destination, where omaseed can tell that it is the server's own folder: a torrent
  whose name is taken there is left out. Where it can't, both go, and the sheet says that a file
  already there may be replaced.
- An agent's plan that moves a torrent back and then deletes another one could delete the files the first
  had just gone back to. Such a plan is now refused, and the delete looks again when its turn comes.
- An agent's plan that moves one torrent and moves another back onto the same file is now refused before
  anything runs, naming both lines.
- An agent's question to delete a torrent says the bytes its unfinished files hold on disk too. Before, a
  half done download read as "no file on disk to delete".
- "Delete the files and that torrent too" counted the files of a third torrent, which stay. They are out of
  its size now, and the choice says "NAME keeps its own files".
- A torrent deleted with its files just as its server's list came in could stay where it was, with
  nothing said. The list is now read and the delete goes on, keeping what other torrents use.
- An agent's `locate` points a torrent at files that have the right names and sizes. If one of them had been
  changed, the torrent could start before the check had read it, and download over it. It is now stopped
  first and runs again only once the check has read 100 %. Below that it stays stopped, and its story says so.
  One you had stopped stays stopped.
- omaseed starts a torrent it had stopped for a check only when it knows that it was running, that its files
  are whole, and that you didn't stop it since. Until now:
  - Pause Torrents and then Resume Torrents started one whose check had read less than 100 %.
  - A torrent in error that couldn't be pointed at its new folder was started where it was, and downloaded there
    again. It now stays stopped, and its story says so.
  - On qBittorrent, a torrent you had stopped was started if a recheck of it had ended in error and you
    rechecked it again. The same for the second of two torrents that share their files in a move.
  - A recheck pressed while the drive was still away kept every later one from starting the torrent again.
  - A torrent you started while a move was checking its copy was left stopped.
  - With its server removed during a check, nothing said that the torrent stays stopped.
  - Quitting omaseed, or switching servers, during a recheck after a move left the torrent stopped.
  - A torrent removed during its check, and added again stopped, could be started.
  - When the server refused to start one again, nothing was said.
  - "Add it again" started a torrent you had stopped, if an error or a check hid that it was. One held by Pause
    Torrents stayed stopped for good, or a Resume Torrents in the middle started it before its files were read.
- On qBittorrent, "download the rest there" on a torrent in error stayed at "checking" for good. It is now
  checked there and runs again. A move that uses a copy already there checks such a torrent too, and leaves
  it stopped. One that had passed its check and was in error when omaseed came back is checked too, and runs
  again unless you had stopped it.
- A torrent that omaseed can't tell was running, because it was being checked when omaseed first saw it, is
  no longer started after a move that uses a copy already there. It stays stopped, and its story says so.
- On qBittorrent, the recheck of a torrent in error that nobody had stopped stayed at "checking" for good,
  and held up the rechecks after a move. It now ends, and the torrent runs again if its files are whole. If
  they turn out changed, one that was complete stays stopped instead of downloading over them.
- While an add on Deluge waits for a magnet's file list, the add sheet no longer says that this could crash
  qBittorrent.
- A refusal from Transmission or Deluge no longer starts with the name of an internal call, as in
  "refused: torrent_add: …". The call is in the notice's details.
- On Transmission and Deluge, an add whose speed limits or label the server refused was shown as a failed
  add, though the torrent was in. It is now an add, and the footer says what wasn't set, and why.
- On Transmission and Deluge, a link to a `.torrent` that went in with several others, one of them refused,
  stayed in the add sheet's list and was sent again with the next add. It is now "in the library · left
  out", and a refused link is named.
- An add sent through omaseed's D-Bus interface (`AddSources`) to Transmission or Deluge answered that a
  refused torrent was a duplicate, and that one already there was refused. It now says which is which, and
  every failure comes in words, not as the name of an internal call.
- The same D-Bus add, of a magnet whose file list omaseed was fetching, could crash qBittorrent 5.3.0. It isn't
  sent now, and says that the list is still being fetched.
- An add asked a second time because qBittorrent refused its file choices, and not answered, was sent again
  and then shown as failed because the torrent was there.
- With one torrent left in its list, the add sheet's title says "Add 1 torrent", not "Add 1 torrents".
- On Transmission, the add sheet now says before the add that a `.torrent` whose padding repeats a name
  can't be added there, as it does for a v2-only one. It was sent, and Transmission refused it.
- An add cut off by a switch to another server said "POST torrents/add: cancelled", or nothing with the
  sheet open. It now says that the torrent may not have been added, and why, and the sheet keeps saying it
  after the switch. So does an add that was still waiting for its file list.
- An add that waited for its file list, its sheet closed, sent qBittorrent one request with no magnet in it
  when it went after a minute. It no longer does.
- On Deluge, a magnet whose file list had come and whose text was then changed (its name, say) went in
  without that list, and names given to its files in the add sheet weren't applied. The list now goes with it.
- With the main window's add sheet waiting for a magnet's file list, opening the add window took the
  lookup over, and the main window's sheet never got its list. Each sheet now has its own, also when both
  show the same magnet.
- Three ways an add of a magnet could still go to qBittorrent while it was looking that magnet up, which can
  crash qBittorrent 5.3.0, are closed. An add whose file choices were refused waited only 5 seconds for the
  list; it now waits for it, or for a minute. After a switch the lookup's minute went on from the last
  server; it starts again. And a link with both of a torrent's hashes now waits for one with only the
  first, and the other way round.
- Giving the server you are on another name no longer ends what runs there: an import, a move that waits for
  its list, an agent's plan. They go on, under the new name. Saving another server no longer clears the last
  action's strip, nor stops a torrent being created.
- With the server you are on removed while a move waited for its list, the strip that said the move didn't
  happen went away at once. It now stays, as after a switch.
- "Add back" cut off by a switch said to import the same file again. It now says that the server was switched,
  and that the torrent is still kept, to add back there again.
- An import that a switch stopped was told only in Settings › Backup. The strip says it too, with how many
  torrents were in and how to finish it.
- Settings › Agents' Fixes line now says that it covers stop, start and the queue's order too. It always did.
- The "Add back" sheet says "N torrents taken off a server, kept 30 days".
- On Deluge, omaseed didn't know where a v2-only torrent of one file has that file, and took the folder it is
  saved in for it. The padding Deluge lists beside the file no longer counts.
- On Deluge, a torrent with padding between its files always read as having files missing: an agent's `locate`
  refused it, and a move didn't recognise its whole copy at the destination.
- On Deluge, the details of a hybrid or v2-only torrent showed its v2 hash, cut short, as "Hash v1". They now
  show each hash it has, in full. The table's Hash column is no longer blank for a v2-only torrent.
- Copying the hash of a v2-only torrent on qBittorrent copied it cut short. It now copies the whole v2 hash,
  as the Hash column shows.
- The alternative speed limits changed somewhere else (qBittorrent's Web UI, another app) while a burst ran were
  overwritten with the old ones when it ended. omaseed now looks first: a limit someone chose meanwhile stays,
  and one that is still burst's goes back to what it was, also when omaseed was closed or the server edited
  in between.
- One torrent whose `.torrent` came damaged no longer stops a whole torrents export: it is left out and named
  in the result, and the rest is written. On Transmission and Deluge its magnet link goes in, and the result
  names it too.
- On Deluge, a torrents export that couldn't read a torrent's `.torrent` nor get its link from Deluge made a
  link itself, wrong for a hybrid or v2-only torrent. It now uses Deluge's link or says that it failed.
- On Transmission and Deluge, the Files tab no longer lists a torrent's padding, invisible filler between its
  files, nor counts it, as on qBittorrent.
- A torrent whose files were renamed in a chain (01 to 02, 02 to 03), or traded names, came into qBittorrent
  from an import with some of the names refused, and stayed stopped. All its names now go back. Where
  omaseed can't see the server's disks it leaves those names alone and says so: the renames could have
  put one file over another.
- The same torrent imported into a Deluge could lose a file, or have one under another's name. Its names now go
  back only where omaseed sees that they can. Otherwise they are left alone, the torrent stays stopped, and the
  result says so.
- Adding a torrent again, to free the space of its skipped files or to clear an error, could move a file to
  another's name when its files had been renamed in a chain, and then downloaded what was missing. The names
  now go back with no file moved, or the torrent isn't removed at all. If qBittorrent refuses a name, the
  torrent stays stopped and omaseed says so.
- Adding a torrent again downloaded all of it again, over its own files, when every one of them had been
  renamed. It is now checked first, and starts once its files are read.
- With "keep incomplete torrents in" on, a finished torrent whose files had all been renamed came into
  qBittorrent from an import at 0 %, looked for in the incomplete folder, and stayed stopped. It is now found where
  its files are.
- On a busy machine, the sheet that moves a folder could say for a minute that the folder "couldn't be read
  whole", and offer to carry none of its loose files, though nothing was wrong. It now looks again at once.

## v0.30.2 — 2026-12-23

A review of everything omaseed does to your files, torrents and servers, and the fixes for what it
found. The ones that matter most:

- a redirect can no longer send a server's login to another address;
- a delete or a move no longer takes files another torrent of the same server uses, even when it
  reaches them by another path;
- a check that was cut short no longer lets a move delete the old copy;
- "add it again" and an agent's `do remove` keep a way back when something fails;
- nothing begun on one server carries on against another after a switch;
- on Transmission and Deluge, the file you untick is the file skipped.

**One thing to change:** a server saved as `http://` that redirects to `https://` now shows an error
naming the address to save.

### Security

- **A redirect no longer takes a server's login to another address.** A server, or anyone able to
  answer for it on a plain http network, could redirect omaseed to another host and be sent
  qBittorrent's API key or Transmission's login, and with a 307 or 308 the username and password of
  a qBittorrent or Deluge sign-in. omaseed now follows a redirect only on the server's own scheme,
  host and port, and otherwise says where it pointed. **A server saved as `http://` behind a proxy
  that redirects to `https://`** isn't followed either: its list used to load while its actions
  were refused, and now the error names the https address to save.

### Fixed

- **A magnet typed in again while another add waits for its list gets its own list back.** Its file list went and
  never came again, so its add took every file. (#408)
- **Closing one add sheet leaves the other one's magnet looked up.** The main window's sheet and the add window's
  share the lookup, and either one ended it when it closed: the other's file list never came. (#408)
- **Space by drive holds one reading at a time.** With a mount that hangs, each time Space was opened again another
  one began and never ended. The next server's drives are read all the same. (#396)
- **`omaseed space` answers when a drive hangs.** After 10 seconds it gives what was read before, with the note
  "reading drives…". It never answered. (#396)
- **A search plugin stopped just after the search began is stopped on the server too.** It ran on there, or came
  back as queued when the server had no room for it. (#391)
- **Names given in the add sheet that take each other's place all get there.** Such a run could stop with "already
  exists" after the add, the torrent left stopped. (#390, #396)
- **What the server refuses in the add window is said there alone.** The main window's footer repeated it. (#390)
- **A magnet whose lookup omaseed let go of waits for its list too.** With the other add sheet's magnet looked up
  since, or the sheet closed and the magnet added again, it went at once, which can crash qBittorrent 5.3.0. (#390,
  #408)
- **A magnet added from the main window and the add window at once no longer leaves one of them on "adding…".**
  Pressed before its file list was in, the second add took the first one's place. (#390)
- **A removed torrent's log line no longer opens another of its name.** Nor is it shown with the log narrowed to
  that one, nor given to it by `omaseed log`. (#396)
- **An import with folders mapped sends no incomplete folder of the other machine.** One that no row covers is left
  out, and the sheet says so beside its count of save paths. (#393)
- **An import run again with "leave them stopped" remembers its torrents until their check is asked.** The server
  lost at that moment, the next run took them for yours and never checked them. (#393)
- **An import run again on a Deluge doesn't stop a torrent you started since.** (#393)
- **An imported link you started yourself never has its file put over one of yours.** Its renames came once it was
  downloading; on a server whose disks omaseed doesn't see they are now left out, and said. (#393)
- **`omaseed log` gives a line to the torrent its hash names,** as the log view does, when two have one name. (#396)
- **The log view and `omaseed log` know a torrent whose name has a double quote.** Its lines were nobody's: no
  link to it, and none with the log narrowed to it. (#396)
- **A server that comes back is asked its version again.** Upgraded and restarted while omaseed ran, it was used as
  the old one: what the new version adds stayed hidden and "skip checking" could go unheard. (#396)
- **Data checked after an add is no finished download.** A torrent added over files already there, checked for more
  than a second or two, said "Download complete", one notice each for a library added again. (#396)
- **Space by drive reads again when it was left before its first reading came in.** It said "reading drives…"
  for up to a minute with nothing being read, and `omaseed space` could give older figures as new. (#396)
- **A rename that failed no longer takes the one before it out of the story.** Renamed twice within ten minutes, with
  the second one failed, a file's first rename vanished from it too. (#396)
- **Shifting names in the rename sheet goes to the end.** "Ep 2" to "Ep 3" and "Ep 1" to "Ep 2" could stop
  halfway with "already exists", nearly always while the torrent was being checked. (#396)
- **Enter right after typing a path in the move sheet shows that path's checks first.** Within a quarter of a
  second it moved there on the checks of the path before. The next enter moves. (#388)
- **A move doesn't pause over a send with no answer because an earlier torrent had failed.** It said the first
  torrent didn't move, and waited for someone to resume it. (#388)
- **A copy that wasn't whole still gets back to its old folder when the server is slow to answer.** With no answer
  to that request the move gave up on it, and the torrent stayed stopped. (#388)
- **The weekly recap of a Deluge says the ratio its console shows.** It left it out. (#396)
- **Pointing a saved server at another one adds no false traffic to its history.** The difference between the
  two servers' totals was counted as given that day. (#396)
- **A qBittorrent added just as it starts doesn't count its whole past as today's.** Its first answer says 0
  for its all-time totals, and the next one's were taken as given since. (#396)
- **A server's seeding history never takes another's.** With the disk full when you switched servers, what the
  first gave and couldn't be written went into the second's history, and was counted again on the way back. (#396)
- **What a Deluge gave while omaseed was closed counts, though its daemon was restarted meanwhile.** Its
  totals begin again with each start, and that whole stretch was left out of the day, the year, the
  streak, and the all-time total and ratio omaseed keeps for it. (#396)
- **An error on a torrent or a file with a double quote in its name says its cause.** It read "qBittorrent
  didn't log a reason", and a move that failed wasn't told from the log. (#396)
- **An error is no longer explained by an older one.** A torrent in an error qBittorrent doesn't log, such as a
  hybrid's after a recheck, took the reason of one fixed long before, or of the torrent it was before it was
  deleted and added again. (#396)
- **A line of the server's log opens its own torrent when two share a name.** It went to the first of that
  name, which was also counted for both. (#396)
- **A torrent's error is never told as its namesake's.** Of two with one name (a cross-seed), the one still
  in error took the other's later line from qBittorrent's log, with its cause, folder and buttons; a
  move that failed for one since removed showed on the other. (#396)
- **Transmission's "Add .part to unfinished files" never stays off by itself.** An import or an export
  stopped, or that lost Transmission's answer, just as it turned the setting off left it off for good
  and said nothing. (#393)
- **Links from a Transmission or a Deluge keep their file choices and renames on qBittorrent.** Without their
  .torrent files they were started at once with neither: every skipped file was downloaded, and a renamed
  one again beside the good copy. They now stop at their details, are set, checked and started. (#393)
- **Unfinished torrents leaving a Transmission keep their files.** With its incomplete folder on, the export
  named only the folder they would finish in: a qBittorrent found nothing there and downloaded them
  again from nothing. (#393)
- **An import taken up again after a restart of the server checks its torrents again.** Transmission forgets
  a check it was asked and then says 100 %, so torrents that were never read were started as
  complete. Deluge went on checking, then downloaded the short ones instead of leaving them stopped. (#393)
- **A Transmission started again between two polls is listed anew.** A torrent removed just before stayed in
  the list, and one removed after could take another out of it, as Transmission numbers its torrents
  afresh at each start. (#392)
- **What a Transmission did while this machine slept is seen on waking.** A torrent removed meanwhile stayed in
  the list, and one that finished went on as downloading, when the first poll after it got through. (#392)
- **A search let go at once leaves nothing running on the server.** Cleared, replaced or asked again before
  qBittorrent had answered its start, it kept a place among the five searches qBittorrent runs at a time. (#391)
- **A torrent made on qBittorrent keeps its trackers' and HTTP sources' escapes.** `%2B` in a tracker's
  address was written as `+`, which is another passkey, and `%20` in a source as a space. (#391)
- **A magnet's tracker keeps its passkey on qBittorrent 5.2 to 5.3.0.** One after another value in the
  tracker's address (`?uid=…&passkey=…`) was lost once the file list had come before the add, and the
  tracker refused the torrent. (#391)
- **An infinite ratio on qBittorrent reads as one.** A torrent added over files that were there, while it is
  rechecked, showed 0.00 and sorted last, and could then be told as paid back, at 2× and at 5× though it
  had passed them long ago. It is shown as ∞, and a recheck announces nothing. (#391)
- **HTTP sources and trackers with escapes like `%20` can be added and removed on qBittorrent.** A source with
  one was refused as not valid, or added as another address, and one with a space couldn't be removed; a
  tracker with one stayed although omaseed said nothing. (#391)
- **omaseed waits for a Deluge daemon that is down when it starts.** Started, or switched to that server, while
  the daemon was stopped, it took deluge-web's answer for a version too old and never asked again, also
  once the daemon was back. The server sheet's daemon step no longer takes such a daemon as connected. (#392)
- **Files brought back or prioritised in groups all get their priority on Deluge.** Bringing back files that
  had different priorities, or "by shown file order", kept only the last group's change, so the others
  stayed skipped. (#392)
- **A label on and another off at once both land on Transmission.** Checked and unchecked in one go in the
  tag list, or in two quick edits, one of them was lost. (#392)
- **Free the space starts a torrent again when it fails.** With a step after the stop failing (its files not
  read by a busy server, a stop that took too long), a seeding torrent stayed stopped, unsaid. (#389)
- **A v2-only `.torrent` is refused before the add on Transmission.** The red line for it never showed: the
  add was sent, and Transmission's refusal came back for the whole batch. Deluge takes such a file, so
  nothing changes there. (#390)
- **An agent's plan warns about a delete as a single one does.** Its window left out that omaseed can't
  check a torrent's folder for other files, which go too, and the files in it no torrent has, which
  stay. Both are now there, in the same words. (#390)
- **What a torrent made here sets in the add sheet goes with it.** Its folder and skip hash check, filled in
  by themselves, stayed on for the next torrent, or for every one of a batch: those were added in the
  wrong folder, and read complete with nothing there. (#390)
- **More than 64 `.torrent` files can be added at once.** Pressing add on a larger batch only said "NAME was
  not read; pick it again", whatever was picked again. A few hundred also no longer hold the window
  while they are compared with a large library. (#390)
- **The files you ticked stay with their torrent.** With a torrent open in the main window's add sheet, a
  link or `.torrent` opened from a browser took the place of its files: the choices and new names made
  there were lost, or went to the other torrent. Each sheet now has its own. (#390)
- **An add's answer goes to the sheet that sent it.** One still out when its sheet was closed, or one from
  the other of the main window's sheet and the add window, closed the sheet open by then, or put its
  error there, and the torrent in it was never added. The footer now says such a refusal. (#390)
- **A server that can't be saved is said, not lost at the next start.** With a full disk or a locked
  `servers.json`, an add, an edit or a removal looked done, and a removal had already deleted the
  login. It is now left undone, with the reason. (#394)
- **A login or an address changed in Settings is followed even when it can't be saved.** With `servers.json`
  not writable, a new API key or password that qBittorrent had already taken was lost, and omaseed
  went on with the old one. It is now kept and used, and the footer says what wasn't saved. (#394)
- **Editing a server keeps all its path mappings.** With more than one in `servers.json`, a rename, a new
  password or "trust this certificate" kept only the first. (#394)
- **A path map restored from a backup works at once.** For the server in use, open folder, free space and
  moves went on with the old one until omaseed restarted. (#394)
- **A restore is in force at once, and never changes what agents may do.** A backup's agents' levels came
  in unsaid at the next start, while burst's limits, the displays and others were written over by the
  old ones. The levels now stay this machine's, as do the paused torrents, a running burst, and the
  moves and stories of a server that has some. (#394)
- **A password changed while the keyring was locked is the one used.** It went to a file, and once the
  keyring answered again omaseed signed in with the old one from there. The file's is now used and
  moved into the keyring. (#394)
- **A damaged settings file is kept, not replaced.** A `state.json` with a typo or bad bytes in it was
  overwritten at the next start: settings, stories and move history gone. It is now moved to
  `state.json.unreadable-…` and the window says so; one that can't be opened is left alone. A backup
  carries it as it is, and a server's waiting moves are kept the same way. (#394)
- **Changing the speed limits during a burst no longer loses the turtle.** The speed limits sheet
  showed burst's limits as the alternative ones, and applying it kept those as the turtle, put back
  when the burst ended. It now shows the turtle's, and sends only the limits you changed. (#395)
- **A burst whose end finds the server away is ended once it is back.** The write that puts the turtle
  back was tried once: with the server restarting or out of reach at that moment, burst's limits
  stayed on until omaseed quit. (#395)
- **More minutes for a burst that couldn't be ended give the burst back.** With only half of its end taken by
  the server, they moved its time and left the turtle's limits on, the chip saying burst. (#395)
- **A burst puts back the turtle the server had, not the one last read.** Alternative limits changed in
  qBittorrent's Web UI, or by another client, were replaced by the old ones when the next burst ended.
  They are now read when the burst is picked; when they can't be, it doesn't start. (#395)
- **A speed pick that fails says so, and one that was only slow isn't undone.** Turtle or normal picked
  from the tray, the bar or the menu was announced even when the server had refused it. And when the
  server took it without answering in time, omaseed then flipped it back. (#395)
- **A burst ends at the time shown after the computer slept.** Its hour stood still during a suspend, so it
  ran on for as long as the computer had been asleep. (#395)
- **A burst started on the night the clocks go back lasts its hour.** Its end was kept as a time of day,
  which comes twice that night, and the first had just passed. (#395)
- **Pointing a server at another machine during a burst leaves that machine's limits alone.** The burst's
  end wrote the first one's turtle there. (#395)
- **An import that is stopped, or loses the server, finishes every torrent the next time.** Those whose add was still on its way arrived all the same, but the next import of
  the file took them for yours and left them stopped, unchecked and under their old names. They are
  now noted before they are sent. A torrent you added yourself is still left alone.
  Hybrid and v2-only torrents are finished on Deluge too, which knows them by another hash.
  Stopped after the check, just as the complete ones were being started, an import counted them as
  started and never started them; now the next one does. (#387, #393)
- **An import into a qBittorrent that keeps incomplete torrents in a folder of their own no longer
  moves your files there.** A torrent under automatic management had it turned on before the check,
  while qBittorrent still took it for unfinished: a whole library could be copied to that folder and
  back. It is now turned on once the check has found the torrent complete. (#384)
- **On Transmission and Deluge, the file you untick is the file skipped.** In a torrent with padding
  between its files, the add numbered the files without it and those two count it: a different file
  was skipped, or none for a magnet on Deluge. New names given in the add
  failed on it for the same reason. An import's file choices went wrong the same way, and choices
  that don't fit the torrent's files are now left out and said. Unticking a file on Transmission
  also takes its padding, or it still downloaded the file's last piece. BitComet's padding, which
  only its name tells, is known too: on qBittorrent the choices in such a torrent went to the wrong
  files, and an import could look for its files in the wrong folder. (#386)
- **An export from Deluge or Transmission no longer records renames that never happened.** Those two
  count a torrent's padding (the filler some torrents, hybrids most of all, carry between their
  files) as files. The export paired that list with the real files, so a file read as renamed to
  the filler next to it, and importing the file into a qBittorrent over the same disk moved it
  there. Exports now leave the padding out, and an import ignores such renames in files an older
  omaseed made. A torrent with padding whose top folder was renamed is imported into Transmission
  under its new name again. (#383)
- **A delete or a move no longer takes files another torrent reaches by another path.** Two
  torrents saved in `/data/films` and `/alias/films` weren't seen as sharing their files when one
  folder was a symlink to the other, a bind mount of it, or a pool and the drive under it (one
  drive in several pools too). Where
  omaseed sees the disks it now compares where the folders really are: in the delete's question, in
  the delete itself, in a move's delete of its source copy, and among the files no torrent owns
  that follow a folder's move. (#397)
- **A delete waits until it knows who else uses the files.** Confirmed before the server's file
  lists were in, or with one it didn't give, a delete with files went ahead as if nothing were
  shared. The confirm now waits, and says so when a list can't be read; an agent's `do delete`,
  `do remove` and `do move` answer `failed`. A file straight in the save path that another torrent
  uses is kept. (#376)
- **A copy's check that was cut short no longer counts as passed.** A move that uses a copy already
  at the destination deletes the source once the copy checks. Stopped halfway, or cut by the
  server restarting, that check still read 100 %. omaseed now starts it again, and if it never
  gets to its end it points the torrent back and keeps both copies. A small check, over in a moment,
  is told from a stopped one. On Transmission, a check
  longer than half an hour is no longer taken for one that never ends. (#379)
- **A torrent whose copy checked short is no longer left stopped.** The move counted as over while
  the torrent was still being pointed back at its old folder, so the next move, or closing the
  summary, forgot it: never rechecked there, never started again. The move now ends once it is
  home. (#378)
- **Loose files carried after a folder's move are never a torrent's.** The files of a torrent added
  without its own folder are known by its file list alone; with a file renamed since that list was
  read, or omaseed restarted while carrying, they counted as no torrent's and were carried off.
  The lists are now read again right before the carry, the sheet's minute-old ones too, and a
  list that couldn't be read is asked again instead of blocking the carry until omaseed restarts.
  A move that waited in the queue across a restart carries its loose files again. (#377)
- **A torrent's unfinished `NAME.part` is no longer carried off as a loose file.** Transmission can
  name an unfinished file `NAME.part`; when its torrent stayed behind in a folder's move, the
  file was moved without it. (#388)
- **A power cut while loose files are carried to another drive can't cost one.** A file's new place
  is now on disk before its source is removed. A carry that resumes and finds only its own
  temporary copy puts it in place when it is whole, and otherwise leaves it and says where it
  is; it used to delete it. (#388)
- **A .torrent that arrived damaged is never trusted.** An answer from qBittorrent cut off halfway,
  as a proxy or a VPN can do, passed for a whole one. "Add it again" then removed the torrent
  with a broken `.torrent` in hand, and a backup stored it without a word. omaseed now asks
  again, and both check that the file is whole and that torrent's own before they go on. (#389)
- **"Add it again" can't lose the torrent any more.** It removed the torrent with its `.torrent`
  only in memory, so a refused add, a qBittorrent that stopped answering, or omaseed closing in
  between lost it with its names, selection and tags. It is now kept on disk first, as an
  agent's remove is, for 30 days: the strip offers **add back**, and so does Settings › General ›
  Agents after a restart. Switching servers halfway stops it, where it used to carry on against the
  other server, and the way back stays even while the remove is still unanswered. A v2 torrent with identical files is no longer refused when it goes back. (#389)
- **"Add it again" frees only what is skipped now.** After "Free the space…" had been opened once, a
  later "add it again" went by that first list: a file ticked and downloaded since was deleted.
  The files are now read again each time, and once more right before the remove. (#389)
- **A torrent a delete leaves alone keeps its files.** One that omaseed can't delete safely isn't
  removed, but another of the same delete that shares its files was, files and all. That one now
  stays too, or loses only what no other torrent has. (#376)
- **A delete can't land on the server you switched to.** With files, it first checks the torrents'
  folders. Switching servers in that moment sent the delete to the other server, unchecked, where
  the same torrent and its files went. It now stops, and nothing is deleted. (#389)
- **"Free the space…" leaves a file another torrent reaches by another path.** Saved through a
  symlink, a bind mount or a pool, that torrent wasn't seen, and a file it wants could be deleted
  because this one skips it. The sheet now says it is shared, and it stays, when a torrent is
  added again too. `omaseed files` no longer calls such a file not owned. (#398)
- **An agent's plan can't delete the files it has just pointed a torrent at.** `locate` one torrent
  to a folder, then `delete` the torrent whose files those are, passed every check and took
  the only copy. Such a plan is now refused before anything is asked, whichever line comes first,
  and so is a move that would take those files elsewhere; a delete, a remove or a move after
  a locate waits until the server shows where the torrent is. A folder written with `//` or `..` in it is
  known as the server says it. (#389)
- **An agent's `do remove` and `do locate` see unfinished files.** qBittorrent can name one
  `NAME.!qB` and Transmission `NAME.part`; looking for `NAME` alone, `do remove` told you none of
  the torrent's files was on disk while they were, and `do locate` refused the folder that held
  them. (#389)
- **What an agent asks about one server never runs on another.** With an ask open, or a plan
  running, switching servers sent the act to the server now on show: a delete with its files where
  the same torrent was there too, pausing everything, the queue's settings. The ask now closes when
  you switch, a plan stops, and the agent is told `not-current`. Moving several torrents to the top or
  bottom of the queue stops at a switch too. (#385)
- **An open delete, move or rename doesn't follow you to another server.** A question or a sheet
  left open while you switched servers (from the tray, the bar or the palette) acted on the other
  server's torrents, and a delete with files could go unchecked before its list was in. They now
  close when you switch, and a delete with files is refused until the list is in. (#385)
- **An agent's `do remove` keeps its way back when the answer is lost.** With the connection cut, or
  the server switched, before qBittorrent answered, omaseed threw away the copy it had kept, though
  the torrent could be gone. It now stays 30 days in Settings › General › Agents, and goes only when
  the server refused the remove. (#385)
- **"Free the space…" stops when you switch servers.** It went on against the other one: where the same
  torrent was there, its skipped files were deleted and it was stopped or started. It now ends, says
  so, and says when the torrent may have been left stopped or running on the first server. (#385)
- **An import or an export stops when you switch servers.** An import of torrents went on against
  the other server, took its own torrents as deleted there and threw away the record that lets the
  same file finish it: they stayed stopped for good. It now ends, and importing the same file again
  on the first server finishes it. A Transmission's export that was naming unfinished files back put
  the other server's torrents in the file, and an import of qBittorrent's settings sent the rest of
  them to the other one; both stop too. Imported links waiting for their details are no longer
  forgotten by a switch at the wrong moment. (#385)
- **An import sheet closes when you switch servers.** Read for one server and left open, it added the
  torrents, or copied the settings, into the other one. A change to qBittorrent's settings waiting
  for its confirm closes too, and copying settings from a server you switch to meanwhile no longer
  offers to copy them into itself. (#385)
- **Resume Torrents doesn't follow you to another server.** On Transmission or Deluge, resumed right
  after a pause and switched away while the stop was still landing, it started the other server's
  stopped torrents of the same hash and forgot what the first one held. It now ends, and Resume
  Torrents is still there when you are back. An agent's pause or resume cut off by a switch is noted
  under the server it was asked of. (#385)
- **A move is never dropped without a word.** Accepted while omaseed was still reading its files' list,
  it was lost when a second move was asked for right after, or the server switched. Both moves now
  start, in order, and one that ends with its server says so. (#385)
- **A move's loose files are its own server's.** After a switch, the other server's move could end
  saying it had carried loose files the first one's did, in its notice, its summary and its history,
  where Move back would have looked for them. (#385)
- **An add you pressed stays with its server.** A magnet added before its file list is in waits for
  the list; switching servers meanwhile added it to the other one, with the first one's folder and
  category. It now ends and says so ("Big Film wasn't added: the server was switched"); an add
  window left open still follows the switch, so pressing add again adds it there. (#385)
- **What follows an add stays with its server.** Its new names, file choices and start, and asking
  again for a magnet's list, are tried for a few seconds while the server loads the torrent. A
  switch in between sent the next try to the other server, the add itself included. They now stop,
  and omaseed says what wasn't done. (#385)
- **Rechecks one by one end with their server.** After a move's failures, omaseed rechecks them one at
  a time. With the server's address edited meanwhile, the rest were rechecked, and started, on
  whatever was at the new one. (#385)
- **The speed chip's menu closes when you switch servers.** Left open, its Turtle or Burst was set on
  the other server. (#385)
- **A big tick waiting to be sent stays with its server.** Ticking a whole torrent, or more than 1 GiB,
  waits 3 seconds so it can be undone. Switching servers in that time sent it to the other server's
  torrent of the same hash, whose skipped files then downloaded. It now ends, and says so. (#385)
- **Rechecks after a failed move that end with their server say so.** Switching or editing the server ended
  the list of torrents rechecked one by one without a word. (#385)
- **Space keeps the right torrents when several leave at once.** A filter typed in Space, or several
  torrents deleted, could change which folder is the largest halfway through: the list then hid
  torrents that matched, showed ones that didn't, and could crash. The folders are now put in order
  once, after the last row. (#375)
- **Two `.torrent` files with the same name are both added.** Added together to qBittorrent, only the
  last one went in, and the sheet closed as if both had. The same happened to names of the same
  length outside the Latin alphabet. Whenever qBittorrent takes some of several and not the others,
  the sheet now stays and says so. (#380)
- **One refused torrent no longer fails the ones added with it.** On Transmission and Deluge, a bad
  `.torrent` or a dead link among several made the whole add read as failed, and those that did go in
  got no speed limit (Transmission) or label (Deluge). They now get them, and the sheet stays open
  with what was refused and why. (#387)
- **An import never takes a torrent you added meanwhile for its own.** Added by hand while the import's
  sheet was open, on a qBittorrent that doesn't say which torrents an add took, or beside a `.torrent`
  it couldn't read, it was renamed, checked and started as the file had it. It is now left alone. (#387)
- **Renaming a folder on Deluge leaves its neighbours alone.** Renaming "Season 1" also moved the files
  of "Season 10" and "Season 1 extras", into folders nobody asked for, and renaming it back didn't
  undo that. (#381)
- **"Add stopped" on Deluge no longer starts a magnet.** Pressed before the magnet's file list was
  in, the torrent went in started and downloaded everything as soon as somebody had it. It is now
  added stopped, and the sheet says that Deluge gets its list only once you start it. (#392)
- **Files unticked in a magnet's list stay out on Deluge.** Deluge showed them as skipped and downloaded
  them all the same. The choices now count from the start; if the list is lost before the add and
  can't be had again, the torrent goes in stopped and omaseed says the choices weren't set. (#382)
- **Files renamed in a magnet's list keep their new names on Deluge.** The names were never applied, and
  the torrent was left stopped. (#392)
- **A magnet's numbered trackers (`tr.1=`, `tr.2=`) are read.** They were left out of what the add
  sheet shows. (#382)
- **A move's old copies are all deleted when you asked for it.** Moving torrents whose copies were
  already at the destination deletes the ones they leave, one at a time. Those still waiting their turn were
  forgotten when the green band was closed or the next move started, and nothing said so. The next
  move now waits for them, and closing the band no longer stops them. (#388)
- **Loose files are carried to the end after a crash or a power cut.** The files no torrent owns follow
  a folder's move. Stopped there in a move that had waited behind another, or in a move back, omaseed
  started again with nothing left to carry and a green band, the files split between the two
  folders. It now goes on from where it was. (#388)
- **Ending a move waits for the copy it is checking.** A copy already at the destination that passed its
  check just after "end the move" had its old files deleted, but the move was already in the history
  without it, or in no history at all, with no way to move it back. Closed at that moment, the torrent
  stayed stopped. (#388)
- **A move no longer pauses as "nearly full" when there is room.** Before each torrent the free space is
  checked again, and that check counted torrents that only change folder on their own drive, those
  going to another drive, and what the one moving had already written. A move the sheet had
  approved could then pause at the same torrent every time it was resumed. (#388)
- **Moves from and to the server's default folder read the room right.** Within one drive such a move is a
  rename, but it was blocked with "Not enough room" when it was bigger than the free space. A selection
  moved into that folder from another drive wasn't checked for room at all. (#388)
- **A move that waited and was then dropped says it failed.** The strip read "0 moved to" with a tick;
  it now says "games didn't move" and why. (#403)
- **A move waiting behind another is checked for what is already there after a restart too.** It was planned
  before omaseed knew whether it sees the server's disks, so on Transmission a file already at the
  destination was replaced. It now waits for that; if it can't be known, a Transmission's move is
  dropped, and said. (#388)
- **Editing the server while a move waits doesn't drop it.** Renamed, or given a new password, the server
  has an empty list until it answers: the waiting move could be dropped as one that can't move, and old
  copies still to be deleted were forgotten. (#388)
- **A move waiting behind another survives a restart on a server elsewhere.** When its turn came after
  omaseed had started again, or after a switch to another server and back, it was dropped with
  "nothing in it can move any more", though all of it could: what the server had listed was gone. It now
  keeps its place until the server has listed it again. (#388)
- **A move asked for right after omaseed starts waits until it knows whether it sees the disks.** Sent
  before that, Transmission could replace a file of the same name at the destination. An agent's move
  waits too. Where the server's default folder isn't there, so that it has no free space to say, nothing
  is waited for; a save path whose read failed is read again. (#388)

## v0.30.1 — 2026-12-22

### Fixed

- **A move to another name of the same folder no longer deletes the files.** When the new path
  was the old folder reached through a symlink, a bind mount, a pooled mount or a different
  case on exFAT, omaseed took the files there for a second copy, checked them, and deleted "the
  source": the only copy. The files no torrent owns, carried after a folder move, were lost the
  same way. Now a source file goes only once its copy is seen to stay without it, and the
  summary says when both were one folder. (#373, #374)

## v0.30.0 — 2026-12-08

### Changed

- **The bar widget is omaseed's menu under the mouse.** Its popup now opens on how omaseed is
  running: **Normal · Turtle · Burst**, each with its limits, the one in force lit, and a line
  saying when it ends and who chose it ("turtle until 07:00 · by the schedule"). One click
  switches; Burst starts at once for your usual length, and while it runs, 30 min · 1 h ·
  until I stop it move its end (`1` `2` `3` from the keyboard; the middle click still flips the
  last pick). Under it, the rows of Omarchy's Trigger › Torrents: Pause or Resume Torrents, Add
  Torrent (naming today's .torrent files or a magnet on the clipboard, and opening the add
  window with them), Search Torrents, Settings. Below, what is arriving (downloads, moves,
  rechecks), what landed today, and what needs you, only while anything does; an agent's
  waiting ask shows as a band that brings its window forward. The mark in the bar shows a
  count while something needs you, and "?" while an agent asks. The popup is drawn in
  omaseed's own skin, Console included. Your share, Keeping alive and the hour of upload left
  the popup; ⋯ is gone, its rows now in view. (#367, #368, #369, #370, #371)
- Every block of the popup **folds** from its header (or `space`; `z` for all) and keeps a
  one-line summary ("burst until 19:32 · ↓ 9.80 ↑ 2.00 MB/s"); the widget remembers what you
  folded. The key hints are hidden until you ask (`?`, or the foot's keys button), the
  widget's settings are a gear beside open omaseed, and Quit omaseed is a button.
- The widget's settings: **wake on needs you** replaces wake on errors (on by default; a saved
  choice carries over), **landed today** replaces Lately's rows, and **the count** on the mark
  can be turned off.

### For scripts

- The status file is **schema v3** (`plugin/STATUS.md`): `alt.limits`, `alt.burstMinutes`,
  `alt.then`, `sentence`, `needsYou`, `arriving`, `landed`, `ask` and `skin` added; `share`,
  `uploadHour`, `week`, `alive`, `topSeeders`, `active` and `recent` removed. Omarchy's
  Torrents menu reads the same fields as before.
- New on the Status bus: `PickAltSpeedFor(s kind, i minutes)`; `ActivateAction` takes `ask`
  and `needs-you`.

## v0.29.0 — 2026-12-08

### Added

- **Your skins and layouts are in "Back up omaseed".** A backup now holds every skin and layout
  of your own, and a restore brings them back with the settings, so a new machine draws the
  one you chose instead of the built-in. A skin or layout you already have there is never
  written over: the result names it as kept. Older backups restore as before. (#362)
- **Unfinished downloads leave Transmission with their names.** Transmission names a torrent's
  unfinished files `NAME.part`, which qBittorrent and Deluge never look for, so a library moved
  from it downloaded those torrents again from nothing. Settings › Transmission › Backup now
  says how many would leave that way, with a switch, **name unfinished files back**, on by
  default: the export first turns Transmission's "Add .part to unfinished files" off, checks
  just those torrents (they pause meanwhile, and Transmission names their files back), then
  turns it on again, and the result says so. omaseed writes no file itself. Off, the export
  touches nothing and the result repeats the warning. (#361)

## v0.28.0 — 2026-12-08

### Added

- **The rail on the right, the status line on top.** Two new choices in Settings › Appearance ›
  Arrangement: Rail (left or right) and Status line (bottom, or under the title bar). With the
  rail on the right its edge, fold tab and drag flip with it, and `h` and `l` move across the
  rail, table and details in the order they are drawn. With the status line on top, the
  server palette, the alternative speeds and a note's details open downward from it. In a
  layout file they are `rail.side` (`left` | `right`) and `statusLine` (`bottom` | `top`);
  `omaseed check --layout` draws both. Under omarchy nothing moves. (#289)

### Fixed

- **`omaseed check --layout` draws the same picture every time.** It sometimes caught the
  omaseed menu's tooltip, as if the pointer rested on the mark. (#289)

### Removed

- **Old settings in state.json.** The arrangement settings that layouts replaced in v0.27.0
  (and three nothing had read for a long time) are no longer written there: your layout holds
  them. Going back to a version before v0.27.0 after this one starts it with the window as it
  comes. (#289)

## v0.27.0 — 2026-12-08

### Added

- **Your own layout.** Where things sit in the window is now a layout of its own, apart from
  the skin: the library's display, the order of the rows display's groups, the table's columns
  and widths, the rail's groups, the details' tabs, place and size, the seed console's blocks,
  where the speeds are drawn and the add window's columns. The window as it comes is the
  built-in **omarchy**; your first change in Settings › Appearance › Arrangement (or a column
  dragged, a grip, `I`) saves it as your layout `mine` and says so. A layout is a
  `layout.json` in `~/.config/omaseed/layouts/<name>/`; a save to it redraws the window at
  once, a key omaseed can't use is left at omarchy's and named, and a file that doesn't read
  is drawn as omarchy until it is fixed, never written over. (#288)
- **Layout words for you and your agent:** `omaseed layout list`, `layout clone FROM NAME`,
  `layout use NAME` (live in the open window, or kept for the next start), and `omaseed check
  --layout NAME [SKIN] [--display rows|table|space|console]`, a picture of the real window in
  that layout on invented torrents. The skill gains a layouts page. (#288)

### Changed

- **Settings › Appearance** is in three parts: Look, Arrangement (the rows that write your
  layout, with the Layout row and the Servers group switch, moved from General) and In the
  desktop. (#288)
- **Updating keeps your arrangement:** on the first start of this version, whatever you had
  changed from the defaults (the speeds, the details, the add window, the Servers group, the
  rail's width, the library's display, the table of the server you use) becomes your layout
  `mine`; if you changed nothing you stay on omarchy. One table arrangement now serves every
  server; the sort and the folds stay each server's own. (#288)

## v0.26.6 — 2026-12-07

### Fixed

- **An unfinished torrent moved into Transmission no longer reads 100 %.** Transmission's own
  check, when a torrent is added, can take files that have sat on disk for a while as whole, so
  an unfinished torrent looked complete and "start the complete ones" could start it. The
  import now asks Transmission to check every torrent it adds, whichever way it ends, and
  starts only those that check finds complete. (#363)

- **A library moved into Transmission keeps its file names.** With Transmission's "Add .part
  to unfinished files" on, every torrent that ended its check short of 100 % had its files
  renamed NAME.part, so the client it came from no longer found them. The import sheet now
  says how many will stay short, with a switch **keep their names**, on: the import turns that
  setting off while it checks and back on after, and the result says so. A setting left off by
  an import that was cut off is turned back on later, once nothing is checking. (#354)

## v0.26.5 — 2026-12-05

### Fixed

- **A skin made after omaseed's first start is listed at once.** When omaseed had never saved
  anything yet, a skin cloned or dropped into its skins folder only showed after a restart;
  now it joins the Skin row in Settings as soon as it is there. (#360)

## v0.26.4 — 2026-12-05

### Fixed

- **A Transmission web UI under a custom RPC path is found.** Pasting its address
  (`https://host/seedbox/web/`) now finds the RPC beside it instead of no engine. (#252)
- **A Transmission that wants a login asks for one.** It used to read "older than 4.1", since
  a daemon answers 401 before it tells its version; now it says the server asks for a username
  and password. (#252)
- **Open folder on a remote server says where the folder is.** Where omaseed can't see the
  server's disks (no path map reaches the folder), it no longer hands the server's path to the
  file manager: it says the folder is there on the server, and that a path map in Settings ›
  Servers makes it openable. (#356)
- **A server that can't tell its free space shows no figure.** The status line used to read
  "0 free", or keep the last figure, when Transmission answered that it didn't know (its
  download folder missing); now it leaves the free space out until the server knows again.
  (#357)
- **An older Transmission's refusal names its version.** 4.0.6 and 3.00 used to read "This
  Transmission is older than 4.1"; omaseed now asks them in their own dialect and says
  "Transmission 4.0.6 is too old". (#358)

## v0.26.3 — 2026-12-05

### Added

- **Back up and restore from the palette.** "back up omaseed…" and "restore omaseed from a
  backup…" are commands now: each opens Settings › Backup on its row and asks for the file
  there, as the row's button does. (#269)

## v0.26.2 — 2026-12-04

### Added

- **Space can paint its blocks by swarm health.** "paint state · health" in the map's line, or
  `B`, switches the blocks from their state's colours to how well each torrent is seeded: green
  for well seeded, yellow for thin, red for alone, red and striped for no count, plain for not
  asked yet, blue for still downloading. Each block then says "4.2 GB · 38 seeders", "only you",
  "replaced?" (a private tracker no longer counts it), "no count", "not asked yet" or "62 %",
  and the line over the map says how what you see splits: "well seeded 42 % · thin 20 % · …".
  omaseed remembers the paint. (#315)
- **A filter word for swarm health, and clicks from Space into places.** `seeds:well`,
  `seeds:thin`, `seeds:alone`, `seeds:nocount`, `seeds:unknown` and `seeds:incomplete` keep the
  torrents of that health in every display, beside `is:` and your words; the palette offers
  them. In Space, a click on a group's name goes to its folder, drive or tracker in the rail
  (Space stays), and a click on a piece of its health strip goes there with that `seeds:` word
  set, selecting nothing: `ctrl+a` then selects them, `esc` clears the word. (#315)

## v0.26.1 — 2026-12-04

### Changed

- **The import sheet's save-path row starts from where your torrents are.** When omaseed has no
  path map to start from and none of the file's torrents is under the old server's default
  folder, the one "from" row now holds the folder most of them are saved in, instead of a
  default nothing uses. Every engine. (#259)

## v0.26.0 — 2026-12-04

### Added

- **Importing into Transmission says beforehand what it can't take, and seeds your hybrid
  torrents.** The import sheet counts, from each torrent's own file, the ones Transmission
  can't add (v2-only torrents, and hybrids whose padding repeats a name, marked red: they are
  left out and stay on the old server), the hybrids of several files, and the torrents saved
  without their top folder. Transmission counts a hybrid's padding files, which qBittorrent and
  Deluge never write: where omaseed sees the torrent's folder, it now writes them (zeros, taking
  no room, never over a file already there) before Transmission checks, so the torrent checks
  whole and seeds; the sheet says how much. Where it can't see the folder, the sheet says they
  stay stopped short of 100 % until started, and the line recounts as you change a save-path
  row. The result names each of them, never as "Not done". (#257)

## v0.25.0 — 2026-12-04

### Added

- **Space groups by folder, drive or tracker, and shows how well each group is seeded.** Pick
  the grouping in the map's line ("by folder · drive · tracker"), in the display menu, or press
  `b` to go round them; omaseed remembers it. By tracker, each torrent counts once, under the
  tracker it announces to, so the groups add up to your library and match `omaseed space`; a
  tracker whose torrents are all private says "private". By drive, the drives are read in the
  background at most once a minute, and a folder this machine can't see is "elsewhere". Under
  every group's name, a thin strip shows its bytes by swarm health: well seeded, thin (under 10
  seeders), alone, no count, unknown and incomplete. A big group of like-sized torrents still
  draws its 8 largest as blocks. By drive, a second line under each drive's name shows a bar
  and "5.6 TB torrents · 0.9 TB not torrents · 1.4 TB free of 8 TB", so you see what on the
  drive no torrent can download again; a drive omaseed can't see says so. `omaseed space` reads
  its drives from that same reading, so asking it no longer reads every folder while the window
  waits. (#315)

### Fixed

- **Space's blocks follow their torrents.** A block kept the words it was first drawn with, so a
  torrent that finished checking could still say "checking", and after the rows moved a block
  could show another torrent's name.

## v0.24.0 — 2026-12-04

### Added

- **A program inside a film's or an album's torrent is called out.** A video or music torrent
  that carries a program (`codec_pack.exe`, a `.lnk`, a script), at any depth, gets a yellow
  programs chip and one yellow line in the add window and in details › Files, saying which
  file and why it matters, with **skip it** (and **undo**). Nothing is unticked for you. In a
  batch, its row says "a program inside". (#172)
- **The add window guesses a category from your library.** When at least 3 of your torrents
  from the same tracker, and at least 3 in 4 of them, are in one category, a new torrent from
  that tracker starts with it picked, and Save to follows as if you had picked it. A dim line
  says why ("guessed: 3 of your 4 torrents from tracker.example are in films") with **clear**
  to take it back; your own pick, or a save path you typed, always wins. On Deluge it guesses
  the label (Save to stays as it is); Transmission's labels are never guessed, and neither is
  anything in a batch or for a bare info hash. (#172)
- **A magnet's wait says what is known and what is coming.** While its file list is on its
  way, the add window's card keeps its headline and seconds (now yellow from a minute) and
  adds three short groups: **known now** (the link's name, or that it has none, its trackers,
  that it isn't in your library, and the guessed category), **coming with the list** (its
  size, files and kinds, the program check) and **meanwhile**, which starts with "Fill in the
  left: what you pick there stays when the list comes." A private tracker's magnet, whose
  list never comes before the add, has no "coming". (#172)

## v0.23.5 — 2026-12-04

### Fixed

- **Space no longer freezes the window on a large library.** On 3,500 torrents, opening Space
  from the palette held the window for about half a second, and going back to the table for up
  to almost a second. Space now takes its blocks from sums made once a poll, sorts once when it
  opens, and the palette reads what you type once instead of once per torrent: opening it now
  holds the window under a tenth of a second, and the way back isn't felt. (#314)

## v0.23.4 — 2026-12-04

### Fixed

- **A big agent plan no longer freezes the window.** After `omaseed do --plan` rechecked 1,370
  torrents, each poll's row changes recounted the outcome strip once per run of rows, and
  the window stopped answering for over a second at a time. It now recounts once per poll: on
  a generated 3,500-torrent library, no stall over 200 ms. (#323)

### Added

- **A stall probe and a big-library walk for developers.** `OMASEED_STALL_LOG=FILE` logs every
  main-thread stall over `OMASEED_STALL_MS` (200 by default), and `scripts/dev/big-walk.sh`
  measures Space and a big plan on 3,500 generated torrents whose data takes no disk.

## v0.23.3 — 2026-12-04

### Fixed

- **The palette's footer keeps esc in sight.** Searching torrents, the footer's note ("also
  matches hash and tracker") pushed the esc hint out of a 560 px palette; it now reads
  "+ hash, tracker", and every hint fits. (#267)

## v0.23.2 — 2026-12-04

### Changed

- **A silent server's banner names the busy drive once.** The headline keeps "NAME isn't
  answering · busy writing to FOLDER"; the line under it no longer repeats it. `status`, which
  has no headline, keeps the sentence. (DECISIONS C60 BZ7 b)
- **`whySlow` names the downloads to stop.** Its `stop-downloads` way now lists their `hashes`
  (the same ones as the window's "show the N", up to 50, with `more` when there are more), ready
  for `omaseed do stop`. (DECISIONS C60 BZ8 b)

## v0.23.1 — 2026-12-04

### Added

- **A server that stops answering says when its disk is why.** If its save folder's hard disk
  is saturated, "NAME isn't answering" adds "busy writing to FOLDER", in the banner, the rail
  and the notice, and the dim line adds how busy it is. A refused connection never says it.
  (#123, board 71 BZ7)
- **Agents can ask why downloads are slow.** `omaseed status --json` gains `drives[]` (each
  drive under an active torrent: kind, how busy, writes and MB a second, the torrents on it)
  and `whySlow` (the saturated drive, its sentence and the ways out). Plain `status` says it
  in a "Slow: …" line and a "Way out: …" line naming `do queueing` and `do stop`. (#328, board
  71 BZ8)

## v0.23.0 — 2026-12-04

### Added

- **Says when a hard disk is what slows downloads.** omaseed reads the drives under its active
  torrents' folders every 5 s (on this machine, or through a path map). When a hard disk is 90 %
  busy or more over 30 s while torrents download there, the status line gets a yellow "FOLDER N % busy", and ↓ a yellow mark.
  Fast drives (SSD, NVMe) are never called saturated. (#328, board 71, DECISIONS C60)
- **Its card says why, and what to do.** A click on the word shows how busy the disk is,
  how many torrents download there, and the queue in the engine's own words. It also says
  whether omaseed's torrents are the load or something else on this machine is (a copy, a
  backup, an indexer). It links to "queue settings" and to "show the N" downloads on that drive.
  The word goes after a minute under 70 %, or when nothing downloads there.

## v0.22.1 — 2026-12-04

### Changed

- **Tests never wear a drive for nothing.** A busy disk is now played from RAM:
  `OMASEED_TEST_DISKSTATS` names a file omaseed reads instead of `/proc/diskstats`, written by
  `scripts/dev/fake-diskstats.py` on a tmpfs, so no test makes load with real writes. The move and
  Deluge walks keep their big files in RAM too; each run wrote over 2 GiB to the drive, now a few
  MB. (#351, DECISIONS C63)

## v0.22.0 — 2026-12-04

### Added

- **A move uses a copy already there.** When every file a torrent needs is already at the
  destination, with the same names and sizes, a move no longer leaves it out: omaseed points the
  torrent there, rechecks it, and deletes the copy at the source only once it checks 100 %. Only
  the torrent's own listed files go, each at the size noted when the move was checked; files no
  torrent owns, and files another torrent still seeds, stay and are named. The move sheet says it
  in one line, with a switch to keep the source copy. (#330, DECISIONS C61)
- **A copy that checks short is pointed back.** Below 100 % the torrent goes back to its old
  folder and is rechecked there, and both copies stay; the details show a red block with "download
  the rest there" and "show both folders". A recheck that makes no progress for 30 minutes counts
  as short, and nothing is deleted.
- **The story, the summary and the journal say it.** "Checking in TO", then "used the copy already
  there, checked 100 % · its N files deleted from FROM"; the summary counts copies and what was
  deleted; a move back of a kept source uses it.
- **For agents.** `omaseed do move` uses copies too, and `--keep-source` keeps the source copy;
  `--dry-run` lists `copies[]` with what each would delete and keep. A plan's move lines take
  `"keepSource"`, and its copies are one group in one ask. `omaseed moves` says `used: copy`, and
  `do locate`'s "that's a move" refusal says when a whole copy is there.

### Changed

- A move leaves out a torrent whose files at the destination are only partly there, differ in
  size, or can't be compared from this machine, and says which (`partly-at-destination`,
  `differs-at-destination`, `cannot-compare`). The summary names each reason.
- A move's headline and its block in the details count only what landed.
- The agent's ask reads its checks to screen readers.

## v0.21.0 — 2026-12-03

### Fixed

- **A delete with files takes only the torrent's own files.** qBittorrent removes a torrent's
  whole folder, so a subtitle copied in beside a film went with it. When a torrent's folder holds
  a file no torrent has, or a file of a torrent that stays, omaseed now removes the torrent,
  deletes only the files in its list (each at the size the torrent says) and the folders that
  leaves empty, and the ask names what it keeps. The window's delete and an agent's `do delete`
  both work this way. (#346, DECISIONS C56)
- **A pre-allocated placeholder no longer counts as a torrent's files.** `do remove` and `do
  delete` judge a file by the bytes the disk holds, not its length, and a delete says what it
  actually frees. (#344)
- **A plan refuses two torrents that would land on the same file** (`lands-on-same-file`), and
  its Done line no longer counts a torrent left out at its turn. (#341)
- **Moving selected torrents removes the folders it leaves empty**, as moving a whole folder
  already did: the window's selection, an agent's `do move` and a plan's move lines. (#343)
- **The room check is closer to what the drive will hold.** An unfinished torrent counts at full
  size only where the server pre-allocates, and the room left out takes away what running and
  queued moves still write there. (#325)
- A queue order refused because queueing is off now names `omaseed do queueing on` when agents
  may ask for it. (#342)

### Added

- **`omaseed files`**: each torrent's content path, its files, which torrents share them, and the
  files inside torrent folders that no torrent owns (`files --under FOLDER` for any folder). The
  disk walk runs off the window's thread. (#327)
- **`do remove` takes one of a cross-seeded pair**, leaving the files for the torrent that seeds
  them, and says which one that is. (#345)
- **`do move-resume` and `do move-end`** let an agent resume or end a move paused for room, the
  band's own two choices; both ask. (#325)
- The agent guide says that `do locate` refuses a partial find. (#302)

## v0.20.1 — 2026-12-03

### Fixed

- **Space no longer freezes the window on a large library.** Each poll redrew the whole map once
  per changed torrent, so a library of a few thousand torrents held the window for seconds; it
  now redraws once per poll, and opening Space builds its blocks in turns. (#314)
- **A big agent plan stays responsive.** A plan's checks found each torrent by walking the whole
  library, and its ask built every row before drawing; with 1,000+ torrents both now take a
  fraction of the time. (#323)
- **A move says what it leaves out.** A move or a plan's move line lists every torrent it leaves
  out and why (its folder already at the destination, already there, …), instead of dropping it
  silently. (#324)
- **A move with no room is refused before it starts.** The dry run and the ask add up what lands
  on each drive, an unfinished torrent at its full size, and refuse with `no-room` and each
  drive's numbers. (#325, in part)
- **Torrents sharing files stay together.** A move that would put two torrents sharing the same
  files in different folders is refused (`splits-shared`), and a move whose files had already
  left its folder fails and says so instead of reporting done. (#320, DECISIONS C55)
- A plan's outcome size leaves out torrents the server refused to delete. (#319)
- `omaseed space` no longer calls a complete torrent with 0 seeders "alone": it is `notCounted`,
  with a hint. (#317)
- A lost server no longer fills the journal with a line per failed request, and the details
  pane stops polling it until it is back. (#321, #322)
- A theme with no accent paints Omarchy's own (its `color4`), as Omarchy 4.6 does. (#332)

## v0.20.0 — 2026-12-02

### Added

- **Agents may stop, start and order the queue.** `omaseed do stop|start <hash…>` and `do
  top|bottom|up|down <hash…>` are fixes (Settings › General › Agents › Fixes). Stop leaves a
  torrent that is checking or being moved alone, so a recheck is never cut short; start goes
  through the queue. `top` puts the torrents at the head of the queue in the order given, so
  "these first, in this order" is one call; while the server's queueing is off the queue's
  words are refused (`queueing-off`). What a call leaves alone is listed with why. (DECISIONS
  C54)
  To give a set of torrents priority: `do queueing on`, `do top` in the order you want, then
  `do start`.
- **Agents may turn qBittorrent's queueing on or off and set how many run at once, if you let
  them.** Settings › General › Agents has a new line, Queueing (off by default, or ask).
  `omaseed do queueing on --downloads 15` always asks in omaseed's window, showing each value
  now and after, and changes nothing else in qBittorrent's settings. `omaseed status` says the
  queue's limits while it is on. On Transmission and Deluge it says what their own queues
  offer instead. (DECISIONS C54 QD3, QD4)

### Changed

- Settings › qBittorrent › Queue says what queueing does to a drive: a few at a time keep a hard
  drive writing in long runs. (DECISIONS C54 QD5)

## v0.19.0 — 2026-12-01

### Added

- **Agents may delete torrents with their files, if you let them.** Settings › General › Agents
  has a new line, Delete (off by default, or ask). `omaseed do delete <hash…>` (or `remove
  --delete-files`) asks in omaseed's window, saying how much goes for good, and is refused when
  another torrent outside the delete uses the same files, naming it, just as the window's own
  delete warns you. (DECISIONS C53)

## v0.18.0 — 2026-12-01

### Added

- **`omaseed space`: where the space is, for agents.** Each drive the library lives on (size,
  free, and about how much of it no torrent owns), then the torrents' bytes by drive, folder or
  tracker, each split by how well seeded they are (`--seeders N`, 10 by default). Sums only,
  until `--group` asks for one group's torrents. The agent guide gains a page for it, so an
  agent can answer "how much of this drive is on that tracker, and what could I download again?"
  in one call. (#315)

## v0.17.4 — 2026-11-26

### Fixed

- **A skin's accent reaches every accent mark.** A skin that sets `roles.accent` now repaints
  the selection mark, the highlighted menu item, the meter, links and the `move…` fix too, not
  only plates and edges. A torrent's state keeps its own colour (downloading blue, seeding
  green), and the skin guide says so. (#287)

## v0.17.3 — 2026-11-26

### Fixed

- **"Finished downloading" counts what was downloaded.** With files skipped, the story named
  the whole torrent's size; now it says the wanted files' size, then the whole: "43 KB of
  24.1 MB in 14 s". (#262)
- **The palettes' "N below" hint matches the list.** It was one short when a row sat under its
  band, said nothing when the list was one row too long, and could leave a section's heading
  at the bottom with its rows hidden below it. (#268)

## v0.17.2 — 2026-11-26

### Fixed

- **Space on a large library** no longer freezes the window. With thousands of torrents
  under 1 %, the window used to stop answering for about two minutes before the map drew.
  Now the chips that fit are measured in one pass and drawn at once, and the rest are
  "… N more". (#309)

## v0.17.1 — 2026-11-22

From a check with 35 torrents in missing files at once.

### Changed

- **A plan reports itself once.** One outcome strip for the whole plan ("Plan: 18 located in 5
  folders · 9 removed · by an agent"), one journal line for it and one per torrent with its name
  and folder, and the Agents row's last line names the plan. "Done" says how many are
  rechecking, and the status line counts checking torrents apart from downloading ones. (#304)
- **The plan's window at length:** the group's heading stays at the top as its rows scroll, a
  scrollbar shows, and the totals sit by the buttons, live as you untick ("26 ticked: 18
  locates, 8 removes"). The add-back list has **add back all**. (#305)
- **`errors` for missing files** says `missing-files` on every engine and offers `locate`
  (`fix.do`), not a move. A torrent whose folder is on a drive that isn't mounted says so: plug
  it in, then recheck. (#299, #300)

### Fixed

- A refused plan line names every torrent it refuses, with why, not only its first; the dry
  run's summary prints once, and a locate's count says files. (#303)
- A line that Settings allowed while the plan's window was being prepared ran before the person
  answered; now nothing runs until they do. (#305)
- After a server restarts, omaseed sees it again within a second or two, not up to 10 s later;
  a server that stays down is still tried no more than every 10 s. (#306)

## v0.17.0 — 2026-11-22

### Added

- **Agents may act, as far as you let them.** Settings › General › Agents has four lines:
  **Reads** (on or off), **Fixes** (retry, start-here, recheck, reannounce, pause, resume,
  dismiss, locate: off, ask or allow), **Moves** and **Remove** (off or ask, never allowed
  without asking). Everything that acts is off until you turn it on, and the row's last line
  says what an agent last did or was refused. (#291)
- **`omaseed do <action> <hash…>`** runs a fix the window offers, through the running omaseed,
  when the row allows it: `do --list` says what it allows now, and `--dry-run` makes every check
  and does nothing. What an agent did says so: the outcome strip and the story end in "· by an
  agent", and the user journal names the agent. Deleting files, renaming, categories and tags,
  adds, settings and servers stay yours; no flag deletes a file. (#292)
- **One window asks you.** When a line says ask, omaseed opens a window of its own with what the
  agent wants to do, to what and where: tab to a button, esc refuses, and nothing happens if
  nobody answers in 2 minutes. `do move --to FOLDER` and `do move-back <id>` always ask, and run
  through the move sheet's own checks. (#293)
- **`do locate <hash…> --to FOLDER`** points a torrent whose files are missing at the folder you
  moved them to, moving nothing, then rechecks it. omaseed first checks that every file is there
  at its size, and says what it found when they aren't. (#294)
- **`do remove <hash…>`** takes off the list a torrent whose files are gone, and never its
  files: omaseed refuses while the server doesn't say they're gone or it can see any of them on
  disk, and always asks. It keeps each removed torrent for 30 days, so **add back** (on the
  strip, and in the Agents row) puts it back stopped at its old place. (#295)
- **`do --plan FILE`**: a list of actions checked as a whole first (one refused line runs
  nothing), then one window for all of it, each torrent ticked so you can untick some. (#296)
- **`omaseed help agents`** prints deny rules to paste into your coding agent's own settings
  (Claude Code by default; `--for codex|pi|gemini`), filled in with the server omaseed is on:
  omaseed's settings bind only omaseed, and your agent's settings are the wall. (#297)

### Changed

- **The agent skill teaches acting**: when you ask an agent to sort things out, it checks what
  you allow, finds missing files on disk itself, writes a plan, dry-runs it, and asks you once.
  `omaseed do` stays out of the skill's pre-allowed commands, so your agent asks you too.
  `omaseed help do` lists every action. (#297)
- `omaseed moves` prints each landed move's id, which `do move-back` takes. (#293)

## v0.16.0 — 2026-11-21

### Added

- **omaseed's agent guide is a skill.** A short map (the words, the JSON, the exit codes, how
  to make a skin) with three pages an agent reads when the task needs them: `omaseed skill`
  prints the map, `omaseed skill library|skins|files` a page, and `--json` gives either as
  JSON. `omaseed --skill` is another spelling of `omaseed skill`. The same files are installed
  in `/usr/share/omaseed/agents/skill/`. (#286)
- **`omaseed skill link`** links the skill where coding agents look for skills:
  `~/.agents/skills/omaseed` and `~/.claude/skills/omaseed`, and Codex's, pi's, Gemini's and
  Hermes' folders when those are installed, so an agent started anywhere loads it when you ask
  about a download or omaseed's look. `skill status` says which agents have it, `skill unlink`
  takes out only omaseed's links. A folder or a link of yours named `omaseed` is never
  touched, and nothing is linked at start or by the package. (#286)
- **Settings › General › Agents** says whether the skill is linked, and for which agents,
  with **link the skill** or unlink. (#286)
- The package says how to link the skill when it is installed (and on the upgrade to 0.16.0),
  and before it is removed, how to take the links out. (#286)

### Changed

- **`~/.config/omaseed/AGENTS.md` is the skill's map**, about a third of the old guide's size,
  with each page named as the command that prints it; omaseed rewrites it once on the first
  start of this version. The help page's last line and each word's `--json` line point at
  `omaseed skill`. (#286)

## v0.15.1 — 2026-11-20

### Changed

- **`omaseed check <skin>` draws a light and a dark picture.** A skin often breaks in one
  lightness only, so check now draws the demo library under your theme and under a stock
  Omarchy theme of the other lightness (`catppuccin-latte` or `tokyo-night`), as
  `<skin>.light.png` and `<skin>.dark.png`. `--theme NAME` still draws that theme alone. The
  JSON's `pictures` lists each one with its `mode`, `theme`, `picture` and `lifted`, in place
  of the single `theme`, `mode`, `picture` and `lifted`. (#285)
- **The agent guide, from a trial with a fresh agent.** It now sends "why didn't this finish?"
  to `errors` first, says a small `lifted` is omaseed keeping text readable rather than an
  error, maps common wishes (warmer, rounder, denser, a font) to their tokens so agents grep
  `skin.schema.json` instead of reading it whole, clones the drawn skin, and says what `radius`
  and `cut` round. (#227)

## v0.15.0 — 2026-11-20

### Added

- **Skins of your own, made by your coding agent.** Ask it for a look ("make omaseed warmer, and
  rounder"): a skin is a `skin.json` in `~/.config/omaseed/skins/<name>/`, data only (grounds,
  lines, cuts, rounding, fonts, label voices, densities, glyphs), drawn in your Omarchy theme's
  colours with text kept readable. Settings › Appearance › Skin lists yours on a second line,
  with **open folder**; saving the drawn skin repaints the window, and a yellow line says what
  was left at Omarchy's or why the skin isn't drawn. (#221, #222)
- **`omaseed skin list`, `skin clone <from> <name>` and `skin use <name>`.** List every skin and
  whether it reads; start one from a copy of a built-in or of yours (an existing name is never
  touched); draw one in the open window and keep it, or save the choice when omaseed isn't
  running. `omaseed skin use omarchy` is the way back. (#223)
- **`omaseed check <skin>`**: what a skin reads and drops, what it needed lifted to stay
  readable, and a picture of a fixed sheet on invented torrents in your theme
  (`--theme NAME` for another), saved under `~/.cache/omaseed/check/`. No window, no D-Bus, no
  server. Exit 1 when the skin doesn't read, 5 when a file can't be written. (#224)
- **The agents' guide has a skins part**, and `~/.config/omaseed/skin.schema.json` beside it
  lists every token, its range and Omarchy's value, for an editor and for agents. (#225)
- **omabox checks a skin under every theme** in a desktop nobody sees:
  `/usr/share/omaseed/agents/skin-check.sh`, a scenario for `omabox check run`; omabox is an
  optional dependency, and `check` names it when it isn't installed. (#226)

### Changed

- Console's `skin.json` names its faces by skin (`"Plate": "console"`), as user skins do; the
  same faces are drawn.
- A Settings row's yellow warning line is read out by screen readers.

## v0.14.0 — 2026-11-20

### Added

- **Ask omaseed from a terminal, or let your coding agent ask.** `omaseed status`, `errors`,
  `log` and `moves` ask the running omaseed about your library: the server and what it is
  doing, every torrent that needs you with why and its fix, qBittorrent's log (warnings and
  worse; `--level`, `--lines`, `--since`, `--torrent`), and the move running and the last ones
  that landed, with what a move back would do. A few lines in the window's words, or one JSON
  object with `--json`; `--server NAME` asks about another server where that can be answered.
  They only read, never start omaseed, and keep logins, API keys and passkeys out. Exit codes:
  0 answered, 2 usage, 3 omaseed isn't running, 4 that server can't answer now. `omaseed help`
  and `omaseed help <word>` describe them. (#163)
- **A guide for coding agents.** `omaseed --skill` prints it: the words, their JSON and the exit
  codes. Every start writes it to `~/.config/omaseed/AGENTS.md`, with a `CLAUDE.md` pointing
  at it; a hand-edited `AGENTS.md` (one without omaseed's first line) is left alone. (#163)

## v0.13.1 — 2026-11-20

### Fixed

- **Deluge: an add from the bar widget lands in its label's folder.** With the daemon's move
  when done on, the widget's add went on to the daemon's own folder for finished downloads, as
  the add window's did before v0.13.0. It now goes through the same path as the add window.
  (#278)
- **The add's room names a category's own temp folder.** With a category that has its own
  incomplete folder picked, the first line's note said "qBittorrent's setting"; it now says the
  category's own temp folder. (#280)

## v0.13.0 — 2026-11-20

### Added

- **The story tells filing and places.** The details pane's what happened now has a line,
  in the accent, when a torrent's category, tags or place change: "Put in music, was in
  inbox" or "Taken out of its category" (on Deluge "Labelled", "Taken out of its label"),
  "Tagged A, B", "Untagged C" or "Tags changed" (on Transmission "Labelled", "Unlabelled",
  "Labels changed"), and "Moved to PATH" for a location set in another client, "moved outside
  omaseed", or a move the server made itself, "by its category music · automatic
  management" or "by its label music"; "Will land in PATH" while it waits to finish. Edits
  made outside omaseed say "changed outside omaseed", and a category, label or tag deleted on
  the server says so on every torrent that had it. Edits within ten minutes fold into one
  line (a tag put on and taken off leaves none), omaseed's own seen in the next poll are no
  second line, and a torrent's first minute is its add. Added now names the category it came
  with, not the one it has now. The last-move block says "moved since outside omaseed" when
  a place line came after omaseed's move. omaseed keeps the last ten of each kind per
  torrent, per server, beside the renames. Board 58, DECISIONS C43. (#248)
- **The add window in two columns.** On a screen that holds them, the add window opens about
  1120 px wide: the form on the left, as before, and the torrent on the right, its files at
  full height and **About this torrent** under them (trackers, private, created by and on,
  comment, pieces, the v1, v2 or hybrid hash; a magnet's link says its trackers and hash
  while its wait for the list fills the right side). A torrent of one file gets a one-row list
  with its name, kind and size, renamed there with F2. Where the screen can't hold two
  columns (under 1200 px), for a batch, and with **Settings › Appearance › Add window: one
  column**, it is today's sheet, the files under the form. Board 64, DECISIONS C47 I1, I2,
  I14, I15. (#274)
- **One file pane for the add and details › Files.** Both lists now have the same head and
  toolbar: the torrent's kinds as chips (video, audio, subtitles, images, books, archives,
  disc images, extras, other; "9 videos" with its size), whose word shows only that kind and
  whose box ticks or skips every file of it; the count, or "showing N of M" with `× show
  all` while anything narrows the list; then filter (`/`), sort ▾ (name, size, kind; folders
  first), tree · flat (`T`; flat lists every file once, its folder dim), fold all and hide
  skipped. A kind column says what each file is. Each window keeps its own tree or flat. In
  the narrow docked details, fold all and then hide skipped give way (their keys stay).
  Board 64, DECISIONS C47 I3–I7. (#272, #273)
- **The add's room with a temp folder.** When the server downloads into a temp folder first
  (qBittorrent's temp path or a category's own, Transmission's incomplete folder, Deluge's
  move when done), the free line under Save to becomes two: where it downloads first and
  where it then moves, each with its own meter, free space and colour, and what downloads in
  progress still promise there ("1.2 GB of it still coming for 3 downloads"). On one drive
  the second is a dim rename. On qBittorrent and Deluge a switch sends this torrent straight
  to Save to instead, offered as a link when the temp drive can't hold it; Transmission's
  folder is session-wide, so its line has no switch. The server's own setting never changes.
  Board 64, DECISIONS C47 I8–I12. (#275)

### Changed

- **Folders first.** The add sheet's and details' file lists sort folders before files for
  every sort key, as a file manager does (torrent order stays as it comes). DECISIONS C47
  I4. (#272)

### Fixed

- **Deluge: an add lands in Save to.** With the daemon's move when done on, an add
  downloaded to Save to and was then moved on to the daemon's own folder for finished
  downloads. It now downloads in Deluge's download folder and moves to Save to when done, or,
  with the add's switch off, straight to Save to. (#277)

## v0.12.0 — 2026-11-13

### Added

- **Settings in the palette.** `:` now finds settings too, as a fourth section between
  commands and servers: omaseed's own and those of the server on show, as its engine offers
  them, each with its value and where it lives ("Settings › Appearance"). `enter` on a switch
  flips it and the palette stays open, so several can be changed in one visit; on a choice
  (Skin, Start at login) it lists the options in the palette, `enter` uses one, `esc` goes
  back; on anything else (a number, a path, a setting Settings confirms first) it opens
  Settings on that row. `tab` on any setting shows it in Settings. `/se` and a space narrows
  the palette to settings; `/s` alone now means settings, `/ser` servers, and `ctrl+s` still
  opens on servers. (#266, DECISIONS C42 Z7)

### Fixed

- **A palette row with a long value keeps its title**: the value is cut, not the title.

## v0.11.0 — 2026-11-13

### Changed

- **One palette for commands, servers and torrents.** `:` (or `ctrl+shift+p`) now finds all
  three at once: type, and what matches is listed in sections (commands, servers, torrents),
  each with its count and up to four rows, then an "N more" row that narrows the palette to
  that kind. A chip in the query row says the kind in force: `/` lists the kinds, `shift+tab`
  steps through them, `backspace` in an empty query takes the chip away. `ctrl+k` still opens
  it on torrents and `ctrl+s` on servers, and with nothing typed `:` still lists the commands
  for what is selected. `tab` on a torrent opens its actions and on a server its menu. The
  palette is 560 px wide in every mode. Settings come as rows in a later release. (#265,
  DECISIONS C42)

## v0.10.4 — 2026-11-12

### Fixed

- **Counts read in the singular for one.** "1 commands", "1 names collide", "2 server(s)" and
  the other counted phrases now say "1 command", "1 name collides", "2 servers": omaseed
  carries an English catalogue with each phrase's singular and plural (Qt Linguist), built into
  the app, the base for translations later. (#197, DECISIONS C41)
- **A search link already in your library says so** once you open it: the add sheet fetches
  its .torrent, and the row turns from "likely on disk" to "in your library". (#194)
- **A failed plugin's "the log line" opens the log on that line**, clearing any filter that
  would hide it. (#194)
- **"didn't install" goes when the plugins pane closes**, so reopening it shows a clean list.
  (#194)
- **browse… for a plugin file is offered only where the server reads this computer's files**:
  a qBittorrent on 127.0.0.1 with a path map (in a container) gets the URL install instead.
  (#194)
- **Search asks again after Python is back.** Once qBittorrent had said it can't run plugins,
  enter did nothing; it now searches again, so a server given Python since is searched. (#194)

## v0.10.3 — 2026-11-12

### Changed

- **Marks read at 3:1 on every ground, in every theme.** The progress line, the pulse, the
  ratio track, a selected row's edge, a tile's mark, the cursor's mark and the focus ring now
  lift against the row they sit on, as text already did, so they stay visible on selected and
  hovered rows. The faint ones (a toggle's outline, "only you"'s box, the ratio track below
  1.0, the status line's connecting dot, the console tracker's bar, a web seed's lamp) gain
  only as much strength as they need on the themes where they were too faint, mostly the light
  ones. A mark that already read is unchanged. (#200, DECISIONS C30)

### Fixed

- **The pieces line says what its percent counts.** With files skipped, a finished torrent's
  story read "100 %" beside a bar three-quarters full; it now reads "100 % of wanted", and the
  bar keeps counting pieces. (#189)
- **A narrow files head shortens its long tail first.** "N skipped, SIZE still on disk" gives
  way before the file count and size, and never runs under the filter. (#189)

## v0.10.2 — 2026-11-12

### Added

- **qBittorrent 5.3's backup of .torrent files can be set.** 5.3 replaced the folders for
  copies of .torrent files with its own backup; the qBittorrent settings' Downloads section now
  has its rows on a 5.3 server: back up to a folder, move a finished torrent's backup to
  another, and remove the backup with its torrent. Importing settings leaves the backup's
  folders out with this machine's other folders. (#165)

### Fixed

- **Importing 5.2 settings into 5.3 keeps the email's encryption.** 5.3 replaced the "email
  over SSL" switch with a choice of encryption, so the import used to skip it. It now reads SSL
  on as SMTPS and off as None, and the import sheet says the setting was carried over under
  its new name. (#166)

## v0.10.1 — 2026-11-12

### Fixed

- **A sheet on top keeps the keyboard.** When a sheet closed under another while the window
  was in the background (a magnet handed over from another app, already in the library, so the
  duplicate sheet opened as the add sheet closed), the closing sheet took the keyboard back and
  the first `esc` went to the list. A closing sheet now leaves the keyboard with any sheet
  opened after it. (#192)
- **Long words the add sheet can't read fit its panel.** The "search plugins for “…”" line
  shortens the words in the middle, keeping both ends; a click still searches for all of them.
  (#198)
- **Every menu's footer is read by screen readers**, such as the display menu's "size orders
  the map, the largest first". (#228)

### Changed

- **The empty library teaches its keys on demand.** Its ways in are buttons, each with its
  key in the tooltip and in a badge while alt is held, instead of a painted key column, as the
  sheets have done since v0.5.0. (#191, DECISIONS C24 H10)

## v0.10.0 — 2026-11-12

### Added

- **Torrents in the Omarchy menu, with a switch.** Settings › Appearance › **In the Omarchy
  menu**, after Widget, adds omaseed's block to `~/.config/omarchy/extensions/omarchy-menu.jsonc`
  and takes it away again: **Trigger › Torrents** (`omarchy menu summon torrents`, or type
  `torr` in the menu) with Open omaseed, Add Torrent, Search Torrents, Speeds › (Normal,
  Turtle, Burst, a ✓ on the one in force), Pause Torrents or Resume Torrents, Servers › (with
  two servers or more, written again when the list changes) and Settings. It is off until you
  turn it on: neither the package nor the first run writes the file. omaseed changes only the
  lines between its two marker comments (and adds a comma after your last row if it has none),
  every other byte of the file stays as it was, and a hand edit moves the switch. A `trigger.torrents` row of your own, a file whose last row ends
  in a comment, or no Omarchy menu at all dim the row, saying why. The rows that open the
  window run the new `omaseed --open add|search|settings`, which starts omaseed when it isn't
  running. (#212, #215, #216)

  Thanks to @tempest-chaoscreator, who asked for a switch for the menu's Torrents row
  ([#211](https://github.com/diogochaves/omaseed/issues/211)): this is the answer to it. The
  same report also led to v0.7.0's add window (board 54, DECISIONS C35).

### Changed

- **The first-page Torrents row moved to Trigger › Torrents.** The one-line `"torrents"` row
  the old README had you copy into the menu's file only opened omaseed, which Apps and the
  launcher already do, and sat among Omarchy's own sections. Turning the switch on replaces it
  with the block; `/usr/share/omaseed/omarchy-menu.jsonc` now holds the block for a hand copy,
  and `install-omarchy-extras.sh --menu` writes it. (DECISIONS C36)

## v0.9.2 — 2026-11-12

### Added

- **A Deluge's library moves too.** Settings › Deluge has a last section, **Backup**, with
  the same two rows as Transmission's: **Export NAME's torrents** and **Import torrents into
  NAME**. The export reads the `.torrent` files from the daemon's state folder; when Deluge
  doesn't tell where that is, or this machine can't see it, the row says so at once and
  offers their folder or an export of links. On import a torrent keeps one label, as Deluge
  has one: a qBittorrent's category or a Transmission's first label, in Deluge's spelling
  (`Field Recordings` becomes `field-recordings`); the import sheet lists every name with
  what it becomes or "left behind", counts what Deluge can't keep (tags and further labels,
  a seeding-time or idle limit, an action other than stop or remove at a limit, automatic
  management, an incomplete folder of a torrent's own) and says again in the result. Labels
  the daemon lacks are made first. With Deluge's Label plugin off no label is set: the sheet
  says so before the import and the result counts the torrents that kept none. Links are
  checked once their details arrive, as on Transmission. omaseed's own Backup now links to
  the engine's Backup on every engine that has one. (#88)

## v0.9.1 — 2026-11-12

### Added

- **A library moves into a Transmission.** Settings › Transmission › Backup has its second
  row, **Import torrents into NAME**: a file exported by omaseed on any engine is added
  stopped, checked against the files on disk, and the complete torrents that were started
  start; nothing is moved. From a qBittorrent's file the category becomes the first label and
  the tags the rest. What Transmission can't keep (a seeding-time limit, an action other than
  stop at a limit, automatic management, an incomplete folder of a torrent's own) is counted
  in the import sheet before anything is added, and again in the result. A torrent that was
  saved without its top folder can't be laid out that way on Transmission: it is added, left
  stopped and named. Torrents that come as links are counted apart and checked once their
  details arrive, now or the next time omaseed is on that server. (#88)

## v0.9.0 — 2026-11-11

### Added

- **A Transmission's library moves to a qBittorrent.** Settings › Transmission has a new last
  section, Backup, with **Export NAME's torrents**: every torrent with its folder, labels,
  limits and renames, in one private file. Import that file into a qBittorrent (Settings ›
  qBittorrent › Backup, as before) and the first label becomes the category and the rest
  become tags; the import sheet lists each name as it will be, and what qBittorrent can't
  keep, before anything is added. Transmission keeps its .torrent files on its own disk: when
  omaseed can't see them (a container, another machine), the row says so and takes their
  folder as this machine sees it, remembered for that server, or exports each torrent as its
  magnet link. Importing into a Transmission comes next. (#88)

## v0.8.4 — 2026-11-11

### Fixed

- **Seed history no longer counts a server's whole all-time total as one minute's upload.**
  When omaseed reconnected within seconds of a qBittorrent restart, qBittorrent answered with
  no all-time totals yet, and the next answer's whole total went into the history as if it had
  all been uploaded in that minute. Such an answer is now left out, and an amount no connection
  could carry in the time is never counted. A history that already holds such an hour is
  repaired the next time omaseed opens it: the hour takes the level of the hours around it,
  its day gives up the difference, and both are drawn as a gap. (#256)

## v0.8.3 — 2026-11-11

### Changed

- **A retry that fails again stays quiet.** When omaseed starts a torrent in error (`p`, retry,
  the actions menu, the selection bar, the bar widget or the tray) and it fails again with the
  same error before it has worked, no second "stopped with an error" notice goes: the row and
  its story already say it. A different error, or one after the torrent worked again, still
  notifies. (#255)

## v0.8.2 — 2026-11-08

### Fixed

- **Free the space frees files qBittorrent was holding.** Right after a misclick on a stopped
  torrent, qBittorrent keeps the files it made open, so freeing starts and stops the torrent
  once to make it let go. The stop went out right behind the start, and when it reached
  qBittorrent before the start had taken effect it stopped nothing: the files stayed, "open in
  qBittorrent". Now the stop waits until the torrent reads as started. (#210)

## v0.8.1 — 2026-11-07

### Fixed

- **A rename shows in the row at once.** The strip and the torrent's story said the new name
  as soon as the server took it, but the row and the details' header kept the old one until
  the next refresh, up to a second and a half later (five with the window hidden). (#249)
- **No more "QString::arg: Argument missing" in the journal.** A torrent whose story had a
  move made with one other torrent logged that warning on every refresh while its details
  were open. What it showed was right. (#250)

## v0.8.0 — 2026-11-06

### Added

- **Transmission.** omaseed drives Transmission 4.1 and later as well as qBittorrent: the
  library, details, adding with labels and a folder, renaming, moving, labels, limits, turtle
  and its clock, errors in Transmission's own words, the seed console, the tray and the
  widget. What Transmission can't do over its RPC is left out instead of offered and failing:
  categories, a magnet's files before the add, super seeding, first and last pieces first,
  automatic management, adding or banning peers, editing web seeds, the log, search, creating
  a torrent and the qBittorrent backups. Its key says so once in the status line, and the `?`
  sheet's last line names them. A daemon older than 4.1 is refused in words that say why.
  (#85)
- **Deluge.** omaseed drives Deluge 2.1 and later (tested on 2.2) through deluge-web, its web
  UI's JSON API: the library, details, adding with a label, a folder and a magnet's files
  read before the add, renaming (the name Deluge shows; the folder keeps its own), moving,
  labels, ratio limits that stop or remove, the queue, errors in Deluge's own words, the seed
  console, the tray and the widget. Labels come from Deluge's Label plugin and take the
  categories' place, lower case as Deluge keeps them; with the plugin off, C says where to
  turn it on. When deluge-web drives no daemon, or knows several, the server sheet asks which
  daemon to use and keeps it with the server; a deluge-web with no daemon reads as a server
  that is down, "no daemon". A move's band shows Deluge's own percent. A move Deluge fails
  pauses the torrent, and only a recheck clears that error, so recheck comes first; a move
  Deluge takes and drops without a word (most often it couldn't make the folder) reads as
  failed, "Deluge didn't move it and doesn't say why", in the strip, the band and the
  torrent's story, and isn't sent again. What Deluge can't do is left out instead of offered
  and failing: tags, turtle (its Scheduler plugin is a weekly grid), time limits, automatic
  management, banning peers, web seeds, the log, search, creating a torrent and the
  qBittorrent backups. Its key says so once in the status line, and the `?` sheet's last line
  names them. Deluge keeps no all-time totals, so the seed console counts them from when
  omaseed began watching, and says so. (#87)
- **Servers know their engine.** Testing an address recognises qBittorrent, Transmission or
  Deluge, and the sign-in follows the engine (a Deluge's one password); first run looks for
  Transmission and Deluge too, one row per engine found. The status line, the rail's tooltip,
  ctrl+s and Settings › Servers name it: "seedbox · Transmission 4.1.3". servers.json moves to
  version 2; an existing one opens unchanged, every server in it a qBittorrent. (#84)
- **Settings › Transmission.** A Transmission's own settings, in qBittorrent's sections: speed
  and turtle, discovery and privacy, connection with its port test, seeding, queue, downloads.
  With a qBittorrent and a Transmission both saved, each keeps its group in Settings; the
  other's sections say whose they are and switch there. (#86)
- **Settings › Deluge.** A Deluge's own settings, from its core.conf, in the same sections:
  speed, discovery and privacy, connection with its port test, seeding, queue, downloads; then
  Plugins, which says which of Deluge's plugins are on (Label for the labels, Scheduler, the
  others). Turning a plugin on or off stays in Deluge's own preferences. (#87)
- **A walk for Transmission.** `scripts/dev/test-server.sh start --transmission` runs a
  throwaway daemon on :8085, and `scripts/dev/transmission-walk.sh` adds, renames, moves,
  labels and deletes on it in an omabox, checked on the daemon and on disk. (#85)
- **A walk for Deluge.** `scripts/dev/test-server.sh start --deluge` runs a throwaway deluged
  behind deluge-web on :8086, and `scripts/dev/deluge-walk.sh` picks its daemon, adds, reads a
  magnet's files, renames, labels, sets a ratio limit, moves (with Deluge's percent, one it
  drops without a word, one it fails) and deletes on it in an omabox, checked on the daemon
  and on disk. (#87)
- **The story tells renames.** The details pane's what happened now has a line for each
  rename, in the accent like a move: "Renamed, was OLD" for the torrent's name, "Renamed a
  file" or "a folder" (OLD → NEW), and "Renamed 14 files" for one run of the rename sheet. A
  name changed in another client reads "renamed outside omaseed", timed at the poll that saw
  it; on Transmission, where a rename moves the folder on disk, the line says so. A typo fixed
  within ten minutes stays one line, a rename back to where it began leaves none, and a file
  rename qBittorrent logs as failed takes its line back. omaseed keeps the last ten per
  torrent, per server. Board 56, DECISIONS C38. (#236)

### Changed

- **The welcome** reads "Torrents for Omarchy, powered by qBittorrent, Transmission or
  Deluge"; the install step still offers qbittorrent-nox. (#86, #87)
- **omaseed's backup** carries a qBittorrent's settings only; a Transmission's or a Deluge's
  settings and torrents stay on it, and Settings › Backup says so. (#86, #87)
- **The settings command names the server's engine.** ctrl+shift+, reads "Transmission
  settings" or "Deluge settings" in the palette and the ? sheet on those engines, where
  "qBittorrent settings" was hidden; "qBittorrent settings" on a qBittorrent as before. (#237)

## v0.7.1 — 2026-11-06

### Fixed

- **"qBittorrent" keeps its small q in the details.** The details pane started its sentence
  with a capital, so "qBittorrent stopped it with an error" and "qBittorrent is moving its
  files" read "QBittorrent …". (#232)
- **A move between btrfs subvolumes is a copy.** A subvolume shares its parent's mount point,
  so the Move sheet took a move from one into another for the same drive and promised a rename
  ("nothing is copied"), with no room needed and no time left, while the engine copied every
  file. The sheet now tells drives apart by their device, so such a move reads room on the
  destination and shows its progress like any other copy. (#240)
- **A magnet typed by hand is looked up with its trackers.** The add sheet asked qBittorrent
  for a magnet's files as soon as its hash was typed, before its `&tr=` part; qBittorrent keeps
  the trackers of the first ask, so the files of a magnet whose peers only its trackers know
  never came. A magnet typed a key at a time is now asked about once the typing stops for a
  second; a pasted one still at once. (#241)
- **A move where nothing moved says so.** A one-torrent move that qBittorrent failed after its
  band had shown ended on a green "✓ NAME moved to DEST" over "0 of 1 · 1 failed". A summary
  where nothing moved and something failed now reads red "✕ NAME didn't move". (#242)
- **A move goes out after the server's sheet is saved while it is lost.** Saving the sheet of
  the server omaseed is on restarts its connection; done while the server was lost, the move
  job never heard that it came back, so a move kept "waiting for" the server and was never
  sent, though the list updated again. A move now goes out once the server answers. (#243)
- **The story's times from an earlier day are whole.** The details' story gave its times a
  fixed column, so any time that wasn't today's was cut short: "22 Oct 17…" for 22 Oct 17:26.
  The column now fits the longest time the story writes ("yesterday 09:15", "22 Oct 17:26"),
  measured in its font; a story of today's times keeps its width. (#246)

## v0.7.0 — 2026-11-05

### Added

- **A speed picked outside the window says so.** The bus gains `PickAltSpeed` (off, turtle or
  burst) and the status file `alt.pick`; a pick from the bus, the tray or the widget's ⋯ sends
  a notice once it has taken effect, with what was picked and its limits (and a pointer to
  Settings › qBittorrent › Speed while turtle is still at qBittorrent's defaults). (#214)
- **Torrent added.** An add from the add window (a browser's or file manager's hand-off, the
  tray's or the widget's add) sends a notice once qBittorrent has it: its name, size and
  category, one per torrent when you added several, a merge of trackers into one you already
  have too. A click shows the torrent. Adds made in the main window stay quiet. Its own switch
  is in Settings › Notifications, on by default. (#219)

### Changed

- **Adds from outside open where you are.** A `.torrent` or magnet handed over by a browser or
  file manager, and the add from the tray, the widget's ⋯ or the bus, open the add sheet in a
  small window of its own, floating on the workspace you are on, with focus. The main window
  stays where it was, or hidden. When you were in the main window a moment before, the add
  opens there, as before; first run still holds adds on its page. A plain launch (the
  launcher) still brings the main window up. (#217, #218)
- **Pause Torrents and Resume Torrents, in place of stop all and start all.** Start all
  started every torrent on the server, the ones you had kept stopped on purpose too. Pause
  Torrents stops what is running and remembers exactly those, per server, across a restart of
  omaseed; while a pause is held the row reads Resume Torrents, which starts those again (a
  force-started one comes back forced) and leaves the rest as they were. One row in the tray,
  the widget's ⋯, the window's menu and a server's menu in the rail; it is off while a pause or
  a resume is on its way. The status file gains `paused.count` (`plugin/STATUS.md`); the bus's
  `Invoke` takes `pause` and `resume`, and still `stop-all` and `start-all`, so scripts written
  against them keep working. (#213)

### Fixed

- **"Already in your library" answers the keyboard again.** When it showed alone, after a
  duplicate was handed over or dropped, esc didn't close it and its buttons had no keyboard,
  in the main window as well. (#229)

## v0.6.0 — 2026-11-05

### Added

- **Search has a rail of its own.** On the search view the rail holds what a search is made of:
  your plugins, each ticked or not and with how it answered (a count, still asking, slow,
  failed), a click to leave one out or bring it back; the type to search in; and this
  session's recent searches, a click to ask again. Recent searches stay in memory only and are
  never saved. While the rail is open the plugins and type menus leave the search bar; fold the
  rail (`ctrl+b`) and they come back. (#205)
- **A way to your plugins from search.** "install a plugin…" at the foot of the rail's plugins
  (or "manage plugins…" in the plugins menu with the rail folded) opens Settings › qBittorrent ›
  Search plugins with the install field ready; esc goes back to the search. A plugin turned off
  in Settings shows dimmed, and a click opens its settings. (#205)
- **Clear a search.** The search field ends in "× esc" while it has words or results: a click,
  or esc, clears both and stops any plugin still asking. esc backs out one step at a time: an
  open pane, then the rows, then the search, then the view. (#205)

### Fixed

- v0.5.0 listed a Settings freeze as a known limit; it was already fixed in that release, and a
  check of every other scrolling pane found none like it. (#186)

## v0.5.1 — 2026-11-04

### Fixed

- **An interrupted import starts what it should.** When qBittorrent checks the imported
  torrents one at a time, a complete torrent waiting for its turn could be taken for one with
  nothing on disk and left stopped. The import now waits while any of its torrents is still
  being checked. (#208)
- **A move tidies up after itself.** The folders a torrent's own move leaves empty are removed,
  on the first move and on the move back, up to the folder you moved; a folder that still
  holds anything, a hidden file included, stays, as do every destination and qBittorrent's
  default save path. Only on disks omaseed can see. (#203)
- **The floating action bar is opaque** over the list, in both skins, and so is the outcome
  strip above it. (#202)
- **Search's idle sentence** names the server before its plugins ("asks public's 3 plugins
  that are on"), instead of "that is on on public". (#206)
- The title bar no longer fills the log with "anchors on an item managed by a layout". (#204)

## v0.5.0 — 2026-11-04

### Added

- **The window answers five questions.** The rail now lists what needs you, what is arriving,
  what landed today, what is giving back and what is resting, keys `1`–`5` (`0` is the whole
  library), under the views library, seed, log and search, with the servers and settings at
  its foot. Drag its edge to size it; it folds to a column of icons by itself when the window
  gets narrow, or by hand with `ctrl+b` or the tab on its edge. Right-click a server for its
  menu: switch to it, its alternative speeds, stop or start all, edit, test, open its web UI,
  copy its address. A question asks across the whole library, whatever folder you were in.
  Every state is still in the filter (`is:stalled`) and the `:` palette. (#167, #201)
- **Rows, table or space.** The library can show rows grouped under the five questions, in
  words before numbers ("waiting · no seed", "ready in 3 min"), the table as one sorted list,
  or space: where the space goes, a size map by folder, then torrent. The display tool in the
  title bar or `:` "show as…" picks one, and each folder, category, tag and question remembers
  its own; the tool's menu also sorts, and its word says how ("rows · added"). New installs
  start on rows; an existing install keeps the table. (#168, #201)
- **Details tell the story.** The pane opens on one fact and a sentence, then story · files ·
  swarm · trackers · facts (`1`–`5` while the pane has the keys). The story starts with what
  went wrong or the last move, then what happened to the torrent, newest first, and its lines
  in the log. The size says what skipped files still hold on disk. (#169, #201)
- **Search through your qBittorrent's search plugins.** `ctrl+f` searches with the plugins you
  install on your server (Settings › qBittorrent › Search plugins); omaseed names, ships and
  scrapes no site. Results arrive as each plugin answers, one row per torrent with the other
  copies' trackers folded in, unknown seed counts shown as "?", and a plugin that fails or is
  slow named with the reason. Rows you already have read "in your library" or "likely on
  disk"; adding goes through the add sheet. (#145)
- **Create a torrent from a folder.** "+ add ▾" › create (`ctrl+n`), also from `:` and a
  folder's menu. For anyone, it seeds at once from where the files are and copies the magnet.
  For a private tracker, it fills in the announce from your library (the passkey only ever
  shown as dots), sets the private flag, v1 and the source tag, and saves the `.torrent` for
  the upload without adding it; when you add the site's copy back, omaseed recognises the
  files and seeds it in place without downloading. (#146)
- **Turtle and burst.** qBittorrent keeps one set of alternative speeds; omaseed now gives you
  two presets for it. Turtle is that set, as qBittorrent's schedule and other clients see it;
  burst is written over it for 30 minutes, an hour or until you stop it, and turtle is written
  back after, also when omaseed quits mid-burst. The status line's chip, or the menus'
  alternative speeds row, opens the choice; `A` flips the last one picked; both presets are in
  Settings › qBittorrent › Speed. While one is on, the chip is tinted in its colour and each
  speed reads against its cap ("↓ 290 / 300 KB/s"). (#201)
- **The log has its own rail.** The four levels with their counts, ticked on and off (`1`–`4`),
  the torrents its lines are about, and since when; `/` filters its lines in the title bar, and
  "export log…" saves them as shown. (#201)
- **A second skin, Console.** Settings › Appearance › Skin: Omarchy, Console, or follow the
  desktop (Console while the console desktop's skin is on). The whole window repaints at
  once, no restart. (#171)

### Changed

- **A floating action bar.** Select torrents and a bar floats over the list with the torrent
  menu's own actions, icons and words: stop or start, recheck, move…, category › and tags ›
  (lists that set them for the whole selection), limits…, more › for the rest, delete…, esc;
  narrow, the words go before the icons. The status line stays on the server meanwhile. The
  outcome strip floats above the bar, and its "show" appears only when it brings something
  back into view, and says why. (#167, #170, #201)
- **A title bar instead of the hero.** The title and a sentence name what you are looking at
  ("2 need you · 7 arriving, the next in 3 min"); a picked folder gets "move this folder…".
  The speeds sit beside it, each with its last minute drawn under it (Settings › Appearance ›
  Speeds puts them in the status line instead), and the filter takes the free room when you
  use it, `cat:` and the like on chips. Notices, moves and creations sit in bands under it,
  beside a rail you can still use. (#167, #201)
- **Keys when you ask for them.** Hold alt for badges on every control, the details tabs
  included, read them in tooltips, menus, the palette and `?`. Sheets no longer print key
  lines at their foot; `?` has an "in a sheet" block. Moving the keys between the rail, the
  list and the details shows which one has them. (#167, #170, #201)
- **The omaseed menu** (`ctrl+.` or the mark) grows out of the mark, the version first: the
  tray's rows plus the window's own (seed console, log, commands, keys and help, hide).
  (#167, #170, #201)
- **One look for every sheet and menu.** Sheets share one head and foot, the main button
  filled; the torrent menu has an icon on every row and groups its verbs (run, place,
  transfer, reach, delete), with transfer, queue and copy as submenus, keys on the right and
  the torrent's state in its head. (#170, #201)
- **Settings works as a form.** Tab goes to the next field; each server row ends in a ›, and
  "edit" from its menu (or `e`) opens its form. Picking an API key or a username when signing
  in puts the caret in its field. (#201)
- **Move back brings back the loose files** a folder move carried, under their own tick; a file
  changed at the new place since stays there, and the summary names it. (#201)
- **The surface tint is back**, on the rail only: Settings › Appearance › Surface tint, off,
  4 % or 8 %. (#201)
- **Opaque by default,** like the other apps; Settings › Appearance › Window keeps
  "translucent". (#167)
- **Text reads on every fill.** Selected, hovered, pressed and tinted rows lift their dim and
  coloured words just enough to read at 4.5:1 in every theme, without flattening captions into
  the main text; also inside blocks, on the action bar's buttons and on hovered settings rows.
  (#90, #188)
- **When only adding it again frees the space,** on a hybrid or v2-only torrent, the band, `F`
  and the free sheet say so up front and offer "Add it again…" instead of a free that frees
  nothing. (#169)

### Fixed

- **Adding a magnet before its file list arrives no longer crashes qBittorrent 5.3.0.** The add
  sheet holds the add until the list is in, or a minute has passed, and says so. (#193)
- **A base-size change applies at once.** Spacing, column widths, the details pane and the
  rail's "N below" hint follow the shell's base size (or Appearance's) without a restart.
  (#156, #184)
- **The rail's group headings** no longer show the hover fill when nothing hovers them, and their
  fill no longer cuts against the line above. (#187, #201)
- **Switching servers no longer flashes red**: the dot reads "connecting" until the server
  answers. A server just added shows its torrent count at once. (#201)
- **Tooltips** are opaque, as wide as their words, and no longer stay on screen after `ctrl+b`.
  (#201)
- **A narrow window** keeps room for the names: no words drawn over others, the category, time
  and state giving way first. (#201)
- **A sheet could freeze the window** when one of its lines was just short of wrapping (the
  folder Move sheet, on some folders). (#201)
- **A move's long details** in its band show a scroll bar. (#201)

### Known limits

- The floating action bar is see-through over the list; it becomes opaque in v0.5.1. (#202)
- Settings' pane can, in rare window sizes, flip its scroll bar on and off and freeze the
  window. (#186)
- Once a search plugin is installed, the search view has no way to the plugins: add or remove
  them in Settings › qBittorrent › Search plugins. A later release links them from search.

## v0.4.0 — 2026-10-23

### Added

- **Skipped files that still take space.** A file you skip after it was written stays on disk:
  qBittorrent never deletes it. The Files tab now has an "On disk" column, the footer says what
  skipped files hold, and past 1 GiB or 5 % of the torrent a yellow band says so with "Why?".
  **Free the space** (the band's button, `shift+f`, or "free the space…" in the `:` palette)
  stops the torrent, deletes those files, starts it and rechecks, after a sheet that says
  exactly what goes. On a hybrid or v2-only torrent a file that holds downloaded pieces stays
  (a recheck there would leave the torrent short of 100 % for good); the sheet says why and
  offers to add the torrent again instead, which keeps your other files and choices.
- **A big tick waits 3 s, with Undo.** Ticking files that are skipped makes qBittorrent create
  them at full size at once, even on a stopped torrent. A tick that adds more than 1 GiB, or
  wants the whole torrent, now waits 3 s in a band with Undo (`u`) and Send now (`⏎`); a
  misclick undone in time never reaches qBittorrent.
- **Drives that can't hold part of a file.** On ntfs3, exFAT and FAT, a ticked file takes its
  whole size the moment it is wanted. The add sheet and the Files tab say so, check the room
  before a tick is sent (one that doesn't fit always waits), and name files of 4 GiB or more on
  FAT32, with "Skip these".
- **The add sheet names a torrent's extras.** NFO files, samples and adverts get a dim "extra"
  on their row and a line under the tree; they stay ticked, so the torrent seeds whole.
- **Search by words.** The library filter and the Files filter match words in any order and
  ignore the dots, dashes and underscores between them: "big buck bunny" finds
  Big.Buck.Bunny.

### Changed

- **What an action came to shows where you look.** A quick move, a stop, a category, a
  delete… now says how it went in a strip in the selection bar's place, and on the row's own
  status for a moment ("✓ moved · archive"). Done is green for 6 s; a failure is red and stays
  until × or esc, with "details"; several at once are counts ("2 moved, 1 didn't"). The footer
  keeps its counts and keys.
- **Picking several rows with the mouse shows how.** A □ at a row's start under the pointer
  adds that row (shift+click adds the range), ■ marks the selected ones, the `?` sheet has a
  "select with the mouse" block, and the selection bar says "ctrl+click add · shift+click
  range" the first three times.
- **A server that is slow is no longer "unreachable".** When qBittorrent takes the connection
  but doesn't reply in time (busy writing to its disk, say), omaseed says it "isn't answering",
  in yellow, with how long it has waited, and "answered again" when it does. A refused
  connection or no route says "unreachable", now in red, with "Is qBittorrent running?".
- **A server's failed test says what to check.** In Settings › Servers, a test that fails is a
  notice under the sheet's title, in plain words ("Nothing answered at 127.0.0.1:8095", then
  what to check), with the technical text under "details", where it used to be one line of
  Qt's words.
- **A finished torrent that never left its incomplete folder says so.** When qBittorrent
  can't move a finished torrent out of its incomplete folder (the destination full), it keeps
  seeding from there in no error state. omaseed now marks the row "move failed", in red, and
  General says where the files never arrived, why (from qBittorrent's log), where it is seeding
  from and what partial copies were left, with "show both folders" and "set location…".
- **A stuck move offers a recheck.** When a finished torrent couldn't move because the
  destination was full, its red block now offers `c recheck`: once there is room, the recheck
  moves it, where moving it to the same folder again did nothing.
- **"replace it" for an empty file in a move's way.** When a move's destination already holds
  an empty file that no torrent owns, the Move sheet offers to replace it instead of leaving
  that torrent out.
- **Ready for other engines.** A `servers.json` written by a future omaseed that talks to
  Transmission or Deluge is read and kept as it is; a server of another engine is listed and
  never contacted.
- **Screen readers** hear every field by its name, which rail row and which choices are
  selected, a notice's line before its actions, and nothing of a sheet's background.

### Fixed

- **A magnet clicked while omaseed is closed opens the add sheet.** From a browser or the file
  manager the link was lost on the way in (the app started, with no sheet); it now opens the
  sheet, or says at once that the torrent is already in your list.
- **The library table's Status cells line up.** About one start in eight drew a row's glyph
  and word 4 px to the left.

- **"Skip hash check" works with qBittorrent 5.3.** 5.3 reads the option under a new name and
  silently ignored the old one, so a torrent added with it for files already on disk came in
  at 0 % and had to be checked or downloaded again. omaseed now sends the name the server's
  version reads (both, when it can't tell the version yet).
- **Email encryption can be set on qBittorrent 5.3.** 5.3 replaced the email's "Use SSL"
  switch with a choice of SMTPS, STARTTLS or none; the email rows in the qBittorrent settings
  now offer that choice on a 5.3 server, and keep the switch on 5.2. As before, a setting the
  server doesn't have (such as 5.3's dropped folders for copies of .torrent files) is left out.
- **`omaseed --help`, `--version` and `--theme-roles` work with no display.** Over SSH, in a
  container or in a package check they print and exit, instead of aborting before a word.

## v0.3.3 — 2026-10-22

### Fixed

- **A big torrent's move no longer reads 100 % from its first second.** qBittorrent makes a
  torrent's file at its new place at full length before it copies into it, so the band
  measured the whole size there at once and its bar sat at 100 % for the whole move. It now
  says how long the torrent has been moving, and that qBittorrent doesn't report a single
  move's progress, until it lands.
- **"Added during the move" counts only torrents added during the move.** After moving one
  torrent, the summary could say that dozens were "added during the move" and still at the
  old place: every other torrent saved in the same folder. It now counts only those added
  after the move started.
- **A file already at the destination says what it is.** When a torrent is left out because a
  file with its name is already where it would go, the Move sheet now says what that file is
  and whose: "an empty file no torrent owns" (often what an earlier failed copy left), or "a
  file of 4.2 GB that NAME owns". On a server whose disks omaseed can't see, it says only
  whose it is.
- **A big move's details stay inside its band.** "details" on the summary of a move of many
  torrents listed every one of them down to the bottom of the window, with the details pane
  and the footer drawn over the list. Long details now take at most a third of the window and
  scroll inside it (with the arrow keys, j/k, page up/down, home and end once Tab reaches
  them); the library moves down under them. This holds for every notice with long details.
- **A moved torrent's later trouble is said in plain words.** The move's record said
  "later: missingFiles"; it now says "later: missing files · set location… or recheck it", as
  the table does, and starts where the band's own words end instead of repeating them.

## v0.3.2 — 2026-10-22

### Added

- **A bare info hash works like a magnet.** Paste one into the add sheet or the bar widget's
  popup (ctrl+v), drop it on the window, or run `omaseed <hash>`: a v1 hash (40 hex digits, or
  32 upper-case base32) or a v2 one (64 hex digits), standing alone, is added as the magnet it
  stands for, and the sheet says "from an info hash". It is never taken from the clipboard when
  the sheet opens, since a commit id copied for something else looks the same.
- **A warning when the server has DHT off.** A bare hash names no tracker, so it finds peers
  only through DHT; on a server with DHT off the add sheet says it may never find one.

## v0.3.1 — 2026-10-22

### Fixed

- **A failed move no longer offers to break a hybrid torrent.** After a move where some
  torrents fail, "recheck" leaves out every hybrid torrent (one made for both BitTorrent v1 and
  v2). Its files may be split between the old place and the new, and a recheck would put it in
  an error that only adding it again clears. The sheet lists it as not rechecked, says why, and
  offers "move again" and "move back" to bring its files together; the others are rechecked as
  before. When every failed torrent is hybrid, the sheet says there is nothing to recheck.
- **Share limits work with qBittorrent 5.3.** 5.3 refuses a limits change without a new field,
  so every ratio or seeding-time limit set from omaseed failed there; omaseed now sends it.

## v0.3.0 — 2026-10-22

Moving torrents and whole folders, with a way back. Backups of a qBittorrent's torrents and
settings. Several servers within reach. qBittorrent's log in the window, a command palette, and
a screen reader that can use all of it.

### Added

- **Move a folder.** The rail lists the library's folders. Right-click one (or press the menu
  key on it), or pick it and use the line over the table, to move everything in it: its
  torrents, then the files no torrent owns. Before anything is sent, omaseed checks for room on
  each drive, permission to write, files already at the destination and automatic management.
  It sends the smallest torrents first and follows the move until the last one lands, even on
  a server whose disks it can't see. A band under the top shows how far the move has got, with
  pause and resume. Quitting while a move runs asks first, and a paused move picks up at the
  next start. A summary ends it, with "recheck" and "move back…".
- **Move…** (`m`, which was "Set location"; `:` still finds "set location") moves a selection
  the same way. Its field lists places with "places ▾", ↓ or as you type: where you moved
  things lately, the library's folders and the categories' folders. Torrents from several
  folders go into one folder, or keep their places under a new one. A move that takes a few
  seconds says so in the footer. A longer one gets the band. A move started while another
  runs waits its turn.
- **Move back, later.** The last 20 moves, or 30 days of them, can be undone from a
  torrent's details, the log or the palette ("undo last move"). A torrent goes back only if it
  is still where that move put it. The button says what will happen ("move 46 back · 3 stay").
- **Several servers within reach.** With two or more, the rail keeps the others at its bottom,
  with what omaseed last saw on each. `ctrl+s`, a click on the server's name, the palette, the
  tray's menu and the bar widget all switch between them. The add sheet says which server a
  torrent goes to and can change it. While that server is down, "add when back" sends the
  torrent as soon as it answers.
- **Back up a qBittorrent** (Settings › qBittorrent › Backup). Export its torrents to one
  private file, each with its save path, category, tags, limits, state, renamed files and file
  priorities. On import, omaseed moves save paths to where the files are now, checks every
  torrent against the disk and starts only the complete ones. Export its settings, categories,
  tags and RSS rules to a readable file with no password in it. An import shows only what
  differs and changes nothing until you apply. You can also copy settings straight from
  another server. omaseed's weekly copies now carry each server's qBittorrent settings, and
  the file manager shows both kinds of backup with omaseed's icon.
- **qBittorrent's log**, as a third face beside the library and the seed console (`~`). It is
  followed live. `1`–`4` pick the levels, `/` filters by words, `w` jumps to the next warning
  and `y` copies. `enter` goes to a line's torrent, and `t` shows that torrent's lines alone.
- **Failures qBittorrent only logs are shown.** When qBittorrent accepts a move or rename and
  then can't do it, General opens with a yellow block: what didn't happen, why, where the files
  are and how to fix it. The HTTP sources tab shows what the log says about each URL. Settings ›
  Downloads says when the last copy of a `.torrent` file failed.
- **A command palette**: `:` or `ctrl+shift+p` runs any command by name and shows its key. A
  command that can't run says why. The last five you ran come first.
- **A magnet's files before it downloads** (qBittorrent 5.2). The add sheet asks for the
  magnet's file list, so you can untick and rename files as for a `.torrent`. For a magnet from
  a private tracker your library knows, the sheet tells you to use the site's `.torrent`
  instead.
- **Burst and turtle.** Alternative limits that are faster than your normal ones are called
  burst, in green. Slower ones are called turtle. With qBittorrent's schedule on, the chip says
  until when, and after `A` the footer says how long the toggle really lasts. Settings › Speed
  has a "nights" preset and says what the schedule will really do.
- **Resizable columns**: drag a header's edge, or double-click it to fit. Widths are kept per
  server.
- **Screen readers can use omaseed**: the window and the bar widget. Every row, control and
  piece of text can be found. Controls are named by what they do, not by a glyph or a key, and
  pressing one does what a click does. The bar widget reaches a screen reader once the shell
  runs on Quickshell 0.3.2 or later.
- The bar widget's popup has omaseed's menu behind ⋯ (`ctrl+.`), the one the tray shows. Its
  server line switches servers.
- Optional, both off by default: rows that are uploading can pulse (Settings › Appearance), and
  a weekly recap can arrive on Sunday evening (Settings › Notifications).
- `omaseed --quit` quits the running omaseed cleanly. `omaseed --theme-roles` prints the theme's
  colours as omaseed draws them, for contrast checkers.

### Changed

- An errored torrent can be stopped: `p`, the actions menu and the selection bar stop it, so a
  retry that only fails again comes to an end. `e` retries. A stopped errored torrent reads
  "stopped" in red, even when it was stopped from qBittorrent's Web UI.
- Text reads at 4.5:1 against the window in every theme (WCAG AA): captions, links, state
  words and coloured glyphs. A colour that falls short is shifted just enough, and the rest are
  kept exactly.
- When a server stops answering, a band names it in plain words ("private didn't answer"),
  says what omaseed does next and offers "retry now", "edit login" or "switch server". A
  refused sign-in is no longer called "unreachable" or retried by itself.
- A failed action says what didn't happen in one sentence in the footer, with qBittorrent's own
  text under "details".
- Settings says whose settings each part is. The qBittorrent group's server name is a select.
  Servers says "in use" instead of "default". A new server is tested before it is saved.
  Appearance has one row for "In the bar: widget · tray icon · both · none".
- After a move, "recheck" starts again only the torrents that were running before it.
- In the Files tab, a click on a half-ticked folder unticks it, and the next click brings back
  exactly what was wanted before. Files that were never wanted stay skipped.
- On Omarchy 4.5, notices show sentence-case buttons, and reduced motion also follows
  Hyprland's animations. The bar widget matches the bar's icons and labels, can sit in any of
  the bar's sections and answers `omarchy-shell` commands faster. Omarchy 4.0.x behaves as
  before.
- The bar widget's popup is built the first time it opens, not at shell start-up. Its server
  line drops the qBittorrent version before it would cut the server's name.

### Fixed

- First run reads the Web UI's port from a qBittorrent 5.3 profile instead of offering 8080.
- omaseed quits cleanly on a logout, a shutdown or `kill`, and saves what it writes on quit.
- "A file name isn't allowed on this disk" is shown only when the name really is one, and not
  for a disk that refused to open a file.
- Adding torrents one after another: each one shows in its sorted place at once. The sheet
  closes on qBittorrent's OK, and a second press no longer sends the torrent twice.
- Move and set location refusals name the folder that couldn't be written. They no longer look
  like a refused sign-in.
- Turning on automatic management, or changing the category, for a torrent that shares files
  with another one asks first instead of moving the files out from under the other torrent.
- A rename no longer overwrites a file on disk that belongs to no torrent.
- Restoring a backup puts each server's table layout back on the right server and shows it at
  once.
- Importing exported v2 or hybrid torrents whose files share content no longer fails with
  "unknown (415)": omaseed repairs what qBittorrent's own export breaks.
- The log keeps omaseed's own lines in time order. The rail's cursor is drawn only while the
  rail has the keys.

For contributors: walks for every flow in an omabox, a visual baseline check, and
`scripts/dev/move-library.sh` (see `docs/TESTING.md`).

## v0.2.0 — 2026-10-13

### Added

- An errored torrent says why. qBittorrent's API never gives the reason, so omaseed reads it
  from qBittorrent's own log and ties each line to its torrent. General then opens with what
  went wrong in plain words ("Can't write to its save folder", "The disk is full"),
  qBittorrent's own words, the folder, and the actions that fix it: set location, try again,
  recheck. The table's status reads the short cause ("no access", "disk full") instead of
  "error". A torrent whose files are gone says where qBittorrent looked.
- A notice when a torrent stops with an error, with the reason; a click shows it. It has its
  own switch in Settings › Notifications.

### Changed

- Each release ships a prebuilt package, so omaseed installs with one line and no build:
  `curl -fLO https://github.com/diogochaves/omaseed/releases/latest/download/omaseed-x86_64.pkg.tar.zst && sudo pacman -U omaseed-x86_64.pkg.tar.zst`.
- `p` on an errored torrent starts it, which makes qBittorrent try again, instead of stopping
  it.
- Everything works with the mouse as well as the keys. Every list follows one set of click
  rules: a click picks a row, ctrl+click adds or removes one, shift+click selects a range
  (ctrl+shift+click adds the range), a click on empty space clears the selection, a
  right-click outside the selection acts on that row alone, and clicking away from a rename
  keeps it.
- The Files tab takes ctrl+click and shift+click, and a right-click on a file outside the
  selection acts on that file (priority and rename used to act on the old selection).
- The Trackers, Peers and HTTP sources tabs have right-click menus (add, remove or ban,
  reannounce, copy).
- Text fields have a right-click menu (cut, copy, paste, select all) and take a click anywhere
  in their box.
- Menus taller than the window are cut to it and scroll, so the actions menu's last rows
  ("open folder", "delete") can be clicked on a short window.
- Key hints that name a safe action are clickable: "esc" in a sheet's head or a filter,
  "enter apply" in the tag palette, "esc clears the filter" and "0 shows all statuses" when
  nothing matches, the "?" in Settings.
- The help sheet's command rows, the jump palette's `tab` actions (right-click), a ratio
  ladder dot in the seed console, About's repository link and first run's "✓ server" step all
  answer a click; the wheel scrolls Settings, first run and every details list, and steps
  through folded Settings tabs.
- Tooltips name the keys of the add, settings and help buttons, and show the full text of
  cut-off names in the table, rail, details, seed console and settings.
- A double-click on a torrent opens its details; a ✕ on the selection bar clears the
  selection; a right-click on a column header opens the columns palette; the mouse's back
  button steps back like `esc`, and a middle-click adds or removes a row from the selection.
- While the pointer is over the torrent table, its rows hold their order (values still
  update), so a click lands on the torrent you aimed at; leaving it sorts again.
- Dragging files over the window shows "drop to add".
- Trackers, Peers and HTTP sources select several rows: remove several trackers or HTTP
  sources, ban several peers, or copy them all at once.
- In the Files tab a folder folds on its arrow or a double-click; a plain click selects it.
  A third click on the sorted column goes back to the torrent's own order.
- A server can be made the default by mouse: a button in its sheet, or its row's right-click
  menu in Settings.
- A number field steps with the mouse wheel while it has the caret.

### Fixed

- The tag palette could not save tags with the mouse: ticks were applied only on `enter`.
  Clicking `create "x"` now creates the tag and ticks it.
- A click elsewhere while renaming a file left the details pane ignoring every key.
- Settings' own number fields (low-disk threshold, base size, transparency) lost a typed value
  when the caret left them by a click.
- A switch in Settings kept its focus ring after a click.
- Dropping one .torrent from a file manager listed it twice in the add sheet.
- A palette or menu that opened under a resting pointer handed it the cursor.
- The add sheet's "N ticked" line counted torrents already in the library; it now says how
  many the add takes.
- File and folder pickers open as dialogs of the omaseed window, so a portal chooser other
  than GTK's (Strata's, for one) floats over omaseed instead of tiling beside it.
- The add sheet's `add` button takes the files ticked in "In Downloads" (ctrl+click or
  `space`): it reads `add N` and adds them, where it used to do nothing until a row was
  clicked.

## v0.1.0 — 2026-10-10

First release. A native desktop client for one or many qBittorrent servers (5.2 or newer,
with the Web UI on), built for Omarchy and usable on any Linux. omaseed has no torrent
engine of its own: qBittorrent, local or remote, does the transferring.

### The library

- A dense, keyboard-first torrent table: 29 columns to show, hide, reorder and drag, sorting
  that follows live values, inline rename, multi-select with a selection bar, and `?` for
  every key.
- A rail of filters by status, category, tag, tracker and server; a filter field with
  wildcards; jump, category, tag, sort and column palettes.
- A details pane docked right or below, or folded to a one-line strip: General (with a
  pieces bar), Files, Trackers, Peers and HTTP sources.
- Files: pick and skip files by ticking them, set priorities, hide skipped files, rename one
  file or many at once with find and replace, open or reveal them.
- Every torrent action qBittorrent offers: start, stop, force start, recheck, reannounce,
  category, tags, automatic management, set location, share and speed limits, queue order,
  copy a magnet, hash or name, and delete with or without its files.
- Deleting or moving data that another torrent also uses asks first and says which ones.

### Adding torrents

- omaseed opens `magnet:` links and `.torrent` files when you let it, takes them from the
  clipboard, drag and drop, the file picker or the newest `.torrent` files in Downloads,
  and can add several at once with one set of options.
- The add sheet shows the file tree to tick, rename and prioritise, the free space where it
  will save, and files already on disk that it can seed from (cross-seeding).
- A torrent already in the library is spotted before it is added; its new trackers can be
  merged into the one you have (public torrents only).

### The seed console

- A second face of the main window for what you give back: upload today and over time,
  ratios on a ladder, a year of seeding days, the torrents you keep alive and the trackers
  you seed to. omaseed keeps that history itself, since qBittorrent does not.

### Omarchy

- Follows the Omarchy theme live, every bundled theme and the light ones, with its fonts,
  base size, transparency and Hyprland's window rounding.
- A bar widget, `Omaseed`, ships with the app: speeds and activity in the bar, and a popup
  to add torrents, switch alternative speeds and see your share and what finished. First run
  offers it; Settings › Appearance turns it on and off; `omaseed --install-bar-widget` adds
  it from a terminal.
- Lives in the tray (hidden while the bar widget runs), starts at login if you ask, and
  sends notifications with actions for finished downloads, a lost or restored server and a
  disk running low.

### Servers and settings

- First run finds a local qBittorrent (or offers to install one) and signs in with a cookie
  login, an API key or none.
- Several servers, switched from the rail, the hero or the tray; passwords and keys go to
  the system keyring.
- HTTPS with a self-signed certificate: omaseed shows its fingerprint and trusts it once
  you say so.
- qBittorrent's own settings, edited inside omaseed's settings.
- omaseed backs itself up (servers, settings, its seed history), restores from a backup,
  and keeps weekly copies on its own.

### Known limits

- Keys cannot be rebound yet.
