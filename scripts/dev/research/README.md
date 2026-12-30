# Research reproductions

Scripts that answered a question once and can answer it again: when qBittorrent, libtorrent or
a filesystem changes, run them and compare with what they printed then. Each folder is one
issue, with a README saying what it reproduces, how to run it and what it printed.

| Folder | Question | Issue |
|---|---|---|
| [115-hybrid-recheck](115-hybrid-recheck/) | Why does a recheck after deleting skipped files put a torrent in error? | #115 |
| [116-fs-allocation](116-fs-allocation/) | What does each filesystem do with the files a torrent starts writing? | #116 |
| [117-open-file-move](117-open-file-move/) | Does qBittorrent's move of a finished file fail while someone has it open? | #117 |
| [121-stuck-move](121-stuck-move/) | Once a finished torrent's move into a full disk failed, what makes qBittorrent try it again? | #121 |
| [107-errored-stopped](107-errored-stopped/) | Does the Web API tell a stopped errored torrent from a running one? | #107 |
| [146-torrent-creator](146-torrent-creator/) | What does qBittorrent's torrent creator do through the API, and does a tracker's copy seed from the original folder? | #146 |
| [162-preallocated-move](162-preallocated-move/) | How big is a torrent's file at its new place while qBittorrent moves it? | #162 |
| [151-add-file-prio](151-add-file-prio/) | Are a .torrent's file choices kept when they are set right after a stopped add? | #151 |
| [182-v2-free](182-v2-free/) | Why does freeing a skipped file leave a v2-only torrent short of 100 %, and does adding it again fix it? | #182 |
| [153-engines-board47](153-engines-board47/) | Board 47 §3: Transmission's RPC during a move and its move over a file; Deluge's prefetch through deluge-web and its shared daemon | #153 |
| [234-turtle-window](234-turtle-window/) | Does Transmission's turtle clock run past midnight, and is begin == end a whole day, on a live daemon? | #234 |
| [87-deluge-prefetch](87-deluge-prefetch/) | What Deluge's prefetch gives before an add (files, timing, failure, asked again), and is its diff safe through deluge-web? | #87 |
| [87-deluge-moves](87-deluge-moves/) | What does Deluge show while it moves a torrent, and how does a move fail, in words and without? | #87 |
| [88-engines-backup](88-engines-backup/) | What can Transmission's and Deluge's APIs give an engine-neutral export and take at an import? | #88 |
| [248-story-edits](248-story-edits/) | What does a Deluge label with a folder do to a torrent, and when does qBittorrent's save_path change during a move? | #248 |
| [271-temp-folder](271-temp-folder/) | Board 64: how does each engine take a per-torrent temp folder at an add, what does a qBittorrent category say about its own, and whose free space does `free_space_on_disk` report? | #271 |
| [294-locate](294-locate/) | Can each engine re-point a torrent at a folder that already holds its files, moving, replacing and deleting nothing, and where does it stand before the recheck? | #294 |
| [379-cut-verify](379-cut-verify/) | What does Transmission say about a torrent whose verify was cut short by a stop, a restart or a kill? | #379 |
| [393-cut-import-check](393-cut-import-check/) | What does Deluge do with a torrent whose check, asked by an import, was cut by a restart? | #393 |
| [393-incomplete-folder](393-incomplete-folder/) | Given a save path and an incomplete folder, where does a qBittorrent's check find an unfinished torrent's files? | #393 |
| [393-link-choices](393-link-choices/) | Can a link added to a qBittorrent wait for its details, so its file choices and renames are set before it downloads? | #393 |
| [396-session-totals](396-session-totals/) | Which of Deluge's upload totals outlive a restart of its daemon? | #396 |
| [396-chained-renames](396-chained-renames/) | Is a chained rename refused by qBittorrent when each request goes as soon as the last one is answered? | #396 |
| [402-shared-pair](402-shared-pair/) | Two torrents share a file and the first moved with it: can the second, in error or missing it, be pointed at it and rechecked, and what does it read meanwhile? | #402 |
| [409-link-names](409-link-names/) | An imported link on a Deluge, its details just in: does a pause land before any byte, what says that nothing was downloaded, and what does a rename do to a file already there? | #409 |
| [410-names-already-there](410-names-already-there/) | What does a chained rename do to files that already have the new names, and how can the names go back with no file moved? | #410 |
| [415-point-in-error](415-point-in-error/) | A torrent in error is pointed at its files and rechecked at once: in what order does the check end, and does it run after? | #415 |
| [425-renamed-twice](425-renamed-twice/) | When does qBittorrent log a rename that worked as failed ("File exists")? | #425 |

They talk only to throwaway qBittorrents (the playground on `:8081`, or a profile made with
`scripts/dev/test-server.sh`), the other engines' test servers (`--transmission` on `:8085`,
`--deluge` on `:8086`) and the offline swarm (`scripts/dev/swarm.sh`), never to a real
library. A general tool that came out of this work lives one level up:
`scripts/dev/fastresume.py`, which reads what qBittorrent saved about a torrent.

A new one: a folder named `<issue>-<topic>`, the scripts with their usage at the top, and a
README with the question, the commands, and what they printed (versions included).
