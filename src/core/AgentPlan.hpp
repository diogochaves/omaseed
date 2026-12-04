#pragma once

// AgentPlan — an agent's plan for `omaseed do --plan FILE|-` (DECISIONS C50 GT4, GT5; board 67
// §4): the JSON the CLI read and sent as text (the app never opens a path an agent names, PLAN
// Q13), read and checked for its shape here, before the app checks each line as a `do` of its
// own (the gate, GT1's guard, GT2's find, the move's checks).
//
//     { "v": 1, "server": "attic", "lines": [
//       { "action": "recheck", "torrents": ["3f9a1c0e", "a20c55d1"] },
//       { "action": "locate", "torrents": ["71ad02bc"], "to": "/data/shelf-b/recordings" },
//       { "action": "move", "torrents": ["5b17d3f0"], "to": "/mnt/backup", "keepSource": true },
//       { "action": "move-back", "move": "0a1b2c3d" },
//       { "action": "remove", "torrents": ["9c40e7a2"] },
//       { "action": "delete", "torrents": ["5e6f7a8b", "c0ffee12"] },
//       { "action": "top", "torrents": ["d1e2f3a4", "b5c6d7e8"] },
//       { "action": "start", "torrents": ["d1e2f3a4", "b5c6d7e8"] },
//       { "action": "queueing", "queueing": { "on": true, "downloads": 15 } } ] }
//
// Torrents are hashes or 8 or more of their first characters, as `do` takes them (C45 V15),
// never names; `to` belongs to locate and move and they need it; `move` (a landed move's id) to
// move-back; `keepSource` (true or false) belongs to move alone (DECISIONS C61 FT4: the copies
// already there that the line uses keep their source copy); pause and resume take no torrents, nor
// does queueing (C54 QD3), whose `queueing` says on or off and the limits to set (a number 0 or
// more, or "none"). `delete` (C53) is a torrent with its files: torrents that share files go in the
// same line. A `top` or `bottom` line (C54 QD2) keeps its torrents in the order written, the first
// first. A word `do` never runs (C45 V14: rename…) is kept as a line the app answers `never`, so
// the plan is refused, not malformed. Anything else is usage (exit 2). Pure Qt Core.

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace omaseed::core::AgentPlan {

struct Line
{
    QString action;
    QStringList torrents; ///< as given, lower-cased
    QString to;           ///< locate's and move's folder
    QString move;         ///< move-back's move id
    /// DECISIONS C61 FT4: a move line's `"keepSource": true`: the copies already at `to` it
    /// uses keep their source copy (`do move --keep-source`).
    bool keepSource = false;
    /// C54 QD3: a queueing line's {on, downloads, uploads, torrents, ignoreSlow}, each limit
    /// 0 or more or -1 (none); only what was given besides on. Empty on any other line.
    QJsonObject queueing;
};

struct Plan
{
    QString server; ///< "" when the plan names none
    QList<Line> lines;
    QString usage; ///< "" when the plan reads; else the usage words (exit 2)
};

/// The plan's text as the CLI sent it.
Plan parse(const QString &text);

/// One line as Do's options take it (C45 V3): {action, torrents, to, move, keepSource, server,
/// dryRun}.
QJsonObject options(const Line &line, const QString &server, bool dryRun);

/// The ask's groups (GT4 "grouped by action and folder"): lines that ask group by action and
/// folder, each torrent a box of its own; lines the setting already allows group by action
/// alone, their folders said in the group's line. In the order each group first appears.
struct Group
{
    QString action;
    QString to; ///< the asking group's folder; "" for an allowed group
    bool asks = false;
    QList<int> lines; ///< indexes into the plan's lines
};
QList<Group> groups(const QList<Line> &lines, const QList<bool> &asks);

/// DECISIONS C61 FT7: the plan window's group "Use the copies in TO · N", summed once from its
/// move lines' `copies[]` (do move --dry-run's: from, files, bytes, deletes {files, bytes},
/// keeps[], sharedWith[]): "Points 100 torrents at the copies there, rechecks each, then
/// deletes their 1 240 files (812 GB) from FROM, each once it checks. Files no torrent owns
/// stay (31). 3 share their files with torrents that stay: their copies stay."
QString copiesLine(const QJsonArray &copies);

/// "Recheck", "Move back": the action as a group's head starts it.
QString actionTitle(const QString &action);

/// The plan's last line (board 67 §6): "Done: 34 of 35 · by an agent"; #304: with the
/// rechecks its locates and rechecks started, "Done: 27 of 27 · 18 rechecking · by an agent";
/// C56 RF5 (#341): with the torrents its moves left out at their turn, counted out of done,
/// "Done: 821 of 822 · 1 left out · by an agent".
QString outcome(int done, int of, int rechecking = 0, int leftOut = 0);
/// The same without "by an agent", for the plan's strip, which says that itself.
QString doneLine(int done, int of, int rechecking, int leftOut = 0);

} // namespace omaseed::core::AgentPlan
