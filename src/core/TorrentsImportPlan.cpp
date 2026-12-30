#include "core/TorrentsImportPlan.hpp"

#include "core/RenameDisk.hpp"
#include "core/TorrentFile.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QTimeZone>

#include <algorithm>
#include <functional>

namespace omaseed::core {

namespace {

/// A folder as rows compare it: '/' separated, without a trailing '/' (but "/" itself).
QString cleanFolder(const QString &path)
{
    QString out = path.trimmed();
    out.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (out.size() > 1 && out.endsWith(QLatin1Char('/')))
        out.chop(1);
    return out;
}

/// `path` lies in `folder` (or is it), at a folder boundary: "/data" holds "/data/x", not
/// "/database".
bool under(const QString &path, const QString &folder)
{
    if (folder.isEmpty())
        return false;
    if (folder == QLatin1String("/"))
        return path.startsWith(QLatin1Char('/'));
    return path == folder || path.startsWith(folder + QLatin1Char('/'));
}

} // namespace

// ---- save paths -----------------------------------------------------------------------------

QString TorrentsImportPlan::mapPath(const QString &path, const QList<PathRow> &rows)
{
    const QString clean = cleanFolder(path);
    int best = -1;
    qsizetype bestLength = -1;
    for (int i = 0; i < rows.size(); ++i) {
        const QString from = cleanFolder(rows.at(i).from);
        const QString to = cleanFolder(rows.at(i).to);
        if (from.isEmpty() || to.isEmpty() || !under(clean, from))
            continue;
        if (from.size() > bestLength) {
            best = i;
            bestLength = from.size();
        }
    }
    if (best < 0)
        return path;
    const QString from = cleanFolder(rows.at(best).from);
    const QString to = cleanFolder(rows.at(best).to);
    QString rest = from == QLatin1String("/") ? clean.mid(1) : clean.mid(from.size() + 1);
    if (clean == from)
        return to;
    return to == QLatin1String("/") ? QLatin1Char('/') + rest : to + QLatin1Char('/') + rest;
}

bool TorrentsImportPlan::covers(const QList<PathRow> &rows, const QString &path)
{
    const QString clean = cleanFolder(path);
    return std::any_of(rows.cbegin(), rows.cend(), [&clean](const PathRow &row) {
        return !cleanFolder(row.to).isEmpty() && under(clean, cleanFolder(row.from));
    });
}

QList<TorrentsImportPlan::PathRow>
TorrentsImportPlan::prefill(const TorrentsBackup::Contents &contents,
                            const std::optional<PathMap> &source,
                            const QString &sourceName,
                            const PathMap &target,
                            const QString &targetName)
{
    QStringList paths;
    for (const TorrentRecord &r : contents.records) {
        for (const QString &p : {r.savePath, r.downloadPath}) {
            const QString clean = cleanFolder(p);
            if (!clean.isEmpty() && !paths.contains(clean))
                paths.append(clean);
        }
    }
    QList<PathRow> rows;
    const auto offer = [&rows, &paths](const QString &from, const QString &to, const QString &who) {
        const QString f = cleanFolder(from);
        const QString t = cleanFolder(to);
        if (f.isEmpty() || t.isEmpty() || f == t)
            return;
        if (std::any_of(rows.cbegin(), rows.cend(), [&f](const PathRow &row) {
                return cleanFolder(row.from) == f;
            }))
            return;
        if (std::none_of(
                paths.cbegin(), paths.cend(), [&f](const QString &p) { return under(p, f); }))
            return;
        rows.append({f, t, who});
    };
    if (source) {
        // The exporting server's remote folders are where this machine sees them; the target
        // sees that place through its own map, or as it is when it has none.
        for (const PathMap::Mapping &m : source->mappings()) {
            if (target.count() == 0)
                offer(m.remote, m.local, sourceName);
            else if (target.coversLocal(m.local))
                offer(m.remote, target.toRemote(m.local), sourceName);
        }
    }
    // A file whose paths are this machine's: the target's map, read backwards.
    for (const PathMap::Mapping &m : target.mappings())
        offer(m.local, m.remote, targetName);
    return rows;
}

QString TorrentsImportPlan::firstRowFrom(const TorrentsBackup::Contents &contents)
{
    const QString fallback = cleanFolder(contents.manifest.savePath);
    QStringList order;
    QHash<QString, int> counts;
    for (const TorrentRecord &r : contents.records) {
        const QString clean = cleanFolder(r.savePath);
        if (clean.isEmpty())
            continue;
        if (under(clean, fallback))
            return fallback;
        if (!counts.contains(clean))
            order.append(clean);
        ++counts[clean];
    }
    QString best = fallback;
    int bestCount = 0;
    for (const QString &path : std::as_const(order)) {
        if (counts.value(path) > bestCount) {
            best = path;
            bestCount = counts.value(path);
        }
    }
    return best;
}

// ---- the journal ----------------------------------------------------------------------------

QString TorrentsImportPlan::Journal::keyFor(const TorrentsManifest &manifest)
{
    return manifest.created.toUTC().toString(Qt::ISODate) + QLatin1Char('|') + manifest.serverUrl +
           QLatin1Char('|') + QString::number(manifest.count);
}

QString TorrentsImportPlan::Journal::pathFor(const QString &serverId)
{
    QString base = qEnvironmentVariable("XDG_DATA_HOME");
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.local/share");
    QString safe = serverId;
    for (QChar &c : safe) {
        if (!c.isLetterOrNumber() && c != QLatin1Char('-') && c != QLatin1Char('_'))
            c = QLatin1Char('_');
    }
    if (safe.isEmpty())
        safe = QStringLiteral("default");
    return base + QStringLiteral("/omaseed/imports/") + safe + QStringLiteral(".json");
}

TorrentsImportPlan::Journal TorrentsImportPlan::Journal::load(const QString &path)
{
    Journal journal;
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly))
        return journal;
    const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
    journal.key = o.value(QStringLiteral("key")).toString();
    const QJsonObject stages = o.value(QStringLiteral("torrents")).toObject();
    for (auto it = stages.constBegin(); it != stages.constEnd(); ++it) {
        if (TorrentsBackup::isTorrentId(it.key()))
            journal.stages.insert(it.key(), it.value().toString());
    }
    const QJsonObject links = o.value(QStringLiteral("links")).toObject();
    for (auto it = links.constBegin(); it != links.constEnd(); ++it) {
        if (TorrentsBackup::isTorrentId(it.key()) && it.value().isObject())
            journal.links.insert(it.key(), it.value().toObject());
    }
    const QJsonObject sending = o.value(QStringLiteral("sending")).toObject();
    for (auto it = sending.constBegin(); it != sending.constEnd(); ++it) {
        const QDateTime at = QDateTime::fromString(it.value().toString(), Qt::ISODateWithMs);
        if (TorrentsBackup::isTorrentId(it.key()) && at.isValid())
            journal.sending.insert(it.key(), at);
    }
    // DECISIONS C64: held off by an import; an unreadable time still holds it.
    const QJsonObject partial = o.value(QStringLiteral("partialNames")).toObject();
    if (partial.value(QStringLiteral("was")).toBool()) {
        journal.partialNamesOff = QDateTime::fromString(
            partial.value(QStringLiteral("at")).toString(), Qt::ISODateWithMs);
        if (!journal.partialNamesOff.isValid())
            journal.partialNamesOff = QDateTime::fromSecsSinceEpoch(0, QTimeZone::UTC);
    }
    return journal;
}

