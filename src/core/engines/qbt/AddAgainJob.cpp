#include "core/engines/qbt/AddAgainJob.hpp"

#include "core/RemovedKeep.hpp"
#include "core/RenameRun.hpp"
#include "core/TorrentFile.hpp"
#include "core/TorrentsImportPlan.hpp"
#include "core/engines/qbt/QbtEngine.hpp"
#include "core/engines/qbt/QbtTranslate.hpp"

#include <QDateTime>
#include <QDebug>
#include <QJsonObject>
#include <QTimer>
#include <QUrlQuery>

#include <algorithm>

namespace omaseed::core {

namespace {

void log(const QString &text)
{
    qInfo().noquote() << QStringLiteral("free space: %1").arg(text);
}

} // namespace

AddAgainJob::AddAgainJob(QbtEngine *engine, QObject *parent)
    : QObject(parent)
    , m_client(engine ? engine->client() : nullptr)
{}

QbtClient::AddOptions AddAgainJob::addOptions(const TorrentRecord &record)
{
    QbtClient::AddOptions o;
    o.savepath = record.savePath;
    o.useDownloadPath = record.addedIncomplete();
    if (record.addedIncomplete())
        o.downloadPath = record.downloadPath;
    if (!record.category.isEmpty())
        o.category = record.category;
    o.tags = record.tags;
    // Stopped, so nothing is written before its names and priorities are put back.
    o.stopped = true;
    o.autoTMM = false;
    o.contentLayout =
        record.layout == QLatin1String("Subfolder")     ? QbtClient::ContentLayout::Subfolder
        : record.layout == QLatin1String("NoSubfolder") ? QbtClient::ContentLayout::NoSubfolder
                                                        : QbtClient::ContentLayout::Original;
    if (record.upLimit > 0)
        o.upLimit = record.upLimit;
    if (record.dlLimit > 0)
        o.dlLimit = record.dlLimit;
    if (record.sequential)
        o.sequentialDownload = true;
    if (record.firstLastPiecePrio)
        o.firstLastPiecePrio = true;
    return o;
}

QMap<int, QList<int>> AddAgainJob::priorityGroups(const TorrentRecord &record)
{
    QMap<int, QList<int>> groups;
    for (int i = 0; i < record.priorities.size(); ++i) {
        if (record.priorities.at(i) != 1)
            groups[record.priorities.at(i)].append(i);
    }
    return groups;
}

void AddAgainJob::start(const Input &input)
{
    if (m_busy || m_client.isNull())
        return;
    m_busy = true;
    m_input = input;
    m_outcome = Outcome();
    m_record = TorrentRecord();
    m_torrent.clear();
    m_kept.clear();
    m_misnamed = false;
    m_url = m_client->baseUrl();
    Q_EMIT step(QStringLiteral("reading"));
    m_client->webApiVersion()->then(this, [this](const Result<QString> &r) {
        if (switched())
            return;
        m_apiVersion = r.isError() ? QString() : r.value();
        readRecord();
    });
}

void AddAgainJob::readRecord()
{
    TorrentsInfoQuery query;
    query.hashes = {m_input.hash};
    m_client->torrentsInfo(query)->then(this, [this](const Result<QJsonArray> &info) {
        if (switched())
            return;
        if (info.isError() || info.value().isEmpty()) {
            finish(info.isError() ? info.error().toString() : tr("the torrent is gone"));
            return;
        }
        const QJsonObject object = info.value().first().toObject();
        m_client->torrentsFiles(m_input.hash)
            ->then(this, [this, object](const Result<QJsonArray> &files) {
                if (switched())
                    return;
                if (files.isError()) {
                    finish(files.error().toString());
                    return;
                }
                const QJsonArray fileList = files.value();
                // C30 F16: only what is still skipped goes, whatever the plan said (#389).
                QMap<int, QString> skipped;
                for (qsizetype at = 0; at < fileList.size(); ++at) {
                    const QJsonObject file = fileList.at(at).toObject();
                    const int id = file.value(QStringLiteral("index")).toInt(int(at));
                    const auto leftover = m_input.leftovers.constFind(id);
                    if (leftover != m_input.leftovers.cend() &&
                        file.value(QStringLiteral("priority")).toInt(1) == 0)
                        skipped.insert(id, *leftover);
                }
                m_input.leftovers = skipped;
                m_client->torrentsTrackers(m_input.hash)
                    ->then(this, [this, object, fileList](const Result<QJsonArray> &trackers) {
                        if (switched())
                            return;
                        const QJsonArray trackerList =
                            trackers.isError() ? QJsonArray() : trackers.value();
                        QUrlQuery query;
                        query.addQueryItem(QStringLiteral("hash"), m_input.hash);
                        m_client->get(QStringLiteral("torrents/export"), query)
                            ->then(this,
                                   [this, object, fileList, trackerList](
                                       const Result<QByteArray> &exported) {
                                       if (switched())
                                           return;
                                       if (exported.isError() || exported.value().isEmpty()) {
                                           finish(tr("couldn't export its .torrent"));
                                           return;
                                       }
                                       // #389: nothing goes until this can bring it back.
                                       if (!TorrentsBackup::isTorrentOf(exported.value(),
                                                                        m_input.hash)) {
                                           finish(tr("its .torrent came damaged"));
                                           return;
                                       }
                                       // As the export writes it: libtorrent refuses a v2
                                       // layer repeated for each file that shares it (#71).
                                       m_torrent = TorrentFile::repairPieceLayers(exported.value());
                                       m_record = TorrentsBackup::recordFrom(
                                           object, fileList, trackerList, m_torrent);
                                       if (!namesCanGoBack()) {
                                           finish(tr("its renamed files couldn't be put back, so "
                                                     "nothing was removed"));
                                           return;
                                       }
                                       keepAndRemove();
                                   });
                    });
            });
    });
}

bool AddAgainJob::namesCanGoBack()
{
    const auto local = [this](const QString &path) {
        return m_input.localPathFor ? m_input.localPathFor(path) : QString();
    };
    const bool incomplete = m_record.addedIncomplete();
    if (!TorrentsImportPlan::chained(m_record.renamed)) {
        // Another's file under one of its first names: that one would be renamed.
        const QString base = local(incomplete ? m_record.downloadPath : m_record.savePath);
        return std::none_of(m_record.renamed.cbegin(),
                            m_record.renamed.cend(),
                            [&base](const TorrentRecord::Rename &rename) {
                                return TorrentsImportPlan::renameWouldReplace(
                                    base, rename.from, rename.to);
                            });
    }
    QStringList seen{local(m_record.savePath)};
    if (incomplete)
        seen.append(local(m_record.downloadPath));
    return TorrentsImportPlan::startApart(m_record, m_torrent, seen);
}

void AddAgainJob::keepAndRemove()
{
    TorrentsManifest manifest = m_input.server;
    manifest.created = QDateTime::currentDateTimeUtc();
    manifest.apiVersion = m_apiVersion;
    QString why;
    const std::optional<RemovedKeep::Entry> kept =
        RemovedKeep::keep(manifest, m_record, m_torrent, &why);
    if (!kept) {
        finish(tr("couldn't keep a way back: %1").arg(why));
        return;
    }
    m_kept = kept->id;
    Q_EMIT step(QStringLiteral("removing"));
    log(QStringLiteral("adding %1 again: removing it, keeping its files").arg(m_record.name));
    m_client->torrentsDelete({m_input.hash}, false)
        ->then(this, [this](const Result<QByteArray> &r) {
            if (switched())
                return;
            // Not known: the list says whether it is gone, or the switch ends it there.
            if (r.isError() && !r.error().leavesUnknown()) {
                forgetKept();
                finish(r.error().toString());
                return;
            }
            waitGone(0);
        });
}

void AddAgainJob::waitGone(int waited)
{
    TorrentsInfoQuery query;
    query.hashes = {m_input.hash};
    m_client->torrentsInfo(query)->then(this, [this, waited](const Result<QJsonArray> &r) {
        if (switched())
            return;
        if (!r.isError() && r.value().isEmpty()) {
            if (!m_input.leftovers.isEmpty())
                Q_EMIT step(QStringLiteral("deleting"));
            for (const QString &path : std::as_const(m_input.leftovers)) {
                if (m_input.remove(path))
                    ++m_outcome.deleted;
            }
            add();
            return;
        }
        if (waited >= m_input.waitMs) {
            if (r.isError()) {
                finish(r.error().toString());
                return;
            }
            forgetKept();
            finish(tr("qBittorrent didn't remove it"));
            return;
        }
        QTimer::singleShot(m_input.pollMs, this, [this, waited]() {
            if (!switched())
                waitGone(waited + m_input.pollMs);
        });
    });
}

void AddAgainJob::add()
{
    Q_EMIT step(QStringLiteral("adding"));
    const QString fileName = m_record.id + QStringLiteral(".torrent");
    m_client->torrentsAddFile(fileName, m_torrent, addOptions(m_record))
        ->then(this, [this](const Result<QByteArray> &r) {
            if (switched())
                return;
            // Not known: the add may be in, and the list says so.
            if (r.isError() && !r.error().leavesUnknown()) {
                finish(tr("qBittorrent refused the add: %1").arg(r.error().toString()));
                return;
            }
            waitAdded(0);
        });
}

void AddAgainJob::waitAdded(int waited)
{
    TorrentsInfoQuery query;
    query.hashes = {m_record.id};
    m_client->torrentsInfo(query)->then(this, [this, waited](const Result<QJsonArray> &r) {
        if (switched())
            return;
        if (!r.isError() && !r.value().isEmpty()) {
            m_outcome.hash = r.value().first().toObject().value(QStringLiteral("hash")).toString();
            restore();
            return;
        }
        if (waited >= m_input.waitMs) {
            finish(tr("the torrent didn't come back"));
            return;
        }
        QTimer::singleShot(m_input.pollMs, this, [this, waited]() {
            if (!switched())
                waitAdded(waited + m_input.pollMs);
        });
    });
}

void AddAgainJob::restore()
{
    Q_EMIT step(QStringLiteral("restoring"));
    const QString hash = m_outcome.hash;
    // One step after another; a refusal is a warning, the rest still runs.
    auto steps = std::make_shared<QList<std::function<void(std::function<void()>)>>>();
    auto after =
        [this](const QString &what, const Result<QByteArray> &r, const std::function<void()> &go) {
            if (r.isError())
                m_outcome.warnings.append(QStringLiteral("%1: %2").arg(what, r.error().toString()));
            // Dropped by a switch: its new address is there by the next turn, for switched() to
            // see.
            if (r.error().kind() == ApiError::Kind::Cancelled)
                QTimer::singleShot(0, this, go);
            else
                go();
        };
    if (!m_record.renamed.isEmpty()) {
        steps->append([this, hash](std::function<void()> go) {
            RenameRun::Moves moves;
            for (const TorrentRecord::Rename &rename : std::as_const(m_record.renamed))
                moves.append({rename.from, rename.to});
            RenameRun::Moves ordered;
            for (const int at : RenameRun::order(moves))
                ordered.append(moves.at(at));
            RenameRun::send(
                this,
                [this, hash](const QString &from, const QString &to) {
                    return m_client->torrentsRenameFile(hash, from, to);
                },
                ordered,
                [this] { return !switched(); },
                [this](const RenameRun::Move &, const ApiError &error) {
                    m_misnamed = true;
                    m_outcome.warnings.append(QStringLiteral("rename: %1").arg(error.toString()));
                },
                [this, go] { m_misnamed ? go() : awaitNames(0, go); });
        });
    }
    const QMap<int, QList<int>> groups = priorityGroups(m_record);
    for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
        const int priority = it.key();
        const QList<int> files = it.value();
        steps->append([this, hash, priority, files, after](std::function<void()> go) {
            m_client->torrentsSetFilePrio(hash, files, priority)
                ->then(this, [after, go](const Result<QByteArray> &r) {
                    after(QStringLiteral("file priorities"), r, go);
                });
        });
    }
    const TorrentRecord &r = m_record;
    if (r.ratioLimit != -2 || r.seedingTimeLimit != -2 || r.inactiveSeedingTimeLimit != -2 ||
        (!r.shareLimitAction.isEmpty() && r.shareLimitAction != QLatin1String("Default"))) {
        steps->append([this, hash, after](std::function<void()> go) {
            std::optional<QbtClient::ShareLimitAction> action;
            if (QbtTranslate::features(m_apiVersion).shareLimitAction())
                action = QbtClient::shareLimitActionFromName(m_record.shareLimitAction);
            m_client
                ->torrentsSetShareLimits({hash},
                                         m_record.ratioLimit,
                                         m_record.seedingTimeLimit,
                                         m_record.inactiveSeedingTimeLimit,
                                         action)
                ->then(this, [after, go](const Result<QByteArray> &x) {
                    after(QStringLiteral("share limits"), x, go);
                });
        });
    }
    const bool stoppedSince = !m_input.stopped && !r.started();
    if (m_input.ran.value_or(true) && !stoppedSince) {
        steps->append([this, hash](std::function<void()> go) {
            // Misnamed, it would download that file again.
            if (!m_misnamed && m_input.startOnceRead) {
                Q_EMIT step(QStringLiteral("starting"));
                m_input.startOnceRead(hash);
            }
            go();
        });
    } else if (!r.renamed.isEmpty()) {
        steps->append([this, hash, after](std::function<void()> go) {
            m_client->torrentsRecheck({hash})->then(this, [after, go](const Result<QByteArray> &x) {
                after(QStringLiteral("check"), x, go);
            });
        });
    }
    auto next = std::make_shared<std::function<void()>>();
    *next = [this, steps, next]() {
        if (switched())
            return;
        if (steps->isEmpty()) {
            log(QStringLiteral("%1 is back").arg(m_record.name));
            finish(m_misnamed ? tr("a file's name was refused, so it stays stopped") : QString());
            return;
        }
        auto first = steps->takeFirst();
        // The chain holds itself until its last step; a weak copy breaks the cycle then.
        std::weak_ptr<std::function<void()>> weak = next;
        first([weak]() {
            if (auto strong = weak.lock())
                (*strong)();
        });
    };
    // Kept alive while its replies are out.
    m_chain = next;
    (*next)();
}

