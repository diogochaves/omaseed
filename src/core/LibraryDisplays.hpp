#pragma once

// LibraryDisplays — which display shows the library in each scope (board 46 H4, DECISIONS
// C24): rows (grouped under the five questions), table (one sorted list) or space (board 51
// D12 a, DECISIONS C32: a size map by folder, then torrent; it replaced board 46's shelves),
// remembered per scope, folders included. A saved "overview" (the shelves' name) reads as
// space, so a state.json written before keeps its picks.
//
// The library's own display is also what every scope without a display of its own shows
// (#168 assumed 2): picking one in the library changes every scope never set, picking one
// elsewhere sets that scope's only. The library's starts as rows on a new install and table on
// an existing one (H4): an install is existing when its state.json already holds anything
// besides `version` the first time this build reads it (#168 assumed 3); the caller writes the
// decision back at once, so it never flips.
//
// A scope's key (#168 assumed 4): the folder, else the category, tag or tracker, else the
// question, else the library; not per server. Pure Qt Core; `tst_librarydisplays`.

#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVariant>

namespace omaseed::core {

class LibraryDisplays
{
public:
    /// "rows", "table", "space", in the display tool's order.
    static QStringList names();
    static bool isName(const QString &name);
    /// `name` as this build calls it: "overview" and "shelves" (C24's third display, which
    /// space replaced) are "space"; any other name as it is.
    static QString canonical(const QString &name);

    /// The library's key, the scope with no rail filter on.
    static QString libraryKey();
    /// The key a scope is remembered under. `category`, `tag` and `tracker` are the rail's
    /// three-valued filters (an invalid QVariant is unset, "" is the rail's none row);
    /// `question` a TorrentFilterModel::Question; `folder` "" for none.
    static QString scopeKey(int question,
                            const QVariant &category,
                            const QVariant &tag,
                            const QVariant &tracker,
                            const QString &folder);

    /// Whether `state` (the whole state.json, or `{}` when `fileExists` is false) is an
    /// install made before this build: anything in it besides `version`.
    static bool isExistingInstall(const QJsonObject &state, bool fileExists);
    /// The library's display for a first read: table for an existing install, rows else.
    static QString initialLibrary(bool existingInstall);

    explicit LibraryDisplays(const QString &library = QStringLiteral("rows"));

    QString library() const { return m_library; }
    /// The display `scopeKey` shows: its own, or the library's.
    QString displayFor(const QString &scopeKey) const;
    /// Whether `scopeKey` has a display of its own.
    bool hasOwn(const QString &scopeKey) const { return m_scopes.contains(scopeKey); }
    /// Picks `display` in `scopeKey` (canonical() first); false when that changed nothing (or
    /// `display` is not a display's name).
    bool set(const QString &scopeKey, const QString &display);

    /// What Space groups by (DECISIONS C58 SB1): "folder", "drive", "tracker", in the map's
    /// order. One choice for the window, not per scope.
    static QStringList spaceByNames();
    QString spaceBy() const { return m_spaceBy; }
    /// Picks `by`; false when that changed nothing (or it is not one of spaceByNames()).
    bool setSpaceBy(const QString &by);

    /// How Space paints its blocks (DECISIONS C58 SB3): "state" (the default) or "health".
    /// One choice for the window, kept beside spaceBy.
    static QStringList spacePaintNames();
    QString spacePaint() const { return m_spacePaint; }
    /// Picks `paint`; false when that changed nothing (or it is not one of spacePaintNames()).
    bool setSpacePaint(const QString &paint);

    /// `{"library": "rows", "scopes": {"folder:/data/films": "space", …}, "spaceBy":
    /// "folder", "spacePaint": "state"}`.
    QJsonObject toJson() const;
    /// The reverse, each name through canonical(); a missing or unknown library display reads
    /// as `fallback`, unknown scope entries are dropped, a missing or unknown `spaceBy` reads
    /// as "folder" and a missing or unknown `spacePaint` as "state".
    static LibraryDisplays fromJson(const QJsonObject &json, const QString &fallback);

    bool operator==(const LibraryDisplays &other) const = default;

private:
    QString m_library;
    QHash<QString, QString> m_scopes;
    QString m_spaceBy = QStringLiteral("folder");
    QString m_spacePaint = QStringLiteral("state");
};

} // namespace omaseed::core
