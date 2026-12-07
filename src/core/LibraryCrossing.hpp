#pragma once

// LibraryCrossing — what a torrents file written by one engine becomes on another
// (docs/57 §5, docs/DECISIONS.md C40 X4, X5; #88).
//
// Pure data: the file's records and the two engines in, the answers the import sheet shows
// out. Nothing here talks to a server or holds words: the kinds are enums and the UI names
// them.
//
// A record holds its grouping in qBittorrent's two fields whatever engine wrote it
// (TorrentsBackup.hpp): a Transmission's labels are its `tags`, a Deluge's one label is its
// `category`. The grouping this file answers with is in that same shape for the target, so
// an importer sends `tags` as a Transmission's labels and `category` as a Deluge's label.
//
// An engine this build doesn't know (EngineKind::Unknown) is read as qBittorrent, as a file
// without an engine is (C40 X1).

#include "core/TorrentShapes.hpp"
#include "core/TorrentsBackup.hpp"
#include "core/engines/EngineKind.hpp"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

namespace omaseed::core {

class LibraryCrossing
{
public:
    /// What a grouping name is on its engine: qBittorrent has a category and tags,
    /// Transmission and Deluge have labels.
    enum class NameKind {
        Category,
        Tag,
        Label,
    };

    /// One record's grouping as the target takes it (C40 X4), in a record's own shape.
    struct Grouping
    {
        QString category;       ///< qBittorrent's category, Deluge's one label; empty: none
        QStringList tags;       ///< qBittorrent's tags, Transmission's labels, in order
        QStringList leftBehind; ///< the source's names the target has no place for
        bool operator==(const Grouping &other) const = default;
    };

    /// What one source name becomes for some of the torrents that carry it.
    struct Outcome
    {
        bool kept = false; ///< false: left behind, `kind` and `name` unset
        NameKind kind = NameKind::Label;
        QString name;     ///< as the target spells it
        int torrents = 0; ///< how many torrents it goes this way for
        bool operator==(const Outcome &other) const = default;
    };

    /// One name of the source, for the sheet's names block. A category and a tag of the same
    /// name are two entries. `outcomes` has one entry per distinct thing the name becomes, in
    /// first-seen order: usually one, two when a Transmission label is the first label of
    /// some torrents (a category on qBittorrent) and a later one of others (a tag).
    struct Name
    {
        NameKind kind = NameKind::Label; ///< on the source
        QString name;
        QList<Outcome> outcomes;
        bool operator==(const Name &other) const = default;
    };

    /// What the target can't keep (C40 X5), in the order the block lists them: by weight
    /// (C62 XC3), torrents that can't be added, then those that get padding or stay stopped,
    /// then those whose unfinished files would be renamed (C64), then names left behind, then
    /// the settings with no counterpart.
    enum class LossKind {
        CantAdd, ///< v2-only, or a hybrid whose padding repeats a name: Transmission refuses it
        HybridPadded, ///< a hybrid with padding, its folder seen here: omaseed writes the padding
        HybridShort,  ///< a hybrid with padding, its folder not seen here: it stays stopped, short
        NoTopFolder,  ///< saved without its top folder: Transmission keeps one, so it stays stopped
        PartialNames, ///< short into a Transmission that names unfinished files .part (C64)
        GroupingNames,    ///< names left behind: Deluge keeps one label
        SeedingTimeLimit, ///< a seeding-time limit: Transmission and Deluge have none
        IdleLimit,        ///< an idle limit: Deluge has none
        ShareLimitAction, ///< the limit's action: Transmission only stops, Deluge stops or removes
        AutoManagement,   ///< automatic management: neither has it
        IncompleteFolder, ///< an incomplete folder of its own: neither has it
    };

    struct Loss
    {
        LossKind kind = LossKind::SeedingTimeLimit;
        int torrents = 0;
        qint64 bytes = 0; ///< HybridPadded: the padding to write, added up; 0 for the rest
        bool operator==(const Loss &other) const = default;
    };

    /// Each record's .torrent shape, by record id (TorrentShapes::read).
    using Shapes = QHash<QString, TorrentShapes::Shape>;
    /// Whether omaseed sees `record`'s save folder (local, or through a path map, C14 E11).
    using Sees = std::function<bool(const TorrentRecord &record)>;

    /// `name` as a Deluge label: lower-case, every run of characters outside `a-z 0-9 _ -`
    /// one `-`, no `-` at either end. Empty when nothing is left ("Field Recordings" →
    /// "field-recordings").
    static QString delugeLabel(const QString &name);

    /// The grouping of `record`, from a file `from` wrote, on a server running `to` (X4).
    /// The same engine both sides: unchanged, nothing left behind.
    static Grouping grouping(EngineKind from, EngineKind to, const TorrentRecord &record);

    /// Every distinct source name in `records`, in first-seen order, with what it becomes.
    static QList<Name> names(EngineKind from, EngineKind to, const QList<TorrentRecord> &records);

    /// What `to` can't keep of `records`, counted in torrents (X5): only the kinds that
    /// count something, in LossKind's order. Nothing when the engine is the same.
    static QList<Loss> losses(EngineKind from, EngineKind to, const QList<TorrentRecord> &records);
    /// The same, with the kinds read from each `.torrent` (C62 XC1, XC2, XC4): counted only
    /// into Transmission from another engine's file, and only for records `shapes` has. A
    /// torrent that can't be added counts under CantAdd alone (it is never sent); one saved
    /// without its top folder under NoTopFolder, never under padding. `sees` unset: no folder
    /// is seen, so every padded hybrid stays short.
    ///
    /// `partialNames`: the target Transmission has "Add .part to unfinished files" on (C64).
    /// Then PartialNames counts, once each, the torrents the run adds that will end their
    /// check short: unfinished at export (`progress < 1`) and every HybridShort one. Never a
    /// link, one that can't be added or one saved without its top folder (Transmission finds
    /// nothing there, so renames nothing). Only into Transmission from another engine's file.
    static QList<Loss> losses(EngineKind from,
                              EngineKind to,
                              const QList<TorrentRecord> &records,
                              const Shapes &shapes,
                              const Sees &sees,
                              bool partialNames = false);
};

} // namespace omaseed::core