void AddAgainJob::awaitNames(int waited, const std::function<void()> &go)
{
    m_client->torrentsFiles(m_outcome.hash)
        ->then(this, [this, waited, go](const Result<QJsonArray> &r) {
            if (switched())
                return;
            const QJsonArray files = r.isError() ? QJsonArray() : r.value();
            const bool there = std::all_of(
                m_record.renamed.cbegin(),
                m_record.renamed.cend(),
                [&files](const TorrentRecord::Rename &rename) {
                    return files.at(rename.index).toObject().value(QStringLiteral("name")) ==
                           rename.to;
                });
            if (there || waited >= m_input.waitMs) {
                m_misnamed = !there;
                go();
                return;
            }
            QTimer::singleShot(m_input.pollMs, this, [this, waited, go]() {
                if (!switched())
                    awaitNames(waited + m_input.pollMs, go);
            });
        });
}

bool AddAgainJob::switched()
{
    if (!m_client.isNull() && m_client->baseUrl() == m_url)
        return false;
    finish(m_kept.isEmpty() ? tr("the server was switched, so nothing was removed")
                            : tr("the server was switched before it was back"));
    return true;
}

void AddAgainJob::forgetKept()
{
    RemovedKeep::forget(m_kept);
    m_kept.clear();
}

void AddAgainJob::finish(const QString &error)
{
    m_outcome.error = error;
    m_outcome.ok = error.isEmpty();
    if (m_outcome.ok)
        forgetKept();
    // Back but cut short (a switch while its names went back): the kept file stays, unoffered.
    else if (m_outcome.hash.isEmpty())
        m_outcome.keptId = m_kept;
    if (!error.isEmpty())
        log(QStringLiteral("adding %1 again: %2").arg(m_record.name, error));
    m_busy = false;
    m_chain.reset();
    Q_EMIT finished(m_outcome);
}

} // namespace omaseed::core
