#include "core/engines/qbt/TorrentsImport.hpp"

#include "core/RenameDisk.hpp"
#include "core/TorrentFile.hpp"
#include "core/engines/qbt/QbtClient.hpp"
#include "core/engines/qbt/QbtEngine.hpp"
#include "core/engines/qbt/QbtTranslate.hpp"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrlQuery>

#include <algorithm>

namespace omaseed::core {

namespace {

/// Busy with its data: checking (or queued for it), loading, allocating or moving.
bool isChecking(const QString &state)
{
    const TorrentPhase phase = QbtTranslate::status(state).phase;
    return phase == TorrentPhase::Checking || phase == TorrentPhase::Loading ||
           phase == TorrentPhase::Moving || phase == TorrentPhase::Allocating;
}

/// A request that may already be done (a category that exists) answers 409: not a failure.
bool fine(const ApiError &error)
{
    return !error.isError() || error.kind() == ApiError::Kind::Conflict;
}

/// torrents/info's rows by hash.
QHash<QString, QJsonObject> byHash(const QJsonArray &list)
{
    QHash<QString, QJsonObject> rows;
    for (const QJsonValue &v : list) {
        const QJsonObject row = v.toObject();
        rows.insert(row.value(QStringLiteral("hash")).toString().toLower(), row);
    }
    return rows;
}

/// A link that came with file choices or renames: qBittorrent can take neither before its details.
/// 1 is every file's own, and qBittorrent has no low (2).
bool hasChoices(const TorrentRecord &record)
{
    return record.isMagnet() &&
           (!record.renamed.isEmpty() || std::any_of(record.priorities.cbegin(),
                                                     record.priorities.cend(),
                                                     [](int p) { return p != 1 && p != 2; }));
}

const QString kStageLink = QStringLiteral("link");

constexpr int kChunk = 100;    ///< hashes per recheck, start or info request
constexpr int kQuietPolls = 3; ///< polls with nothing checking before an unseen one settles

} // namespace

// ---- the plan -------------------------------------------------------------------------------

bool TorrentsImport::crosses(const TorrentsManifest &manifest)
{
    // An engine this build doesn't know is read as qBittorrent (C40 X1).
    return manifest.engine != EngineKind::Qbittorrent && manifest.engine != EngineKind::Unknown;
}

LibraryCrossing::Grouping TorrentsImport::groupingHere(const TorrentsManifest &manifest,
                                                       const TorrentRecord &record)
{
    if (!crosses(manifest))
        return {record.category, record.tags, {}};
    // docs/DECISIONS.md C40 X4: the first label is the category, the rest are tags.
    LibraryCrossing::Grouping g =
        LibraryCrossing::grouping(manifest.engine, EngineKind::Qbittorrent, record);
    // qBittorrent's tags travel as one comma-separated list, so it would split a tag that
    // holds a comma in two: the comma goes as a space.
    QStringList tags;
    for (QString tag : std::as_const(g.tags)) {
        tag = tag.replace(QLatin1Char(','), QLatin1Char(' ')).simplified();
        if (!tag.isEmpty() && !tags.contains(tag))
            tags.append(tag);
    }
    g.tags = tags;
    return g;
}

TorrentsImport::Plan TorrentsImport::plan(const TorrentsBackup::Contents &contents,
                                          const Here &here,
                                          const Journal &journal)
{
    return TorrentsImportPlan::plan(contents, here, journal, [&contents](const TorrentRecord &r) {
        return groupingHere(contents.manifest, r);
    });
}

// ---- the run --------------------------------------------------------------------------------

TorrentsImport::TorrentsImport(QbtEngine *engine, QObject *parent)
    : QObject(parent)
    , m_client(engine != nullptr ? engine->client() : nullptr)
{
    m_pollTimer.setSingleShot(true);
    connect(&m_pollTimer, &QTimer::timeout, this, &TorrentsImport::poll);
}

TorrentsImport::~TorrentsImport() = default;

void TorrentsImport::begin(const Options &options)
{
    m_busy = true;
    ++m_generation;
    m_contents = TorrentsBackup::Contents();
    m_plan = Plan();
    m_options = options;
    m_options.batch = std::max(1, m_options.batch);
    m_outcome = Outcome();
    m_order.clear();
    m_items.clear();
    m_unproved.clear();
    m_late.clear();
    m_byId.clear();
    m_queued.clear();
    m_checking.clear();
    m_seenChecking.clear();
    m_file.reset();
    m_quietPolls = 0;
    m_checkTotal = 0;
    m_adding = false;
    m_linksOnly = false;
    m_step = 0;
    m_next = 0;
    m_journal = Journal::load(m_options.journalPath);
}

void TorrentsImport::start(const TorrentsBackup::Contents &contents,
                           const Plan &plan,
                           const Options &options)
{
    if (m_busy)
        return;
    begin(options);
    m_contents = contents;
    m_contents.records.detach(); // fit() edits them in place, and references to them are held
    m_plan = plan;

    // Another file's unfinished torrents are not this run's; the links waiting for their details
    // stay whatever file they came from (C40 X7).
    const QString key = Journal::keyFor(contents.manifest);
    if (m_journal.key != key) {
        m_journal.key = key;
        m_journal.stages.clear();
        m_journal.sending.clear();
    }

    // The exported queue order first (what qBittorrent queues comes back in that order), then
    // the rest as the file lists them.
    m_order = plan.add + plan.magnets;
    std::stable_sort(m_order.begin(), m_order.end(), [this](int a, int b) {
        const int qa = record(a).queuePosition;
        const int qb = record(b).queuePosition;
        if ((qa > 0) != (qb > 0))
            return qa > 0;
        return qa > 0 && qa < qb;
    });

    m_file = std::make_unique<QFile>(contents.path);
    if (!m_file->open(QIODevice::ReadOnly))
        return fail(QStringLiteral("cannot open %1").arg(contents.path));
    next();
}

int TorrentsImport::linksWaiting(const QString &journalPath)
{
    return int(Journal::load(journalPath).links.size());
}

void TorrentsImport::finishLinks(const Options &options)
{
    if (m_busy)
        return;
    begin(options);
    m_linksOnly = true;
    // Never from inside the call: whoever asked hears `finished` after it returns.
    const int generation = m_generation;
    QMetaObject::invokeMethod(
        this,
        [this, generation] {
            if (live(generation))
                readLinks();
        },
        Qt::QueuedConnection);
}

void TorrentsImport::readLinks()
{
    if (m_client.isNull())
        return fail(QStringLiteral("no server"));
    if (m_journal.links.isEmpty())
        return done();
    const int generation = m_generation;
    auto rows = std::make_shared<QHash<QString, QJsonObject>>();
    const auto ask = [this, rows, generation](const TorrentsInfoQuery &query,
                                              std::function<void()> go) {
        m_client->torrentsInfo(query)->then(
            this, [this, rows, go, generation](const Result<QJsonArray> &r) {
                if (!live(generation))
                    return;
                if (r.isError())
                    return fail(r.error().toString());
                rows->insert(byHash(r.value()));
                go();
            });
    };
    QList<std::function<void(std::function<void()>)>> steps;
    const QStringList ids = m_journal.links.keys();
    for (int at = 0; at < ids.size(); at += kChunk) {
        TorrentsInfoQuery query;
        query.hashes = ids.mid(at, kChunk);
        steps.append([ask, query](std::function<void()> go) { ask(query, go); });
    }
    // A hybrid's link goes by its v1 hash until its details say it has a v2 one: qBittorrent's id
    // for it is then another. Every torrent is asked for, only when one isn't found by its own.
    steps.append([this, ask, rows, ids](std::function<void()> go) {
        if (std::all_of(
                ids.cbegin(), ids.cend(), [&](const QString &id) { return rows->contains(id); }))
            return go();
        ask({}, [this, rows, ids, go] {
            QHash<QString, QString> byV1;
            for (auto it = rows->cbegin(); it != rows->cend(); ++it)
                byV1.insert(it->value(QStringLiteral("infohash_v1")).toString().toLower(),
                            it.key());
            for (const QString &id : ids) {
                if (rows->contains(id))
                    continue;
                QJsonObject entry = m_journal.links.take(id);
                const QString now = byV1.value(id);
                if (now.isEmpty())
                    continue; // removed from the server since
                QJsonObject record = entry.value(QStringLiteral("record")).toObject();
                record.insert(QStringLiteral("id"), now);
                entry.insert(QStringLiteral("record"), record);
                m_journal.links.insert(now, entry);
            }
            go();
        });
    });
    runSteps(steps, [this, rows] { takeLinks(*rows); });
}

void TorrentsImport::takeLinks(const QHash<QString, QJsonObject> &rows)
{
    const int generation = m_generation;
    QList<std::function<void(std::function<void()>)>> steps;
    const QStringList ids = m_journal.links.keys();
    for (const QString &id : ids) {
        const QJsonObject entry = m_journal.links.value(id);
        const std::optional<TorrentRecord> kept =
            TorrentRecord::fromJson(entry.value(QStringLiteral("record")).toObject());
        if (!kept) {
            m_journal.links.remove(id);
            continue;
        }
        const QString stage = entry.value(QStringLiteral("stage")).toString();
        const QJsonObject row = rows.value(id);
        const QString state = row.value(QStringLiteral("state")).toString();
        if (stage == kStageLink &&
            (row.value(QStringLiteral("total_size")).toInteger(-1) < 0 || isChecking(state)))
            continue; // still waiting
        Item item;
        item.index = int(m_contents.records.size());
        item.savePath = entry.value(QStringLiteral("savePath")).toString();
        item.downloadPath = entry.value(QStringLiteral("downloadPath")).toString();
        item.keepStopped = stage == QLatin1String("hold");
        item.inHand = QbtTranslate::status(state).phase != TorrentPhase::Stopped ||
                      row.value(QStringLiteral("downloaded")).toInteger() > 0;
        m_contents.records.append(*kept);
        m_byId.insert(id, item);
        ++m_outcome.finished;
        if (stage != kStageLink) { // an earlier look got as far as its check
            m_checking.append(id);
            continue;
        }
        m_items.append(item);
        if (kept->priorities.isEmpty())
            continue;
        steps.append([this, id, index = item.index, generation](std::function<void()> go) {
            m_client->torrentsFiles(id)->then(
                this, [this, index, go, generation](const Result<QJsonArray> &r) {
                    if (!live(generation))
                        return;
                    if (r.isError())
                        return fail(r.error().toString());
                    QStringList names;
                    for (const QJsonValue &f : r.value())
                        names.append(f.toObject().value(QStringLiteral("name")).toString());
                    TorrentRecord &r2 = m_contents.records[index];
                    r2.priorities =
                        TorrentsImportPlan::linkPriorities(r2, names, &m_outcome.errors);
                    go();
                });
        });
    }
    m_step = 9; // then the check
    runSteps(steps, [this] { followUps(0); });
}

QJsonObject TorrentsImport::linkEntry(const Item &item) const
{
    // What finishLinks needs once the file is gone. The link itself and its trackers stay out: a
    // private tracker's announce URL carries a passkey, and qBittorrent has them.
    TorrentRecord kept = record(item.index);
    kept.magnet.clear();
    QJsonObject json = kept.toJson();
    json.remove(QStringLiteral("trackers"));
    QJsonObject entry{{QStringLiteral("stage"), kStageLink},
                      {QStringLiteral("hash"), kept.id},
                      {QStringLiteral("savePath"), item.savePath},
                      {QStringLiteral("record"), json}};
    if (!item.downloadPath.isEmpty())
        entry.insert(QStringLiteral("downloadPath"), item.downloadPath);
    return entry;
}

void TorrentsImport::setStage(const QString &id, const QString &stage)
{
    if (!m_linksOnly)
        m_journal.stages.insert(id, stage);
    else if (const auto link = m_journal.links.find(id); link != m_journal.links.end())
        link->insert(QStringLiteral("stage"), stage);
}

void TorrentsImport::forget(const QString &id)
{
    if (m_linksOnly)
        m_journal.links.remove(id);
    else
        m_journal.stages.remove(id);
}

void TorrentsImport::cancel()
{
    if (!m_busy)
        return;
    m_outcome.cancelled = true;
    finish();
}

void TorrentsImport::fail(const QString &error)
{
    m_outcome.errors.append(error);
    finish();
}

void TorrentsImport::finish()
{
    m_pollTimer.stop();
    ++m_generation;
    m_busy = false;
    m_outcome.linksWaiting = int(std::count_if(
        m_journal.links.cbegin(), m_journal.links.cend(), [](const QJsonObject &entry) {
            return entry.value(QStringLiteral("stage")).toString() == kStageLink;
        }));
    saveJournal();
    Q_EMIT finished(m_outcome);
}

void TorrentsImport::saveJournal()
{
    if (!m_journal.save(m_options.journalPath))
        qWarning("TorrentsImport: cannot write %s", qPrintable(m_options.journalPath));
}

void TorrentsImport::runSteps(QList<std::function<void(std::function<void()>)>> steps,
                              std::function<void()> then)
{
    if (steps.isEmpty()) {
        then();
        return;
    }
    auto first = steps.takeFirst();
    const int generation = m_generation;
    first([this, generation, steps, then]() {
        if (live(generation))
            runSteps(steps, then);
    });
}

QString TorrentsImport::categoryPathHere(const QString &category) const
{
    QString path =
        m_categoriesHere.value(category).toObject().value(QStringLiteral("savePath")).toString();
    if (path.isEmpty())
        path = category.isEmpty() ? m_savePathHere : m_savePathHere + QLatin1Char('/') + category;
    else if (!QDir::isAbsolutePath(path))
        path = m_savePathHere + QLatin1Char('/') + path;
    return QDir::cleanPath(path);
}

bool TorrentsImport::incompleteFolderHere(const QString &category) const
{
    // A category's own word: false is off, a path is on ("" the default one). null follows its
    // parent, then the server's setting; what a parent turns off is still taken as on here,
    // which only has the torrent wait for its check.
    const auto own = [this](const QString &name) {
        return m_categoriesHere.value(name).toObject().value(QStringLiteral("download_path"));
    };
    if (own(category).isBool())
        return own(category).toBool();
    for (QString name = category; !name.isEmpty(); name = name.section(QLatin1Char('/'), 0, -2)) {
        if (own(name).isString())
            return true;
    }
    return m_incompleteFolderHere;
}

TorrentsImport::Managed TorrentsImport::managedHere(const Item &item) const
{
    const TorrentRecord &r = record(item.index);
    // A category crossed from a label has no folder to manage by (C40 X4): never turned on. A link
    // was asked for it with its add.
    if (!r.autoTmm || m_linksOnly || crosses(m_contents.manifest))
        return Managed::No;
    // Automatic management moves files to the category's folder: turned on only where that
    // folder is the one the files are in, and nothing sits in an incomplete folder.
    if (!r.downloadPath.isEmpty() || categoryPathHere(r.category) != QDir::cleanPath(item.savePath))
        return Managed::KeptManual;
    // #384: with an incomplete folder here it takes a torrent not checked yet for an unfinished
    // one, and moves its files there. A link has none.
    if (!r.isMagnet() && incompleteFolderHere(r.category))
        return m_options.check ? Managed::OnceComplete : Managed::KeptManual;
    return Managed::Now;
}

void TorrentsImport::next()
{
    if (m_client.isNull())
        return fail(QStringLiteral("no server"));
    const int generation = m_generation;
    switch (m_step++) {
    case 0:
        m_client->webApiVersion()->then(this, [this, generation](const Result<QString> &r) {
            if (!live(generation))
                return;
            if (r.isError())
                return fail(r.error().toString());
            m_apiVersion = r.value();
            next();
        });
        return;
    case 1: {
        // 1. Categories, their folders through the rows (§6: a category's folder goes through
        // the same "from → to" rows as the torrents).
        QList<std::function<void(std::function<void()>)>> steps;
        for (const QString &name : std::as_const(m_plan.categories)) {
            steps.append([this, name](std::function<void()> go) {
                // A category made from another engine's label has no folder of its own
                // (docs/DECISIONS.md C40 X4): created without a save path.
                const QString savePath = crosses(m_contents.manifest)
                                             ? QString()
                                             : m_contents.manifest.categories.value(name)
                                                   .toObject()
                                                   .value(QStringLiteral("savePath"))
                                                   .toString();
                const QString mapped =
                    savePath.isEmpty() ? QString() : mapPath(savePath, m_options.rows);
                const int generation = m_generation;
                m_client->torrentsCreateCategory(name, mapped)
                    ->then(this, [this, generation, name, go](const Result<QByteArray> &r) {
                        if (!live(generation))
                            return;
                        if (r.isError() && !fine(r.error()))
                            m_outcome.errors.append(
                                QStringLiteral("category %1: %2").arg(name, r.error().toString()));
                        else if (r.isValid())
                            ++m_outcome.categories;
                        go();
                    });
            });
        }
        runSteps(steps, [this] { next(); });
        return;
    }
    case 2:
        if (m_plan.tags.isEmpty())
            return next();
        m_client->torrentsCreateTags(m_plan.tags)
            ->then(this, [this, generation](const Result<QByteArray> &r) {
                if (!live(generation))
                    return;
                if (r.isError() && !fine(r.error()))
                    m_outcome.errors.append(QStringLiteral("tags: %1").arg(r.error().toString()));
                else
                    m_outcome.tags = int(m_plan.tags.size());
                next();
            });
        return;
    case 3:
        // What automatic management would make of a torrent's folder here (step 2's last part).
        m_client->torrentsCategories()->then(this,
                                             [this, generation](const Result<QJsonObject> &r) {
                                                 if (!live(generation))
                                                     return;
                                                 if (r.isError())
                                                     return fail(r.error().toString());
                                                 m_categoriesHere = r.value();
                                                 next();
                                             });
        return;
    case 4:
        m_client->appPreferences()->then(this, [this, generation](const Result<QJsonObject> &r) {
            if (!live(generation))
                return;
            if (r.isError())
                return fail(r.error().toString());
            m_savePathHere = r.value().value(QStringLiteral("save_path")).toString();
            m_incompleteFolderHere = r.value().value(QStringLiteral("temp_path_enabled")).toBool();
            next();
        });
        return;
    case 5:
        // 2. The torrents, a batch at a time.
        Q_EMIT progress(QStringLiteral("adding"), 0, m_plan.count());
        m_adding = true;
        addBatch();
        return;
    case 6:
        m_plan.finish += m_late;
        return confirmSent();
    case 7: {
        // Those an earlier run added: their steps again (each one checks what is done), or
        // straight to the check.
        m_items.clear();
        for (const int i : std::as_const(m_plan.finish)) {
            const TorrentRecord &r = record(i);
            const QString stage = m_journal.stages.value(r.id);
            if (!r.isMagnet())
                TorrentsImportPlan::fit(
                    m_contents.records[i],
                    TorrentsBackup::torrentBytes(m_file.get(), m_contents, r.id),
                    &m_outcome.errors);
            Item item;
            item.index = i;
            item.savePath = mapPath(r.savePath, m_options.rows);
            item.downloadPath =
                r.downloadPath.isEmpty() ? QString() : mapPath(r.downloadPath, m_options.rows);
            item.keepStopped = stage == QLatin1String("hold");
            m_byId.insert(r.id, item);
            if (stage == QLatin1String("added"))
                m_items.append(item);
            else if (m_options.check)
                m_checking.append(r.id);
            else
                m_journal.stages.remove(r.id);
            ++m_outcome.finished;
        }
        followUps(0);
        return;
    }
    case 8:
        moveQueue(0);
        return;
    case 9:
        if (m_options.check && !m_checking.isEmpty())
            return startCheck();
        return done();
    default:
        return;
    }
}

/// One torrents/add request: torrents whose options agree, each a .torrent file or a link.
struct TorrentsImport::AddGroup
{
    QbtClient::AddOptions options;
    QList<QbtClient::AddFile> files;
    QStringList urls;
    QList<Item> items;
    bool again = false; ///< one torrent of a batch qBittorrent refused, sent on its own
};

void TorrentsImport::addBatch()
{
    if (m_next >= m_order.size()) {
        m_adding = false;
        return next();
    }
    const int end = std::min<int>(m_next + m_options.batch, int(m_order.size()));
    m_items.clear();

    QList<std::shared_ptr<AddGroup>> groups;
    QHash<QString, int> groupOf;
    for (int at = m_next; at < end; ++at) {
        const int i = m_order.at(at);
        const TorrentRecord &r = record(i);
        Item item;
        item.index = i;
        item.savePath = mapPath(r.savePath, m_options.rows);
        item.downloadPath =
            r.downloadPath.isEmpty() ? QString() : mapPath(r.downloadPath, m_options.rows);
        QByteArray bytes;
        if (!r.isMagnet()) {
            QString error;
            bytes = TorrentsBackup::torrentBytes(m_file.get(), m_contents, r.id, &error);
            if (bytes.isEmpty())
                return fail(error);
            // A file exported before #71 may carry piece layers libtorrent refuses.
            bytes = TorrentFile::repairPieceLayers(bytes);
            TorrentsImportPlan::fit(m_contents.records[i], bytes, &m_outcome.errors); // #383
            const QStringList own = TorrentFile::parse(bytes).trackers();
            for (const QString &url : r.trackers) {
                if (!own.contains(url))
                    item.extraTrackers.append(url);
            }
        }
        QbtClient::AddOptions o;
        o.savepath = item.savePath;
        o.useDownloadPath = !item.downloadPath.isEmpty();
        if (!item.downloadPath.isEmpty())
            o.downloadPath = item.downloadPath;
        const LibraryCrossing::Grouping grouping = groupingHere(m_contents.manifest, r);
        if (!grouping.category.isEmpty())
            o.category = grouping.category;
        o.tags = grouping.tags;
        // Every torrent with metadata comes in stopped, to be checked first (D6 a). A link
        // can't be checked: it starts as it was exported, unless all stay stopped. One with file
        // choices or renames stops again at its details, for finishLinks() to set them (#393).
        const bool waits = hasChoices(r);
        o.stopped = r.isMagnet() ? !(r.started() && m_options.check) : true;
        if (waits && !*o.stopped)
            o.stopCondition = QStringLiteral("MetadataReceived");
        o.autoTMM = false;
        if (!r.isMagnet() || waits) {
            o.contentLayout =
                r.layout == QLatin1String("Subfolder")     ? QbtClient::ContentLayout::Subfolder
                : r.layout == QLatin1String("NoSubfolder") ? QbtClient::ContentLayout::NoSubfolder
                                                           : QbtClient::ContentLayout::Original;
        }
        if (r.upLimit > 0)
            o.upLimit = r.upLimit;
        if (r.dlLimit > 0)
            o.dlLimit = r.dlLimit;
        if (r.sequential)
            o.sequentialDownload = true;
        if (r.firstLastPiecePrio)
            o.firstLastPiecePrio = true;
        const QString key = QStringList{item.savePath,
                                        item.downloadPath,
                                        grouping.category,
                                        grouping.tags.join(QLatin1Char(',')),
                                        !r.isMagnet() ? r.layout
                                        : waits       ? QStringLiteral("waits")
                                                      : QStringLiteral("link"),
                                        QString::number(*o.stopped),
                                        QString::number(r.upLimit),
                                        QString::number(r.dlLimit),
                                        QString::number(r.sequential),
                                        QString::number(r.firstLastPiecePrio)}
                                .join(QChar(0x1f));
        int g = groupOf.value(key, -1);
        if (g < 0) {
            g = int(groups.size());
            groupOf.insert(key, g);
            groups.append(std::make_shared<AddGroup>(AddGroup{o, {}, {}, {}, false}));
        }
        if (r.isMagnet())
            groups[g]->urls.append(r.magnet);
        else
            groups[g]->files.append({r.id + QStringLiteral(".torrent"), bytes});
        groups[g]->items.append(item);
    }
    m_next = end;

    // #387: said before any is sent, one write for the batch.
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (const std::shared_ptr<AddGroup> &group : std::as_const(groups)) {
        for (const Item &item : std::as_const(group->items)) {
            m_journal.send(record(item.index).id, now);
            m_journal.stages.remove(record(item.index).id); // a run's before it was removed
        }
    }
    saveJournal();

    auto waiting = std::make_shared<int>(int(groups.size()));
    for (const std::shared_ptr<AddGroup> &group : std::as_const(groups))
        sendAdd(group, waiting);
}

void TorrentsImport::sendAdd(const std::shared_ptr<AddGroup> &group,
                             const std::shared_ptr<int> &waiting)
{
    const int generation = m_generation;
    const auto answer = [this, generation, group, waiting](const Result<QByteArray> &r) {
        if (!live(generation))
            return;
        if (r.isError()) {
            const ApiError &error = r.error();
            // 415: qBittorrent couldn't load a .torrent it was sent ("not a valid torrent
            // file") and stopped there. That is one torrent, not the server gone (docs/24 §7):
            // each goes again on its own, to name the one refused and add the rest (#71).
            if (error.httpStatus() == 415 && group->urls.isEmpty()) {
                if (group->files.size() > 1) {
                    *waiting += int(group->files.size()) - 1;
                    for (qsizetype k = 0; k < group->files.size(); ++k) {
                        sendAdd(std::make_shared<AddGroup>(AddGroup{group->options,
                                                                    {group->files.at(k)},
                                                                    {},
                                                                    {group->items.at(k)},
                                                                    true}),
                                waiting);
                    }
                    return;
                }
                m_journal.sending.remove(record(group->items.constFirst().index).id);
                m_outcome.errors.append(
                    QStringLiteral("qBittorrent couldn't read the .torrent of %1")
                        .arg(record(group->items.constFirst().index).name));
                return addAnswered(waiting);
            }
            // Sent again on its own after its batch was refused, and there (409): qBittorrent had
            // added it before it came to the one it couldn't read, or the person has.
            if (error.kind() == ApiError::Kind::Conflict && group->again) {
                m_unproved.append({group->items, false});
                return addAnswered(waiting);
            }
            // 409: none of them went in, each is there already (#387). After any other error
            // qBittorrent may have taken them: the journal keeps the question.
            if (error.kind() == ApiError::Kind::Conflict) {
                // Put there by an earlier run's adds, every one: this run finishes them.
                bool ours = true;
                for (const Item &item : std::as_const(group->items))
                    ours = alreadyThere(item.index) && ours;
                if (ours)
                    return addAnswered(waiting);
            }
            return fail(error.toString());
        }
        acceptAdded(group->items, r.value());
        addAnswered(waiting);
    };
    Reply<QByteArray> *reply = group->urls.isEmpty()
                                   ? m_client->torrentsAddMany(group->files, {}, group->options)
                                   : m_client->torrentsAddUrls(group->urls, group->options);
    reply->then(this, answer);
}

void TorrentsImport::acceptAdded(const QList<Item> &items, const QByteArray &answer)
{
    // 5.x answers {"added_torrent_ids": […], …}; older ones "Ok." or "Fails.".
    const QByteArray body = answer.trimmed();
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    QSet<QString> ids;
    bool knows = false;
    if (doc.isObject() && doc.object().contains(QStringLiteral("added_torrent_ids"))) {
        knows = true;
        for (const QJsonValue &id :
             doc.object().value(QStringLiteral("added_torrent_ids")).toArray())
            ids.insert(id.toString().toLower());
    }
    const bool refused = body == "Fails.";
    // Of several, "Ok." says that one went in: the others may be the person's (#387).
    if (!refused && !knows && items.size() > 1) {
        m_unproved.append({items, true});
        return;
    }
    for (const Item &item : items) {
        const TorrentRecord &rec = record(item.index);
        const QStringList recIds = rec.ids();
        const bool in =
            !refused &&
            (!knows || std::any_of(recIds.cbegin(), recIds.cend(), [&ids](const QString &id) {
                return ids.contains(id);
            }));
        if (!in) {
            if (alreadyThere(item.index))
                continue;
            m_outcome.errors.append(QStringLiteral("%1 was not added").arg(rec.name));
            continue;
        }
        take(item);
    }
}

void TorrentsImport::take(const Item &item)
{
    const TorrentRecord &rec = record(item.index);
    m_journal.sending.remove(rec.id);
    m_journal.stages.insert(rec.id, QStringLiteral("added"));
    m_byId.insert(rec.id, item);
    m_items.append(item);
    if (rec.isMagnet())
        ++m_outcome.magnets;
    else
        ++m_outcome.added;
}

bool TorrentsImport::isSentAdd(int index, const QDateTime &sent, const QJsonObject &row) const
{
    const TorrentRecord &rec = record(index);
    const QString state = row.value(QStringLiteral("state")).toString();
    // Sent stopped, all but a link: one that runs has been taken in hand.
    const bool idle = rec.isMagnet() || isChecking(state) ||
                      QbtTranslate::status(state).phase == TorrentPhase::Stopped;
    return idle && TorrentsImportPlan::isSentAdd(sent,
                                                 mapPath(rec.savePath, m_options.rows),
                                                 row.value(QStringLiteral("added_on")).toInteger(),
                                                 row.value(QStringLiteral("save_path")).toString());
}

void TorrentsImport::proveAdded(const QHash<QString, QJsonObject> &rows)
{
    for (const Unproved &group : std::exchange(m_unproved, {})) {
        QSet<int> ours;
        qint64 newest = 0;
        for (const Item &item : group.items) {
            const QString id = record(item.index).id;
            const QJsonObject row = rows.value(id);
            newest = std::max(newest, row.value(QStringLiteral("added_on")).toInteger());
            if (isSentAdd(item.index, m_journal.sending.value(id), row))
                ours.insert(item.index);
        }
        if (ours.isEmpty() && group.some) {
            // One of them is, so the server's clock is off: by its own, the last added was now.
            const QDateTime sent = QDateTime::fromSecsSinceEpoch(newest - 60);
            for (const Item &item : group.items) {
                if (isSentAdd(item.index, sent, rows.value(record(item.index).id)))
                    ours.insert(item.index);
            }
        }
        for (const Item &item : group.items) {
            if (ours.contains(item.index))
                take(item);
            else if (!alreadyThere(item.index))
                m_outcome.errors.append(
                    QStringLiteral("%1 was not added").arg(record(item.index).name));
        }
    }
    followUps(0);
}

bool TorrentsImport::alreadyThere(int index)
{
    if (!m_journal.unsend(record(index).id))
        return false;
    m_late.append(index);
    return true;
}

void TorrentsImport::addAnswered(const std::shared_ptr<int> &waiting)
{
    if (--*waiting > 0)
        return;
    saveJournal();
    awaitAdded(0);
}

void TorrentsImport::awaitAdded(int attempt)
{
    // qBittorrent answers an add before the torrent is in its session: torrents/files says 404
    // for a moment. The batch's steps wait until every one of them is listed.
    QStringList ids;
    QHash<QString, QString> names;
    QList<Item> items = m_items;
    for (const Unproved &group : std::as_const(m_unproved))
        items += group.items;
    for (const Item &item : std::as_const(items)) {
        ids.append(record(item.index).id);
        names.insert(ids.constLast(), record(item.index).name);
    }
    if (ids.isEmpty())
        return followUps(0);
    const int generation = m_generation;
    TorrentsInfoQuery query;
    query.hashes = ids;
    m_client->torrentsInfo(query)->then(
        this, [this, generation, attempt, ids, names](const Result<QJsonArray> &r) {
            if (!live(generation))
                return;
            if (r.isError())
                return fail(r.error().toString());
            const QHash<QString, QJsonObject> listed = byHash(r.value());
            if (listed.size() >= ids.size())
                return proveAdded(listed);
            if (attempt >= 150) { // 30 s
                for (const QString &id : ids) {
                    if (!listed.contains(id))
                        return fail(QStringLiteral("%1 did not show up after its add")
                                        .arg(names.value(id)));
                }
            }
            QTimer::singleShot(200, this, [this, generation, attempt] {
                if (live(generation))
                    awaitAdded(attempt + 1);
            });
        });
}

void TorrentsImport::confirmSent()
{
    // #387: the torrents of adds never answered: the import's own, or the person's.
    QHash<QString, int> indexOf;
    for (const int i : std::as_const(m_plan.finish)) {
        if (!m_journal.stages.contains(record(i).id))
            indexOf.insert(record(i).id, i);
    }
    if (indexOf.isEmpty())
        return next();
    const int generation = m_generation;
    TorrentsInfoQuery query;
    query.hashes = indexOf.keys();
    m_client->torrentsInfo(query)->then(
        this, [this, indexOf, generation](const Result<QJsonArray> &r) {
            if (!live(generation))
                return;
            if (r.isError())
                return fail(r.error().toString());
            const QHash<QString, QJsonObject> rows = byHash(r.value());
            for (auto it = indexOf.cbegin(); it != indexOf.cend(); ++it) {
                const TorrentRecord &rec = record(it.value());
                const QDateTime sent = m_journal.sending.take(rec.id);
                if (isSentAdd(it.value(), sent, rows.value(it.key()))) {
                    m_journal.stages.insert(rec.id, QStringLiteral("added"));
                } else {
                    m_plan.finish.removeAll(it.value());
                    if (m_late.contains(it.value()))
                        m_outcome.errors.append(QStringLiteral("%1 was not added").arg(rec.name));
                }
            }
            saveJournal();
            next();
        });
}

void TorrentsImport::followUps(int at)
{
    const int generation = m_generation;
    if (at >= m_items.size()) {
        // The batch is through: what is left goes on, the journal says where it stands.
        saveJournal();
        m_items.clear();
        if (m_adding) {
            Q_EMIT progress(QStringLiteral("adding"), m_next, m_plan.count());
            return addBatch();
        }
        return next();
    }
    Item item = m_items.at(at);
    const TorrentRecord &r = record(item.index);
    const QString id = r.id;
    QList<std::function<void(std::function<void()>)>> steps;

    // The files as the server names them now: what a rename starts from (an earlier run may
    // have done some).
    auto names = std::make_shared<QStringList>();
    if (!r.isMagnet() && (!r.renamed.isEmpty() || !r.priorities.isEmpty())) {
        steps.append([this, id, names, generation](std::function<void()> go) {
            m_client->torrentsFiles(id)->then(
                this, [this, names, go, generation](const Result<QJsonArray> &res) {
                    if (!live(generation))
                        return;
                    if (res.isError())
                        return fail(res.error().toString());
                    for (const QJsonValue &f : res.value())
                        names->append(f.toObject().value(QStringLiteral("name")).toString());
                    go();
                });
        });
    }
    if (!r.isMagnet() && !r.renamed.isEmpty()) {
        const QString base =
            r.progress < 1 && !item.downloadPath.isEmpty() ? item.downloadPath : item.savePath;
        const QString local = m_options.localPathFor ? m_options.localPathFor(base) : QString();
        // One that has downloaded has a file to put over the person's, and nobody here sees whether
        // theirs is there (#393).
        const bool blind = item.inHand && local.isEmpty();
        steps.append([this, id, names, local, blind, generation, &r](std::function<void()> go) {
            QList<std::function<void(std::function<void()>)>> renames;
            bool refused = false;
            for (const TorrentRecord::Rename &rename : r.renamed) {
                const QString now = names->value(rename.index);
                if (now != rename.from)
                    continue; // done already, or not the file it was
                if (blind || renameWouldReplace(local, rename.from, rename.to)) {
                    refused = true;
                    continue;
                }
                renames.append([this, id, rename, generation](std::function<void()> on) {
                    m_client->torrentsRenameFile(id, rename.from, rename.to)
                        ->then(this, [this, on, generation, rename](const Result<QByteArray> &x) {
                            if (!live(generation))
                                return;
                            if (x.isError())
                                m_outcome.errors.append(QStringLiteral("rename %1: %2")
                                                            .arg(rename.to, x.error().toString()));
                            on();
                        });
                });
            }
            if (refused) {
                m_byId[id].keepStopped = true;
                if (!m_outcome.refused.contains(r.name))
                    m_outcome.refused.append(r.name);
            }
            runSteps(renames, go);
        });
    }
    if (!r.isMagnet() && !r.priorities.isEmpty()) {
        QHash<int, QList<int>> byPriority;
        for (int i = 0; i < r.priorities.size(); ++i) {
            // 2 is another engine's "low" (C40 X6): qBittorrent has none, so it stays normal.
            if (r.priorities.at(i) != 1 && r.priorities.at(i) != 2)
                byPriority[r.priorities.at(i)].append(i);
        }
        for (auto it = byPriority.constBegin(); it != byPriority.constEnd(); ++it) {
            const int priority = it.key();
            const QList<int> files = it.value();
            steps.append([this, id, priority, files, generation](std::function<void()> go) {
                m_client->torrentsSetFilePrio(id, files, priority)
                    ->then(this, [this, go, generation](const Result<QByteArray> &x) {
                        if (!live(generation))
                            return;
                        if (x.isError())
                            m_outcome.errors.append(
                                QStringLiteral("file priorities: %1").arg(x.error().toString()));
                        go();
                    });
            });
        }
    }
    if (!item.extraTrackers.isEmpty()) {
        const QStringList urls = item.extraTrackers;
        steps.append([this, id, urls, generation](std::function<void()> go) {
            m_client->torrentsAddTrackers(id, urls)->then(
                this, [this, go, generation](const Result<QByteArray> &x) {
                    if (!live(generation))
                        return;
                    if (x.isError())
                        m_outcome.errors.append(
                            QStringLiteral("trackers: %1").arg(x.error().toString()));
                    go();
                });
        });
    }
    const bool shareLimits =
        !m_linksOnly &&
        (r.ratioLimit != -2 || r.seedingTimeLimit != -2 || r.inactiveSeedingTimeLimit != -2 ||
         (!r.shareLimitAction.isEmpty() && r.shareLimitAction != QLatin1String("Default")));
    if (shareLimits) {
        steps.append([this, id, generation, &r](std::function<void()> go) {
            std::optional<QbtClient::ShareLimitAction> action;
            if (QbtTranslate::features(m_apiVersion).shareLimitAction())
                action = QbtClient::shareLimitActionFromName(r.shareLimitAction);
            m_client
                ->torrentsSetShareLimits(
                    {id}, r.ratioLimit, r.seedingTimeLimit, r.inactiveSeedingTimeLimit, action)
                ->then(this, [this, go, generation](const Result<QByteArray> &x) {
                    if (!live(generation))
                        return;
                    if (x.isError())
                        m_outcome.errors.append(
                            QStringLiteral("share limits: %1").arg(x.error().toString()));
                    go();
                });
        });
    }
    switch (managedHere(item)) {
    case Managed::No:
    case Managed::OnceComplete: // poll()
        break;
    case Managed::KeptManual:
        ++m_outcome.keptManual;
        break;
    case Managed::Now:
        steps.append([this, id](std::function<void()> go) {
            manage({id}, [this, go](const ApiError &error) {
                if (error.isError())
                    m_outcome.errors.append(
                        QStringLiteral("automatic management: %1").arg(error.toString()));
                go();
            });
        });
        break;
    }
    if (r.isMagnet() && !hasChoices(r) && r.state == QLatin1String("forced") && m_options.check) {
        steps.append([this, id, generation](std::function<void()> go) {
            m_client->torrentsSetForceStart({id}, true)
                ->then(this, [this, go, generation](const Result<QByteArray> &x) {
                    if (!live(generation))
                        return;
                    if (x.isError())
                        m_outcome.errors.append(
                            QStringLiteral("force start: %1").arg(x.error().toString()));
                    go();
                });
        });
    }

    runSteps(steps, [this, at, id, &r] {
        if (r.queuePosition > 0 && !r.isMagnet() && !m_linksOnly)
            m_queued.append(m_byId.value(id).index);
        if (hasChoices(r)) {
            m_journal.stages.remove(id);
            m_journal.links.insert(id, linkEntry(m_byId.value(id)));
        } else if (r.isMagnet()) {
            m_journal.stages.remove(id);
            if (r.started() && m_options.check)
                ++m_outcome.started;
        } else if (m_options.check) {
            setStage(id,
                     m_byId.value(id).keepStopped ? QStringLiteral("hold")
                                                  : QStringLiteral("check"));
            m_checking.append(id);
        } else {
            forget(id);
            ++m_outcome.leftStopped;
        }
        followUps(at + 1);
    });
}

void TorrentsImport::manage(const QStringList &ids, std::function<void(const ApiError &)> then)
{
    const int generation = m_generation;
    m_client->torrentsSetAutoManagement(ids, true)->then(
        this, [this, then, generation](const Result<QByteArray> &x) {
            if (!live(generation))
                return;
            then(x.isError() ? x.error() : ApiError());
        });
}

void TorrentsImport::moveQueue(int at)
{
    // 3. The queue: qBittorrent puts each add at the bottom, and a multipart add in no fixed
    // order, so the queued ones go to the bottom again one by one in their exported order.
    if (at == 0)
        std::stable_sort(m_queued.begin(), m_queued.end(), [this](int a, int b) {
            return record(a).queuePosition < record(b).queuePosition;
        });
    if (at >= m_queued.size() || m_queued.size() < 2)
        return next();
    const int generation = m_generation;
    m_client->torrentsBottomPrio({record(m_queued.at(at)).id})
        ->then(this, [this, at, generation](const Result<QByteArray> &) {
            // 409: queueing is off on this server; the order then means nothing.
            if (live(generation))
                moveQueue(at + 1);
        });
}

void TorrentsImport::startCheck()
{
    // 4. D6 a: qBittorrent checks them all, then the complete ones start.
    m_checkTotal = int(m_checking.size());
    Q_EMIT progress(QStringLiteral("checking"), 0, m_checkTotal);
    const int generation = m_generation;
    auto waiting = std::make_shared<int>(0);
    for (int at = 0; at < m_checking.size(); at += kChunk) {
        ++*waiting;
        m_client->torrentsRecheck(m_checking.mid(at, kChunk))
            ->then(this, [this, generation, waiting](const Result<QByteArray> &r) {
                if (!live(generation))
                    return;
                if (r.isError())
                    return fail(r.error().toString());
                if (--*waiting == 0)
                    m_pollTimer.start(m_options.pollMs);
            });
    }
}

void TorrentsImport::poll()
{
    if (!m_busy)
        return;
    const int generation = m_generation;
    auto waiting = std::make_shared<int>(0);
    auto toStart = std::make_shared<QStringList>();
    auto toForce = std::make_shared<QStringList>();
    auto toManage = std::make_shared<QStringList>();
    auto seen = std::make_shared<QSet<QString>>();
    const QStringList checking = m_checking;
    // What these torrents are still asked for: they leave the journal once it is all answered, so
    // a run stopped, or a server lost, in between has the next one ask again.
    const auto refused = std::make_shared<QSet<QString>>();
    // An answer to `what` for `ids`; false when the run ended with it.
    const auto answered =
        [this, refused](const QStringList &ids, const ApiError &error, const QString &what) {
            if (!error.isError())
                return true;
            const QString said = QStringLiteral("%1: %2").arg(what, error.toString());
            if (error.leavesUnknown()) {
                fail(said);
                return false;
            }
            m_outcome.errors.append(said);
            refused->unite(QSet<QString>(ids.cbegin(), ids.cend()));
            return true;
        };
    const auto settleAll = [this, generation, toStart, toForce, toManage, refused, answered] {
        saveJournal();
        Q_EMIT progress(
            QStringLiteral("checking"), m_checkTotal - int(m_checking.size()), m_checkTotal);
        if (!live(generation)) // stopped from a progress handler
            return;
        QList<std::function<void(std::function<void()>)>> steps;
        for (int at = 0; at < toManage->size(); at += kChunk) {
            const QStringList chunk = toManage->mid(at, kChunk);
            steps.append([this, chunk, answered](std::function<void()> go) {
                manage(chunk, [chunk, answered, go](const ApiError &error) {
                    if (answered(chunk, error, QStringLiteral("automatic management")))
                        go();
                });
            });
        }
        for (int at = 0; at < toStart->size(); at += kChunk) {
            const QStringList chunk = toStart->mid(at, kChunk);
            steps.append([this, chunk, generation, answered](std::function<void()> go) {
                m_client->torrentsStart(chunk)->then(
                    this, [this, go, generation, chunk, answered](const Result<QByteArray> &x) {
                        if (!live(generation))
                            return;
                        const ApiError error = x.isError() ? x.error() : ApiError();
                        if (!answered(chunk, error, QStringLiteral("start")))
                            return;
                        (error.isError() ? m_outcome.leftStopped : m_outcome.started) +=
                            int(chunk.size());
                        go();
                    });
            });
        }
        if (!toForce->isEmpty()) {
            const QStringList forced = *toForce;
            steps.append([this, forced, generation, answered](std::function<void()> go) {
                m_client->torrentsSetForceStart(forced, true)
                    ->then(this,
                           [this, go, generation, forced, answered](const Result<QByteArray> &x) {
                               if (live(generation) &&
                                   answered(forced,
                                            x.isError() ? x.error() : ApiError(),
                                            QStringLiteral("force start")))
                                   go();
                           });
            });
        }
        runSteps(steps, [this, toStart, toManage, refused] {
            for (const QString &id : *toManage + *toStart) {
                if (!refused->contains(id))
                    forget(id);
            }
            saveJournal();
            if (m_checking.isEmpty())
                return done();
            m_pollTimer.start(m_options.pollMs);
        });
    };
    auto polled = std::make_shared<QList<QJsonObject>>();
    // Once every answer is in: which ones the check is done with. qBittorrent checks one
    // torrent at a time, and one waiting for its turn shows stopped at 0 % (5.3.0: #208), as
    // one checked with nothing on disk does. So an incomplete one never seen checking settles
    // only after kQuietPolls polls in a row with none of these checking.
    const auto settle = [this, polled, seen, toStart, toForce, toManage, settleAll] {
        const bool anyChecking =
            std::any_of(polled->cbegin(), polled->cend(), [](const QJsonObject &t) {
                return isChecking(t.value(QStringLiteral("state")).toString());
            });
        m_quietPolls = anyChecking ? 0 : m_quietPolls + 1;
        QList<QJsonObject> settled;
        for (const QJsonObject &t : std::as_const(*polled)) {
            const QString id = t.value(QStringLiteral("hash")).toString().toLower();
            if (isChecking(t.value(QStringLiteral("state")).toString())) {
                m_seenChecking.insert(id);
                continue;
            }
            const bool complete = t.value(QStringLiteral("amount_left")).toInteger(1) == 0 &&
                                  t.value(QStringLiteral("progress")).toDouble() >= 0.9999;
            if (!m_seenChecking.contains(id) && !complete && m_quietPolls < kQuietPolls)
                continue; // its check may not have begun yet
            settled.append(t);
        }
        for (const QJsonObject &t : std::as_const(settled)) {
            const QString id = t.value(QStringLiteral("hash")).toString().toLower();
            m_checking.removeAll(id);
            const Item item = m_byId.value(id);
            const bool complete = t.value(QStringLiteral("amount_left")).toInteger(1) == 0 &&
                                  t.value(QStringLiteral("progress")).toDouble() >= 0.9999;
            const bool known = item.index >= 0;
            const QString exported = known ? record(item.index).state : QString();
            if (known && managedHere(item) == Managed::OnceComplete) {
                if (complete)
                    toManage->append(id);
                else
                    ++m_outcome.keptManual;
            }
            if (complete && known && exported != QLatin1String("stopped") && !item.keepStopped) {
                toStart->append(id);
                if (exported == QLatin1String("forced"))
                    toForce->append(id);
            } else {
                ++m_outcome.leftStopped;
                if (!toManage->contains(id))
                    forget(id);
            }
        }
        // A torrent deleted while it was checked: nothing to start.
        for (const QString &id : QStringList(m_checking)) {
            if (!seen->contains(id)) {
                m_checking.removeAll(id);
                forget(id);
                ++m_outcome.leftStopped;
            }
        }
        settleAll();
    };
    for (int at = 0; at < checking.size(); at += kChunk) {
        ++*waiting;
        TorrentsInfoQuery query;
        query.hashes = checking.mid(at, kChunk);
        m_client->torrentsInfo(query)->then(
            this, [this, generation, waiting, seen, polled, settle](const Result<QJsonArray> &r) {
                if (!live(generation))
                    return;
                if (r.isError())
                    return fail(r.error().toString());
                for (const QJsonValue &v : r.value()) {
                    const QJsonObject t = v.toObject();
                    seen->insert(t.value(QStringLiteral("hash")).toString().toLower());
                    polled->append(t);
                }
                if (--*waiting == 0)
                    settle();
            });
    }
    if (*waiting == 0)
        settleAll();
}

void TorrentsImport::done()
{
    m_outcome.complete = true;
    finish();
}

} // namespace omaseed::core
