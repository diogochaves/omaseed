#pragma once

#include "core/FileKinds.hpp"
#include "core/TorrentFile.hpp"

#include <QList>
#include <QString>
#include <QVariantMap>

namespace omaseed::core {

/// DECISIONS C57 AX2–AX4: a program in a video's or an album's torrent. Pure: file entries,
/// their FileKinds and their wanted flags in, the rule's answer and its words out. Both file
/// panes show it (AX5) through TorrentFilesModel::programCheck.
///
/// - **Speaks** (AX2) when the torrent's biggest kind by bytes is video or audio (a tie for the
///   biggest: silent) and any file, at any depth, is a program. A game, an app or a disc image
///   never sets it off; a one-file torrent that is itself a program has no video, so no line.
/// - **Words** (AX3): one line over a dim one, "A video with a program inside: PATH, SIZE." /
///   "skip it"; music and several programs in their own words ("skip them"); two are named,
///   three or more name two "and N more". Nothing is said about a size beyond it.
/// - **Skipped**: every program unticked; the line reads "Skipped NAME." / "undo" (several:
///   "Skipped N programs."). Nothing is unticked here (AX4): the person's tick decides.
namespace ProgramCheck {

/// One program of the torrent: its place in the input, its path, its size.
struct Program
{
    int index = -1;
    QString path;
    qint64 size = 0;

    bool operator==(const Program &other) const = default;
};

struct Result
{
    /// AX2: the line is shown.
    bool speaks = false;
    /// "video" or "audio" when it speaks, else "".
    QString content;
    /// Every program in the torrent, in the input's order, whether it speaks or not.
    QList<Program> programs;
    /// The size the headline names: the programs still wanted (every program, once skipped).
    qint64 bytes = 0;
    /// AX3's yellow line and its dim line under it, with the action word ("skip it" / "skip
    /// them"); "" when silent or skipped.
    QString headline;
    QString detail;
    QString action;
    /// Every program is unticked: the skipped line replaces the headline.
    bool skipped = false;
    QString skippedLine;
    QString skippedDetail;
    /// "undo" when skipped, else "".
    QString undo;

    /// The map QML reads: every field above by its name, `programs` as `{index, path, size}`.
    QVariantMap toMap() const;
};

/// The check for `files`, whose kinds are `kinds` (FileKinds::classify) and whose ticks are
/// `wanted`, all three in one order. `files`' paths are below the torrent's folder.
Result check(const QList<TorrentFileEntry> &files,
             const QList<FileKinds::Kind> &kinds,
             const QList<bool> &wanted);

} // namespace ProgramCheck
} // namespace omaseed::core