void TorrentsImportPlan::Journal::send(const QString &id, const QDateTime &at)
{
    if (const auto before = sending.constFind(id); before != sending.constEnd())
        earlier.insert(id, *before);
    sending.insert(id, at);
}

bool TorrentsImportPlan::Journal::unsend(const QString &id)
{
    const auto before = earlier.constFind(id);
    if (before == earlier.constEnd()) {
        sending.remove(id);
        return false;
    }
    sending.insert(id, *before);
    return true;
}

bool TorrentsImportPlan::Journal::save(const QString &path) const
{
    if (path.isEmpty())
        return true;
    if (stages.isEmpty() && links.isEmpty() && sending.isEmpty() && !partialNamesOff.isValid())
        return !QFile::exists(path) || QFile::remove(path);
    QJsonObject torrents;
    for (auto it = stages.constBegin(); it != stages.constEnd(); ++it)
        torrents.insert(it.key(), it.value());
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QJsonObject journal{{QStringLiteral("key"), key}, {QStringLiteral("torrents"), torrents}};
    if (!links.isEmpty()) {
        QJsonObject waiting;
        for (auto it = links.constBegin(); it != links.constEnd(); ++it)
            waiting.insert(it.key(), it.value());
        journal.insert(QStringLiteral("links"), waiting);
    }
    if (!sending.isEmpty()) {
        QJsonObject sent;
        for (auto it = sending.constBegin(); it != sending.constEnd(); ++it)
            sent.insert(it.key(), it.value().toUTC().toString(Qt::ISODateWithMs));
        journal.insert(QStringLiteral("sending"), sent);
    }
    if (partialNamesOff.isValid())
        journal.insert(QStringLiteral("partialNames"),
                       QJsonObject{{QStringLiteral("was"), true},
                                   {QStringLiteral("at"),
                                    partialNamesOff.toUTC().toString(Qt::ISODateWithMs)}});
    file.write(QJsonDocument(journal).toJson(QJsonDocument::Compact));
    return file.commit();
}

