#include "core/SkippedJobs.hpp"

#include "core/CheckedStart.hpp"
#include "core/Format.hpp"
#include "core/TorrentModel.hpp"

#include <QDebug>
#include <QSet>
#include <QTimer>

#include <algorithm>

namespace omaseed::core {

namespace {

bool isStoppedPhase(TorrentPhase phase)
{
    // Stopped, and an errored or missing-files torrent writes nothing either.
    return phase == TorrentPhase::Stopped || phase == TorrentPhase::Errored ||
           phase == TorrentPhase::Missing;
}

void log(const QString &text)
{
    qInfo().noquote() << QStringLiteral("free space: %1").arg(text);
}

} // namespace

// ---- FreeSkippedJob --------------------------------------------------------------------------

FreeSkippedJob::FreeSkippedJob(EngineClient *client, QObject *parent)
    : QObject(parent)
    , m_client(client)
{}

void FreeSkippedJob::start(const Input &input)
{
    if (m_busy || m_client.isNull())
        return;
    m_busy = true;
    m_input = input;
    m_outcome = Outcome();
    m_plan = FreePlan();
    m_places = FilePlaces();
    m_placed.clear();
    m_changed = false;
    m_cycled = false;
    if (!m_input.running) {
        readAndDelete();
        return;
    }
    Q_EMIT step(QStringLiteral("stopping"));
    log(QStringLiteral("stopping %1").arg(m_input.name));
    m_changed = true;
    if (!m_input.checks.isNull()) { // written before the stop is sent
        m_server = m_input.checks->server();
        m_input.checks->borrow(m_input.hash, !m_input.stoppedUnder);
    }
    m_client->stop({m_input.hash})->then(this, [this](const Result<Done> &r) {
        if (switched())
            return;
        if (r.isError()) {
            const QString error = tr("couldn't stop it: %1").arg(r.error().toString());
            // With no answer it may have been stopped all the same.
            if (r.error().httpStatus() == 0) {
                giveUp(error);
                return;
            }
            if (!m_input.checks.isNull())
                m_input.checks->borrowRefused(m_input.hash);
            finish(error);
            return;
        }
        waitStopped(0);
    });
}

bool FreeSkippedJob::switched()
{
    if (!m_input.session.over())
        return false;
    QString why = m_outcome.deleted == 0 ? tr("the server was switched, so nothing was deleted")
                                         : tr("the server was switched before it was done");
    if (m_changed && !m_input.running)
        why += tr("; it may have been left running there");
    else if (m_changed && !m_input.checks.isNull() &&
             m_input.checks->startsBackOn(m_server, m_input.hash))
        why += tr("; it starts again when omaseed is back on that server");
    finish(why);
    return true;
}

void FreeSkippedJob::waitStopped(int waited)
{
    if (switched())
        return;
    m_client->torrents({m_input.hash})
        ->then(this, [this, waited](const Result<QList<TorrentPatch>> &r) {
            if (switched())
                return;
            if (!r.isError() && r.value().isEmpty()) {
                finish(tr("the torrent is gone"));
                return;
            }
            const bool known = !r.isError() && r.value().first().has(TorrentField::Status);
            if (known && isStoppedPhase(r.value().first().values.status.phase)) {
                m_changed = m_input.running;
                readAndDelete();
                return;
            }
            if (waited >= m_input.stopTimeoutMs) {
                giveUp(tr("it didn't stop within %1 s").arg(m_input.stopTimeoutMs / 1000));
                return;
            }
            QTimer::singleShot(
                m_input.pollMs, this, [this, waited]() { waitStopped(waited + m_input.pollMs); });
        });
}

void FreeSkippedJob::waitStartedThenStop(int waited)
{
    if (switched())
        return;
    // A stop sent before libtorrent has resumed the torrent pauses nothing, and the files stay
    // open (#210): stop once it reads as started, or once a stop's time has gone by.
    m_client->torrents({m_input.hash})
        ->then(this, [this, waited](const Result<QList<TorrentPatch>> &r) {
            if (switched())
                return;
            const bool started = !r.isError() && !r.value().isEmpty() &&
                                 r.value().first().has(TorrentField::Status) &&
                                 !isStoppedPhase(r.value().first().values.status.phase);
            if (!started && waited < m_input.stopTimeoutMs) {
                QTimer::singleShot(m_input.pollMs, this, [this, waited]() {
                    waitStartedThenStop(waited + m_input.pollMs);
                });
                return;
            }
            m_client->stop({m_input.hash})->then(this, [this](const Result<Done> &) {
                waitStopped(0);
            });
        });
}

void FreeSkippedJob::readAndDelete()
{
    if (switched())
        return;
    // D3 at delete time: the files' priorities and pieces as they are now, and what is open.
    m_client->files(m_input.hash)->then(this, [this](const Result<QList<ContentFile>> &files) {
        if (switched())
            return;
        if (files.isError()) {
            giveUp(tr("couldn't read its files: %1").arg(files.error().toString()));
            return;
        }
        const QList<ContentFile> list = files.value();
        m_client->pieceStates(m_input.hash)
            ->then(this, [this, list](const Result<QByteArray> &pieces) {
                if (switched())
                    return;
                const QByteArray states = pieces.isError() ? QByteArray() : pieces.value();
                const SkippedReading reading = SkippedOnDisk::read(m_input.hash,
                                                                   list,
                                                                   states,
                                                                   m_input.torrentSize,
                                                                   m_input.localPathOf,
                                                                   m_input.reader);
                if (!reading.seen) {
                    giveUp(tr("this machine can't see its files"));
                    return;
                }
                const QSet<QString> paths = reading.holdingPaths();
                // C68: where these files really are is read first, on a worker, and then the
                // files' priorities again: they are a moment old by then.
                if (!m_input.folders.isEmpty() && !m_placed.contains(paths)) {
                    m_placed = paths;
                    SkippedOnDisk::readPlaces(
                        reading, m_input.folders, this, [this](const FilePlaces &places) {
                            m_places = places;
                            readAndDelete();
                        });
                    return;
                }
                m_plan =
                    SkippedOnDisk::plan(reading,
                                        m_input.version,
                                        m_input.contentLocal,
                                        m_input.sharedRoots,
                                        SkippedOnDisk::openFileHolders(paths, m_input.procRoot),
                                        m_places);
                // A tick on a stopped torrent leaves libtorrent holding the files it created
                // (seen on ntfs3, #118): only a stop releases them, and a stopped torrent
                // doesn't stop again. Started and stopped once, qBittorrent lets go.
                const bool heldByQbt =
                    std::any_of(m_plan.items.cbegin(), m_plan.items.cend(), [](const FreeItem &i) {
                        return i.verdict == FreeItem::Verdict::Open &&
                               i.openBy.contains(QLatin1String("qbittorrent"), Qt::CaseInsensitive);
                    });
                // Not while a pause holds: they stay, named.
                const bool paused = !m_input.checks.isNull() && m_input.checks->held();
                if (heldByQbt && !m_cycled && !paused) {
                    m_cycled = true;
                    m_changed = true;
                    log(QStringLiteral("%1: qBittorrent still holds its skipped files; starting "
                                       "and stopping it so it lets go")
                            .arg(m_input.name));
                    Q_EMIT step(QStringLiteral("stopping"));
                    m_client->start({m_input.hash})->then(this, [this](const Result<Done> &) {
                        waitStartedThenStop(0);
                    });
                    return;
                }
                Q_EMIT step(QStringLiteral("deleting"));
                const bool noted = m_plan.recheck && m_input.running && !m_input.checks.isNull();
                if (noted)
                    m_input.checks->borrowedLosesPieces(m_input.hash);
                bool piecesWent = false;
                for (const FreeItem &item : std::as_const(m_plan.items)) {
                    if (item.verdict != FreeItem::Verdict::Delete) {
                        ++m_outcome.kept;
                        if (!item.openBy.isEmpty())
                            m_outcome.openBy.append(item.openBy);
                        continue;
                    }
                    if (m_input.remove(item.file.localPath)) {
                        ++m_outcome.deleted;
                        m_outcome.freed += item.file.allocated;
                        piecesWent = piecesWent || item.file.holdsPieces;
                    } else {
                        m_outcome.failed.append(item.file.localPath);
                    }
                }
                m_plan.recheck = piecesWent && m_input.version == HashVersion::V1;
                if (noted && !m_plan.recheck)
                    m_input.checks->borrowedLosesPieces(m_input.hash, false);
                log(QStringLiteral("deleted %1 skipped files of %2 (%3), %4 stay")
                        .arg(m_outcome.deleted)
                        .arg(m_input.name, Format::size(m_outcome.freed))
                        .arg(m_outcome.kept));
                startAgain();
            });
    });
}

void FreeSkippedJob::startAgain()
{
    if (!m_input.running) {
        recheck();
        return;
    }
    startTorrent(QString(), [this](bool started) {
        if (!started && m_plan.recheck && !m_input.checks.isNull() &&
            m_input.checks->waits(m_input.hash)) { // checked there, before its start
            m_outcome.rechecked = true;
            finish();
            return;
        }
        recheck();
    });
}

void FreeSkippedJob::giveUp(const QString &error)
{
    if (!m_input.running) {
        finish(error);
        return;
    }
    startTorrent(error, [this, error](bool) { finish(error); });
}

void FreeSkippedJob::startTorrent(const QString &before, const std::function<void(bool)> &then)
{
    if (!m_input.checks.isNull() &&
        m_input.checks->giveBack(m_input.hash) != CheckedStart::Start::Now) {
        m_changed = false;
        log(QStringLiteral("%1 isn't started now").arg(m_input.name));
        then(false);
        return;
    }
    Q_EMIT step(QStringLiteral("starting"));
    m_client->start({m_input.hash})->then(this, [this, before, then](const Result<Done> &r) {
        if (switched())
            return;
        if (!m_input.checks.isNull())
            m_input.checks->onStartResult({m_input.hash}, r.isError() ? r.error() : ApiError());
        if (r.isError()) {
            const QString why = r.error().toString();
            finish(before.isEmpty() ? tr("couldn't start it again: %1").arg(why)
                                    : tr("%1; couldn't start it again: %2").arg(before, why));
            return;
        }
        m_outcome.started = true;
        m_changed = false;
        log(QStringLiteral("started %1 again").arg(m_input.name));
        then(true);
    });
}

void FreeSkippedJob::recheck()
{
    if (!m_plan.recheck) {
        finish();
        return;
    }
    // C17 D3: only a v1-only torrent gets here; a hybrid never does (#115), nor a v2-only
    // torrent (C29, #182).
    Q_EMIT step(QStringLiteral("rechecking"));
    QPointer<FreeSkippedJob> self(this);
    const auto answer = [self](const Result<Done> &r) {
        if (self.isNull() || self->switched())
            return;
        if (!self->m_input.checks.isNull())
            self->m_input.checks->borrowedIsChecked(self->m_input.hash,
                                                    r.isError() ? r.error() : ApiError());
        if (r.isError()) {
            QString why = tr("couldn't recheck it: %1").arg(r.error().toString());
            if (!self->m_input.checks.isNull() && self->m_input.checks->reads(self->m_input.hash))
                why += tr("; omaseed asks again");
            self->finish(why);
            return;
        }
        self->m_outcome.rechecked = true;
        log(QStringLiteral("rechecking %1").arg(self->m_input.name));
        self->finish();
    };
    if (m_input.recheck)
        m_input.recheck(answer);
    else
        m_client->recheck({m_input.hash})->then(this, answer);
}

void FreeSkippedJob::finish(const QString &error)
{
    m_outcome.error = error;
    m_outcome.ok = error.isEmpty();
    if (!error.isEmpty())
        log(QStringLiteral("%1: %2").arg(m_input.name, error));
    m_busy = false;
    Q_EMIT finished(m_outcome);
}

} // namespace omaseed::core
