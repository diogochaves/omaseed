#include "core/SharedData.hpp"

#include "core/LandingFiles.hpp"

#include <QSet>

#include <algorithm>

namespace omaseed::core {

namespace {

/// A tiny union-find over row indexes, for the groups that share data.
class Groups
{
public:
    explicit Groups(qsizetype count)
        : m_parent(count)
    {
        for (qsizetype i = 0; i < count; ++i)
            m_parent[i] = i;
    }

    qsizetype root(qsizetype i)
    {
        while (m_parent[i] != i) {
            m_parent[i] = m_parent[m_parent[i]];
            i = m_parent[i];
        }
        return i;
    }

    void join(qsizetype a, qsizetype b) { m_parent[root(a)] = root(b); }

private:
    QList<qsizetype> m_parent;
};

/// Sum of `members`' sizes with each connected group counted once, at its largest member: a
/// nested torrent's data is inside its parent's, and equal ones are the same data.
qint64
sizeOnce(const QList<qsizetype> &members, const QList<SharedDataRow> &library, Groups &groups)
{
    QHash<qsizetype, qint64> largest;
    for (const qsizetype i : members) {
        const qsizetype r = groups.root(i);
        largest[r] = std::max(largest.value(r, 0), library.at(i).size);
    }
    qint64 total = 0;
    for (const qint64 size : std::as_const(largest))
        total += size;
    return total;
}

/// Two torrents in one place, with what their paths there say; None isn't kept.
struct Meeting
{
    SharedData::Relation relation;
    const SharedDataRow *a;
    const SharedDataRow *b;
};

QString absolutePath(const SharedDataRow &row, const QString &name)
{
    return SharedData::normalize(SharedData::normalize(row.savePath) + QLatin1Char('/') +
                                 SharedData::normalize(name));
}

/// Where `row`'s files are: the server's paths, and where this machine has them.
QSet<QString>
pathsOf(const SharedDataRow &row, const QStringList &names, const SharedData::PlaceOf &placeOf)
{
    QSet<QString> paths;
    paths.reserve(names.size());
    for (const QString &name : names) {
        const QString path = absolutePath(row, name);
        paths.insert(path);
        if (const QString place = placeOf ? placeOf(path) : QString(); !place.isEmpty())
            paths.insert(place);
    }
    return paths;
}

/// Which of `row`'s files (by index) are among `paths`; the first alone with `first`.
QList<qsizetype> filesOf(const SharedDataRow &row,
                         const QStringList &names,
                         const QSet<QString> &paths,
                         const SharedData::PlaceOf &placeOf,
                         bool first)
{
    QList<qsizetype> found;
    for (qsizetype i = 0; i < names.size(); ++i) {
        const QString path = absolutePath(row, names.at(i));
        if (!paths.contains(path)) {
            const QString place = placeOf ? placeOf(path) : QString();
            if (place.isEmpty() || !paths.contains(place))
                continue;
        }
        found << i;
        if (first)
            break;
    }
    return found;
}

} // namespace

QString SharedData::normalize(const QString &path)
{
    QString result = path;
    result.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (result.size() > 1 && result.endsWith(QLatin1Char('/')))
        result.chop(1);
    return result;
}

bool SharedData::isUnder(const QString &path, const QString &parent)
{
    if (parent.isEmpty() || !path.startsWith(parent))
        return false;
    if (path.size() == parent.size())
        return true;
    if (parent.endsWith(QLatin1Char('/'))) // "/" itself
        return true;
    return path.at(parent.size()) == QLatin1Char('/');
}

bool SharedData::hasNoRoot(const SharedDataRow &row)
{
    const QString content = normalize(row.contentPath);
    return !content.isEmpty() && content == normalize(row.savePath);
}

SharedData::Relation SharedData::relate(const SharedDataRow &a, const SharedDataRow &b)
{
    if (a.hash == b.hash)
        return Relation::None;
    const QString ca = normalize(a.contentPath);
    const QString cb = normalize(b.contentPath);
    // A magnet still fetching its metadata has no content yet: nothing on disk to share.
    if (ca.isEmpty() || cb.isEmpty())
        return Relation::None;

    const bool aNoRoot = hasNoRoot(a);
    const bool bNoRoot = hasNoRoot(b);
    const bool sameSave = normalize(a.savePath) == normalize(b.savePath);

    // A torrent without a root folder "contains" its whole save folder by path, so a path
    // test alone would make it share with every neighbour. Beside another torrent in the same
    // save path, only the two file lists can tell.
    if ((aNoRoot || bNoRoot) && sameSave)
        return Relation::NeedsFiles;
    if (ca == cb)
        return Relation::Same;
    // Nested only counts when the outer one has a root of its own: a no-root torrent's
    // content path is a folder it merely saves into.
    if ((isUnder(cb, ca) && !aNoRoot) || (isUnder(ca, cb) && !bNoRoot))
        return Relation::Nested;

    // #397: the same rules on where the paths really are.
    if (a.contentPlace.isEmpty() || b.contentPlace.isEmpty())
        return Relation::None;
    if ((aNoRoot || bNoRoot) && a.savePlace == b.savePlace)
        return Relation::NeedsFiles;
    if (a.contentPlace == b.contentPlace)
        return Relation::Same;
    if ((isUnder(b.contentPlace, a.contentPlace) && !aNoRoot) ||
        (isUnder(a.contentPlace, b.contentPlace) && !bNoRoot))
        return Relation::Nested;
    return Relation::None;
}

bool SharedData::filesOverlap(const SharedDataRow &a,
                              const QStringList &aFiles,
                              const SharedDataRow &b,
                              const QStringList &bFiles,
                              const PlaceOf &placeOf)
{
    return !filesOf(b, bFiles, pathsOf(a, aFiles, placeOf), placeOf, true).isEmpty();
}

SharedData::Result SharedData::find(const QStringList &selected,
                                    const QList<SharedDataRow> &rows,
                                    const QHash<QString, QStringList> &files,
                                    const PlaceOf &placeOf,
                                    const QHash<QString, QList<qint64>> &sizes)
{
    Result result;

    QList<SharedDataRow> library = rows;
    // Each one's other places (alsoAt), as rows of their own.
    QHash<qsizetype, QList<SharedDataRow>> elsewhere;
    for (qsizetype i = 0; i < library.size(); ++i) {
        const SharedDataRow &row = library.at(i);
        if (normalize(row.contentPath).isEmpty())
            continue;
        for (const QString &to : row.alsoAt) {
            if (normalize(to) == normalize(row.savePath))
                continue;
            SharedDataRow there = row;
            there.contentPath = LandingFiles::contentAt(row.savePath, row.contentPath, to);
            there.savePath = to;
            elsewhere[i] << there;
        }
    }
    if (placeOf) {
        QHash<QString, QString> places; // many torrents, few save paths
        const auto place = [&](SharedDataRow &row) {
            const QString save = normalize(row.savePath);
            auto known = places.constFind(save);
            if (known == places.constEnd())
                known = places.insert(save, placeOf(save));
            row.savePlace = *known;
            row.contentPlace =
                row.contentPath.isEmpty() ? QString() : placeOf(normalize(row.contentPath));
        };
        for (SharedDataRow &row : library)
            place(row);
        for (QList<SharedDataRow> &others : elsewhere)
            for (SharedDataRow &row : others)
                place(row);
    }
    // Every place where the two meet.
    const auto meetings = [&](qsizetype i, qsizetype j) {
        QList<Meeting> found;
        const auto look = [&found](const SharedDataRow &a, const SharedDataRow &b) {
            if (const Relation relation = relate(a, b); relation != Relation::None)
                found.append({relation, &a, &b});
        };
        look(library.at(i), library.at(j));
        if (elsewhere.isEmpty())
            return found;
        const auto ofI = elsewhere.constFind(i);
        const auto ofJ = elsewhere.constFind(j);
        if (ofJ != elsewhere.cend())
            for (const SharedDataRow &b : *ofJ)
                look(library.at(i), b);
        if (ofI != elsewhere.cend()) {
            for (const SharedDataRow &a : *ofI) {
                look(a, library.at(j));
                if (ofJ != elsewhere.cend())
                    for (const SharedDataRow &b : *ofJ)
                        look(a, b);
            }
        }
        return found;
    };
    const auto byPathAlone = [](const Meeting &one) {
        return one.relation != Relation::NeedsFiles;
    };

    QHash<QString, qsizetype> indexOf;
    for (qsizetype i = 0; i < library.size(); ++i)
        indexOf.insert(library.at(i).hash, i);

    QList<qsizetype> chosen; // selected rows that are in the library, in selection order
    QSet<qsizetype> chosenSet;
    for (const QString &hash : selected) {
        const qsizetype i = indexOf.value(hash, -1);
        if (i < 0 || chosenSet.contains(i))
            continue;
        chosen.append(i);
        chosenSet.insert(i);
    }

    Groups groups(library.size());
    QSet<qsizetype> outsideSet;
    QSet<QString> missing;

    const auto shares = [&](qsizetype i, qsizetype j) {
        const QList<Meeting> met = meetings(i, j);
        if (met.isEmpty())
            return false;
        if (std::any_of(met.cbegin(), met.cend(), byPathAlone))
            return true;
        const QString &a = library.at(i).hash;
        const QString &b = library.at(j).hash;
        const bool haveA = files.contains(a);
        const bool haveB = files.contains(b);
        if (!haveA)
            missing.insert(a);
        if (!haveB)
            missing.insert(b);
        return haveA && haveB && std::any_of(met.cbegin(), met.cend(), [&](const Meeting &one) {
                   return filesOverlap(*one.a, files.value(a), *one.b, files.value(b), placeOf);
               });
    };

    for (const qsizetype i : std::as_const(chosen)) {
        QStringList outsideOfThis;
        for (qsizetype j = 0; j < library.size(); ++j) {
            if (j == i)
                continue;
            // Each selected pair is settled once, from its earlier member.
            if (chosenSet.contains(j) && j < i)
                continue;
            if (!shares(i, j))
                continue;
            groups.join(i, j);
            if (!chosenSet.contains(j)) {
                outsideOfThis.append(library.at(j).hash);
                outsideSet.insert(j);
            }
        }
        if (!outsideOfThis.isEmpty()) {
            const QString &hash = library.at(i).hash;
            result.sharing.append(hash);
            result.outsideOf.insert(hash, outsideOfThis);
        }
    }

    QList<qsizetype> outsideRows(outsideSet.cbegin(), outsideSet.cend());
    std::sort(outsideRows.begin(), outsideRows.end());
    for (const qsizetype j : std::as_const(outsideRows))
        result.outside.append(library.at(j).hash);

    // Groups made of selected torrents only, through selected-to-selected links: joined
    // again on their own, so an outside sharer does not glue two unrelated ones together.
    Groups insideGroups(library.size());
    for (qsizetype a = 0; a < chosen.size(); ++a) {
        for (qsizetype b = a + 1; b < chosen.size(); ++b) {
            const qsizetype i = chosen.at(a);
            const qsizetype j = chosen.at(b);
            if (groups.root(i) == groups.root(j) && shares(i, j))
                insideGroups.join(i, j);
        }
    }
    QHash<qsizetype, QStringList> byRoot;
    QList<qsizetype> rootOrder;
    for (const qsizetype i : std::as_const(chosen)) {
        const qsizetype r = insideGroups.root(i);
        if (!byRoot.contains(r))
            rootOrder.append(r);
        byRoot[r].append(library.at(i).hash);
    }
    qint64 plainSize = 0;
    for (const qsizetype i : std::as_const(chosen))
        plainSize += library.at(i).size;
    for (const qsizetype r : std::as_const(rootOrder)) {
        if (byRoot.value(r).size() >= 2)
            result.inside.append(byRoot.value(r));
    }

    result.diskSize = sizeOnce(chosen, library, insideGroups);
    result.insideSize = plainSize - result.diskSize;
    result.diskSizeWithOutside = sizeOnce(chosen + outsideRows, library, groups);

    // C85 RC7: what each outside sharer has of the selection's data, once for those that share it
    // among themselves. A pair whose lists aren't known counts as not sharing, as above.
    const auto sharesNow = [&](qsizetype i, qsizetype j) {
        const QList<Meeting> met = meetings(i, j);
        return std::any_of(met.cbegin(), met.cend(), [&](const Meeting &one) {
            return byPathAlone(one) ||
                   filesOverlap(
                       *one.a, files.value(one.a->hash), *one.b, files.value(one.b->hash), placeOf);
        });
    };
    QList<SharedDataRow> kept = library;
    Groups keptGroups(library.size());
    for (qsizetype n = 0; n < outsideRows.size(); ++n) {
        const qsizetype j = outsideRows.at(n);
        const SharedDataRow &theirs = library.at(j);
        const QStringList names = files.value(theirs.hash);
        const QList<qint64> bytes = sizes.value(theirs.hash);
        QSet<qsizetype> counted;
        qint64 size = 0;
        for (const qsizetype i : std::as_const(chosen)) {
            const SharedDataRow &own = library.at(i);
            const QList<Meeting> met = meetings(i, j);
            if (std::any_of(met.cbegin(), met.cend(), byPathAlone)) {
                size += std::min(own.size, theirs.size);
                continue;
            }
            QList<qsizetype> both;
            for (const Meeting &one : met)
                both += filesOf(
                    *one.b, names, pathsOf(*one.a, files.value(own.hash), placeOf), placeOf, false);
            if (bytes.size() != names.size()) {
                size += both.isEmpty() ? 0 : std::min(own.size, theirs.size);
                continue;
            }
            for (const qsizetype file : both) {
                if (counted.contains(file))
                    continue;
                counted.insert(file);
                size += bytes.at(file);
            }
        }
        kept[j].size = std::min(size, theirs.size);
        for (qsizetype m = 0; m < n; ++m)
            if (sharesNow(outsideRows.at(m), j))
                keptGroups.join(outsideRows.at(m), j);
    }
    result.keptSize = std::min(sizeOnce(outsideRows, kept, keptGroups), result.diskSize);

    for (const SharedDataRow &row : library) {
        if (missing.contains(row.hash))
            result.needFiles.append(row.hash);
    }
    return result;
}

} // namespace omaseed::core