// ---- the plan -------------------------------------------------------------------------------

TorrentsImportPlan::Plan TorrentsImportPlan::plan(const TorrentsBackup::Contents &contents,
                                                  const Here &here,
                                                  const Journal &journal,
                                                  const GroupingOf &grouping)
{
    Plan p;
    const bool resumes = journal.key == Journal::keyFor(contents.manifest);
    QStringList categories;
    QStringList tags;
    for (int i = 0; i < contents.records.size(); ++i) {
        const TorrentRecord &r = contents.records.at(i);
        const QStringList ids = r.ids();
        const bool present = std::any_of(
            ids.cbegin(), ids.cend(), [&here](const QString &id) { return here.ids.contains(id); });
        if (present) {
            if (resumes && (journal.stages.contains(r.id) || journal.sending.contains(r.id))) {
                p.finish.append(i);
            } else {
                p.skipped.append(i);
                p.skippedBytes += r.size;
            }
            continue;
        }
        if (r.isMagnet()) {
            p.magnets.append(i);
        } else {
            p.add.append(i);
            p.addBytes += r.size;
        }
        if (!grouping)
            continue;
        const LibraryCrossing::Grouping g = grouping(r);
        if (!g.category.isEmpty() && !here.categories.contains(g.category) &&
            !categories.contains(g.category))
            categories.append(g.category);
        for (const QString &tag : g.tags) {
            if (!here.tags.contains(tag) && !tags.contains(tag))
                tags.append(tag);
        }
    }
    p.categories = categories;
    p.tags = tags;
    return p;
}

bool TorrentsImportPlan::isSentAdd(const QDateTime &sent,
                                   const QString &folder,
                                   qint64 addedOn,
                                   const QString &savePath)
{
    // Whole seconds, and Transmission's clock ticks once in one: 2 s early is the same moment. A
    // busy server takes an add late. Clocks further apart than this read as the person's torrent,
    // which is then left alone.
    constexpr qint64 kEarly = 2;
    constexpr qint64 kLate = 120;
    const qint64 at = sent.toSecsSinceEpoch();
    return sent.isValid() && addedOn >= at - kEarly && addedOn <= at + kLate &&
           (folder.isEmpty() || QDir::cleanPath(savePath) == QDir::cleanPath(folder));
}

int TorrentsImportPlan::uncovered(const TorrentsBackup::Contents &contents,
                                  const Plan &plan,
                                  const QList<PathRow> &rows)
{
    int n = 0;
    for (const QList<int> *list : {&plan.add, &plan.magnets}) {
        for (const int i : *list) {
            if (!covers(rows, contents.records.at(i).savePath))
                ++n;
        }
    }
    return n;
}

QString TorrentsImportPlan::incompleteFolder(const TorrentRecord &record,
                                             const QList<PathRow> &rows)
{
    if (record.downloadPath.isEmpty() || covers(rows, record.downloadPath))
        return record.downloadPath.isEmpty() ? QString() : mapPath(record.downloadPath, rows);
    const bool maps = std::any_of(rows.cbegin(), rows.cend(), [](const PathRow &row) {
        return !cleanFolder(row.from).isEmpty() && !cleanFolder(row.to).isEmpty();
    });
    return maps ? QString() : record.downloadPath;
}

int TorrentsImportPlan::incompleteFoldersLeftOut(const TorrentsBackup::Contents &contents,
                                                 const Plan &plan,
                                                 const QList<PathRow> &rows)
{
    const QList<int> sent = plan.add + plan.magnets;
    return int(std::count_if(sent.cbegin(), sent.cend(), [&](int i) {
        const TorrentRecord &r = contents.records.at(i);
        return !r.downloadPath.isEmpty() && incompleteFolder(r, rows).isEmpty();
    }));
}

bool TorrentsImportPlan::renameWouldReplace(const QString &localBase,
                                            const QString &from,
                                            const QString &to)
{
    if (localBase.isEmpty())
        return false;
    const RenameDisk disk(localBase, {});
    return disk.fileTaken(from) && disk.fileTaken(to);
}

namespace {

QSet<QString> namesGiven(const QList<TorrentRecord::Rename> &renamed)
{
    QSet<QString> given;
    for (const TorrentRecord::Rename &rename : renamed)
        given.insert(rename.to);
    return given;
}

/// A file is there under a name the .torrent gives and no rename does: the files haven't their new
/// names yet.
bool underFirstNames(const QList<TorrentRecord::Rename> &renamed,
                     const std::function<bool(const QString &)> &taken)
{
    const QSet<QString> given = namesGiven(renamed);
    return std::any_of(renamed.cbegin(), renamed.cend(), [&](const TorrentRecord::Rename &rename) {
        return !given.contains(rename.from) && taken(rename.from);
    });
}

} // namespace

bool TorrentsImportPlan::chained(const QList<TorrentRecord::Rename> &renamed)
{
    const QSet<QString> given = namesGiven(renamed);
    return std::any_of(
        renamed.cbegin(), renamed.cend(), [&given](const TorrentRecord::Rename &rename) {
            return given.contains(rename.from);
        });
}

TorrentsImportPlan::NamesToSend
TorrentsImportPlan::namesToSend(const QList<TorrentRecord::Rename> &renamed,
                                const QStringList &current,
                                const QString &localBase,
                                bool blind,
                                const QString &unfinished)
{
    RenameRun::Moves moves;
    for (const TorrentRecord::Rename &rename : renamed) {
        // Another name: done already, or not the file it was.
        if (current.value(rename.index) == rename.from)
            moves.append({rename.from, rename.to});
    }
    NamesToSend out;
    QList<int> stuck;
    const QList<int> order = RenameRun::order(moves, &stuck);
    out.refused = !stuck.isEmpty();
    QSet<QString> kept; // the names the refused ones don't give up
    for (const int at : std::as_const(stuck))
        kept.insert(moves.at(at).first);

    const RenameDisk disk(localBase, {});
    const QSet<QString> given = namesGiven(renamed);
    const auto taken = [&](const QString &name) {
        return disk.fileTaken(name) || (!unfinished.isEmpty() && disk.fileTaken(name + unfinished));
    };
    const bool first = underFirstNames(renamed, taken);
    QHash<QString, bool> after; // what the renames before have moved
    const auto there = [&](const QString &name) { return after.value(name, taken(name)); };
    for (const int at : order) {
        const auto &[from, to] = moves.at(at);
        // The file of that name is the other's, unless they are all under their first names.
        const bool anothers = given.contains(from) && (disk.sees() ? there(from) && !first : true);
        if (blind || anothers || kept.contains(to) || (there(from) && there(to))) {
            out.refused = true;
            kept.insert(from);
            continue;
        }
        if (there(from)) {
            after.insert(from, false);
            after.insert(to, true);
        }
        out.moves.append(moves.at(at));
    }
    return out;
}

bool TorrentsImportPlan::startApart(TorrentRecord &record,
                                    const QByteArray &torrent,
                                    const QStringList &localBases)
{
    if (!chained(record.renamed) || localBases.isEmpty() || localBases.contains(QString()))
        return false;
    const TorrentFile parsed = TorrentFile::parse(torrent);
    if (!parsed.isValid() || !parsed.multiFile)
        return false;
    const QString layout = record.layout == QLatin1String("NoSubfolder")
                               ? QStringLiteral("Original")
                               : QStringLiteral("NoSubfolder");
    const QStringList first = TorrentsBackup::namesUnder(parsed, record.layout);
    const QStringList apart = TorrentsBackup::namesUnder(parsed, layout);
    QStringList wanted = first;
    for (const TorrentRecord::Rename &rename : std::as_const(record.renamed)) {
        if (first.value(rename.index) != rename.from)
            return false;
        wanted[rename.index] = rename.to;
    }
    for (const QString &base : localBases) {
        const RenameDisk disk(base, {});
        const auto taken = [&disk](const QString &name) { return disk.fileTaken(name); };
        if (underFirstNames(record.renamed, taken) ||
            std::any_of(apart.cbegin(), apart.cend(), [&disk](const QString &name) {
                // A qBittorrent may add its ending to a file it hasn't whole.
                return disk.fileTaken(name) || disk.fileTaken(name + QStringLiteral(".!qB"));
            }))
            return false;
    }
    QList<TorrentRecord::Rename> renamed;
    RenameRun::Moves moves;
    for (int i = 0; i < apart.size(); ++i) {
        if (apart.at(i) == wanted.at(i))
            continue;
        renamed.append({i, apart.at(i), wanted.at(i)});
        moves.append({apart.at(i), wanted.at(i)});
    }
    QList<int> stuck;
    RenameRun::order(moves, &stuck);
    if (!stuck.isEmpty())
        return false;
    record.layout = layout;
    record.renamed = renamed;
    return true;
}

namespace {

/// The daemon's list told apart by its names alone (FileNumbers): a link has no .torrent.
FileNumbers numbersOf(const QStringList &current)
{
    QList<std::pair<QString, qint64>> listed;
    listed.reserve(current.size());
    for (const QString &name : current)
        listed.append({name, -1});
    return FileNumbers::ofListed(listed);
}

QString choicesNotSet(const TorrentRecord &record, int files)
{
    return QStringLiteral("%1: its file choices were not set: the export has %2, for %3 files")
        .arg(record.name)
        .arg(record.priorities.size())
        .arg(files);
}

} // namespace

void TorrentsImportPlan::fit(TorrentRecord &record, const QByteArray &torrent, QStringList *said)
{
    if (record.isMagnet() || (record.renamed.isEmpty() && record.priorities.isEmpty()))
        return;
    const TorrentFile parsed = TorrentFile::parse(torrent);
    if (!parsed.isValid())
        return;
    const FileNumbers &numbers = parsed.numbers;
    const auto toPadding = [&parsed](const TorrentRecord::Rename &rename) {
        return FileNumbers::isPadding(rename.to) ||
               std::any_of(parsed.padFiles.cbegin(),
                           parsed.padFiles.cend(),
                           [&rename](const TorrentFileEntry &pad) {
                               return rename.to == pad.path ||
                                      rename.to.endsWith(QLatin1Char('/') + pad.path);
                           });
    };
    if (numbers.padded() &&
        std::any_of(record.renamed.cbegin(), record.renamed.cend(), toPadding)) {
        // The record's names are the daemon's first ones, padding and all, as many as there
        // are files. The rest are lost: a file really renamed among those that are there is
        // said, and none is guessed.
        const QStringList under = TorrentsBackup::namesUnder(parsed, record.layout);
        QStringList listed = under;
        for (const TorrentRecord::Rename &rename : std::as_const(record.renamed)) {
            if (rename.index >= 0 && rename.index < listed.size())
                listed[rename.index] = rename.to;
        }
        bool real = false;
        for (int i = 0; i < numbers.files() && numbers.toListed(i) < listed.size(); ++i)
            real = real || listed.at(numbers.toListed(i)) != under.at(i);
        record.renamed.clear();
        if (real && said)
            said->append(QStringLiteral("%1: its files' names were not kept: an older omaseed "
                                        "exported them mixed with its padding")
                             .arg(record.name));
    }
    if (record.priorities.isEmpty())
        return;
    const std::optional<QList<int>> priorities = numbers.toFiles(record.priorities);
    if (!priorities && said)
        said->append(choicesNotSet(record, numbers.files()));
    record.priorities = priorities.value_or(QList<int>());
}

QList<int> TorrentsImportPlan::linkPriorities(const TorrentRecord &record,
                                              const QStringList &current,
                                              QStringList *said)
{
    if (record.priorities.isEmpty())
        return {};
    const FileNumbers numbers = numbersOf(current);
    const std::optional<QList<int>> perFile = numbers.toFiles(record.priorities);
    if (!perFile && said)
        said->append(choicesNotSet(record, numbers.files()));
    return perFile ? numbers.toListed(*perFile) : QList<int>();
}

std::optional<QStringList> TorrentsImportPlan::namesWanted(const TorrentRecord &record,
                                                           const TorrentFile *parsed,
                                                           const QStringList &current)
{
    const QString kOriginal = QStringLiteral("Original");
    const bool link = parsed == nullptr || !parsed->isValid();
    FileNumbers numbers;
    QStringList wanted;
    if (link) {
        // Only the daemon knows the .torrent's names, and only under its own layout.
        if (record.layout != kOriginal)
            return std::nullopt;
        numbers = numbersOf(current);
        wanted = numbers.toFiles(current).value_or(QStringList());
    } else {
        numbers = parsed->numbers;
        wanted = TorrentsBackup::namesUnder(*parsed, record.layout);
    }
    if (current.size() != numbers.files() && current.size() != numbers.listed())
        return std::nullopt; // not this torrent's files: which is which can't be told
    const auto isRenames = [](const QString &name, const TorrentRecord::Rename &rename) {
        return name == rename.from || name == rename.to;
    };
    for (const TorrentRecord::Rename &rename : record.renamed) {
        int file = rename.index;
        if (link && numbers.padded() && !isRenames(wanted.value(file), rename) &&
            isRenames(current.value(rename.index), rename)) {
            // #383: an older omaseed's link numbered its files with the padding.
            if (FileNumbers::isPadding(rename.to))
                continue;
            file = 0;
            while (file < numbers.files() && numbers.toListed(file) != rename.index)
                ++file;
        }
        if (file < 0 || file >= wanted.size())
            return std::nullopt;
        wanted[file] = rename.to;
    }
    if (current.size() == numbers.files())
        return wanted;
    // The daemon counts the padding. It goes where the files' top folder does, or that folder
    // would be two.
    QString top = wanted.value(0).section(QLatin1Char('/'), 0, 0);
    const bool oneTop = std::all_of(wanted.cbegin(), wanted.cend(), [&top](const QString &name) {
        return name.startsWith(top + QLatin1Char('/'));
    });
    QStringList out = current;
    if (oneTop) {
        for (QString &name : out) {
            if (const qsizetype slash = name.indexOf(QLatin1Char('/')); slash > 0)
                name = top + name.mid(slash);
        }
    }
    for (int i = 0; i < numbers.files(); ++i)
        out[numbers.toListed(i)] = wanted.at(i);
    return out;
}

} // namespace omaseed::core
