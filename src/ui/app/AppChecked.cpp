// App's checks: a recheck, and torrents pointed at files found elsewhere (`do locate`, "download
// the rest there"). One that ran is stopped first and started by CheckedStart, only once its files
// are read whole (DECISIONS C88 PE1; #415, #418). Kept out of App.cpp so it reads as one piece.
#include "ui/app/App.hpp"

#include "core/CheckReading.hpp"
#include "core/CheckedStart.hpp"
#include "core/PauseHold.hpp"
#include "core/ProblemLog.hpp"
#include "core/StateFile.hpp"
#include "core/TorrentModel.hpp"
#include "core/TorrentStory.hpp"
#include "core/engines/deluge/DelugeTorrentsImport.hpp"
#include "core/engines/qbt/TorrentsImport.hpp"

#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>
#include <optional>

namespace omaseed::app {

using namespace omaseed::core;

namespace {

/// state.json: server id → the torrents kept as stopped (TorrentModel::stopsUnder).
const QString kStoppedUnder = QStringLiteral("stoppedUnder");

/// None for the window's own act (its word is empty).
template<typename Act>
std::optional<Act> agentOf(const Act &act)
{
    return act.word.isEmpty() ? std::nullopt : std::optional<Act>(act);
}

} // namespace

void App::setupCheckedStart()
{
    m_checkedStart = new CheckedStart(this);
    m_checkedStart->setTorrents(m_engine->torrents());
    m_checkedStart->setStore(StateFile::readSection(QStringLiteral("checkedStart")));
    m_checkedStart->setPauseHold(m_pauseHold);
    m_pauseHold->setOwned([this]() {
        // One being added again is started once it is back and read, never by a resume.
        return m_checkedStart->starting() + (m_move ? m_move->stoppedToRun() : QStringList()) +
               m_addingAgain;
    });
    m_pauseHold->setStopped([this](const QString &hash) {
        return hash == m_freeingStopped || m_engine->torrents()->stoppedUnder(hash).value_or(false);
    });
    m_pauseHold->setAddedOn([this](const QString &hash) -> qint64 {
        const QDateTime at = m_engine->torrents()->torrent(hash).addedOn;
        return at.isValid() ? at.toSecsSinceEpoch() : 0;
    });
    connect(m_engine, &SyncEngine::synced, m_pauseHold, &PauseHold::onSynced);
    connect(m_checkedStart, &CheckedStart::storeChanged, this, [this]() {
        writeStateSection(QStringLiteral("checkedStart"), m_checkedStart->store());
    });
    connect(this, &App::serverLeft, m_checkedStart, &CheckedStart::leaveServer);
    connect(this, &App::serverChanged, this, [this]() {
        m_checkedStart->setServer(m_demoMode || !m_hasServer ? QString() : m_server.id);
    });
    connect(m_engine, &SyncEngine::synced, m_checkedStart, &CheckedStart::onSynced);
    // A stop that an error or a check hides is known for having been seen before it: it is kept
    // over a restart.
    connect(this, &App::serverChanged, this, [this]() {
        if (m_demoMode || !m_hasServer || m_engine->torrents()->count() > 0)
            return;
        const QStringList kept =
            StateFile::readSection(kStoppedUnder).value(m_server.id).toVariant().toStringList();
        m_stoppedUnder = QSet<QString>(kept.cbegin(), kept.cend());
        m_engine->torrents()->setStopsUnder(kept);
    });
    connect(m_engine, &SyncEngine::synced, this, [this]() {
        const QSet<QString> now = m_engine->torrents()->stopsUnder();
        if (m_demoMode || m_server.id.isEmpty() || now == m_stoppedUnder)
            return;
        m_stoppedUnder = now;
        QJsonObject all = StateFile::readSection(kStoppedUnder);
        if (now.isEmpty())
            all.remove(m_server.id);
        else
            all.insert(m_server.id, QJsonArray::fromStringList(now.values()));
        writeStateSection(kStoppedUnder, all);
    });
    connect(m_checkedStart, &CheckedStart::stopRequested, this, [this](const QStringList &hashes) {
        m_client->stop(hashes);
    });
    connect(
        m_checkedStart, &CheckedStart::recheckRequested, this, [this](const QStringList &hashes) {
            m_engine->problems()->noteRechecked(hashes); // C17 D3
            const ServerSession session = m_sessions.current();
            m_client->recheck(hashes)->then(
                this, [this, hashes, session](const Result<Done> &result) {
                    if (!session.over())
                        m_checkedStart->onRecheckResult(
                            hashes, result.isError() ? result.error() : ApiError());
                });
        });
    connect(m_checkedStart,
            &CheckedStart::startThenStopRequested,
            this,
            [this](const QStringList &hashes) {
                m_engine->problems()->noteStarted(hashes); // DECISIONS C39
                const ServerSession session = m_sessions.current();
                const auto over = [this, hashes, session](const Result<Done> &result) {
                    if (!session.over())
                        m_checkedStart->onStartThenStopResult(
                            hashes, result.isError() ? result.error() : ApiError());
                };
                m_client->start(hashes)->then(
                    this, [this, hashes, session, over](const Result<Done> &started) {
                        if (started.isError() || session.over())
                            over(started);
                        else
                            m_client->stop(hashes)->then(this, over);
                    });
            });
    connect(m_checkedStart, &CheckedStart::startRequested, this, [this](const QStringList &hashes) {
        m_engine->problems()->noteStarted(hashes); // DECISIONS C39
        const ServerSession session = m_sessions.current();
        m_client->start(hashes)->then(this, [this, hashes, session](const Result<Done> &result) {
            if (session.over())
                return;
            m_checkedStart->onStartResult(hashes, result.isError() ? result.error() : ApiError());
            m_engine->readErrorStops();
        });
    });
    connect(m_checkedStart,
            &CheckedStart::ended,
            this,
            [this](const QString &hash, CheckedStart::Why why, int percent) {
                sayStaysStopped(hash, why == CheckedStart::Why::Errored, percent);
            });
}

bool App::startsOnceWhole(const QString &hash) const
{
    return m_checkedStart->starts(hash);
}

void App::askWhichRan(const QStringList &hashes,
                      const std::function<void(const Result<SyncEngine::Ran> &)> &done)
{
    // omaseed stopped these, nobody else. And Transmission stops a torrent in error, but starts one
    // that lost its files by itself after a check: there the error says it was to run.
    QStringList known;
    for (const QString &hash : hashes) {
        if (m_checkedStart->stoppedRunning(hash) ||
            (addEngine() == EngineKind::Transmission &&
             CheckReading::startsByItself(m_engine->torrents()->torrent(hash))))
            known << hash;
    }
    m_engine->askRan(hashes, [known, done](const Result<SyncEngine::Ran> &answer) {
        if (answer.isError()) {
            done(answer.error());
            return;
        }
        SyncEngine::Ran ran = answer.value();
        for (const QString &hash : known) {
            if (!ran.ran.contains(hash))
                ran.ran << hash;
        }
        done(ran);
    });
}

void App::checkStopped(const QStringList &hashes,
                       const QStringList &stopped,
                       const QString &path,
                       const std::function<void()> &pointed,
                       const std::function<void(const Result<Done> &)> &answer)
{
    const ServerSession session = m_sessions.current();
    // Refused: as they were. No answer: they may be stopped or pointed, and the polls tell. Left
    // with their server: m_checkedStart takes them up there when it is back.
    const auto fail = [this, session, hashes, answer](const ApiError &error, bool wereStopped) {
        if (!session.over()) {
            if (error.leavesUnknown())
                m_checkedStart->go(hashes, false);
            else
                m_checkedStart->undo(hashes, wereStopped);
        }
        answer(error);
    };
    const auto point = [this, session, hashes, path, pointed, answer, fail]() {
        if (path.isEmpty()) {
            m_checkedStart->go(hashes);
            answer(Done());
            return;
        }
        m_client->pointAt(hashes, path)
            ->then(this,
                   [this, session, hashes, pointed, answer, fail](const Result<Done> &result) {
                       if (result.isError() || session.over()) {
                           fail(result.isError() ? result.error()
                                                 : ApiError(ApiError::Kind::Cancelled, QString()),
                                true);
                           return;
                       }
                       if (pointed)
                           pointed();
                       m_checkedStart->go(hashes);
                       answer(result);
                   });
    };
    QStringList stop = hashes;
    stop.removeIf([&](const QString &hash) { return stopped.contains(hash); });
    if (stop.isEmpty()) {
        point();
        return;
    }
    m_client->stop(stop)->then(this, [session, point, fail](const Result<Done> &result) {
        if (result.isError())
            fail(result.error(), false);
        else if (session.over())
            fail(ApiError(ApiError::Kind::Cancelled, QString()), false);
        else
            point();
    });
}

void App::recheck(const QStringList &hashes)
{
    recheck(hashes, AgentAct());
}

bool App::recheck(const QStringList &hashes, const AgentAct &act)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("recheck"), hashes.size()) || !m_hasServer)
        return false;
    // #418: in error and not stopped, qBittorrent's check never ends; and one that wasn't
    // downloading isn't to begin over files that turn out changed. The others are the engine's.
    QStringList failed;
    QStringList others;
    for (const QString &hash : hashes) {
        const TorrentPhase phase = m_engine->torrents()->torrent(hash).status.phase;
        (phase == TorrentPhase::Errored || phase == TorrentPhase::Missing ? failed : others)
            << hash;
    }
    const auto answer = tableAnswer(QStringLiteral("recheck"),
                                    hashes,
                                    QString(),
                                    failed.isEmpty() || others.isEmpty() ? 1 : 2,
                                    agentOf(act));
    if (!others.isEmpty()) {
        // Board 44 §2: a hybrid that errors after this is libtorrent's hybrid error (C17 D3).
        m_engine->problems()->noteRechecked(others);
        m_client->recheck(others)->then(this, answer);
    }
    if (failed.isEmpty())
        return true;
    recheckFailed(failed, answer);
    return true;
}

void App::recheckFailed(const QStringList &failed,
                        const std::function<void(const Result<Done> &)> &answer)
{
    const ServerSession session = m_sessions.current();
    askWhichRan(failed, [this, session, failed, answer](const Result<SyncEngine::Ran> &ran) {
        if (ran.isError() || session.over()) {
            answer(ran.isError() ? ran.error() : ApiError(ApiError::Kind::Cancelled, QString()));
            return;
        }
        for (const QString &hash : failed) {
            const bool runs = ran.value().ran.contains(hash);
            m_checkedStart->add(
                {hash},
                QString(),
                ran.value().of(hash),
                runs && CheckedStart::wasDownloading(m_engine->torrents()->torrent(hash)));
        }
        checkStopped(failed, ran.value().stopped, QString(), {}, answer);
    });
}

bool App::locate(const QStringList &hashes, const QString &path, const AgentAct &act, bool fills)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("locate"), hashes.size()) || !m_hasServer)
        return false;
    // C50 GT2: nothing moves; the engine's progress after a re-point isn't to be read
    // (research/294-locate), so the recheck always follows, and says. The files there are the
    // torrent's by name and size alone: until they are read whole it doesn't run (C88 PE1).
    const auto answer = tableAnswer(QStringLiteral("locate"), hashes, path, 1, agentOf(act));
    // The story says it was located, not moved outside omaseed: the poll that sees the new
    // save path may come before pointAt's answer, so it is marked before it is sent.
    QHash<QString, QString> was;
    const QString server = storyServerId();
    for (const QString &hash : hashes) {
        was.insert(hash, m_engine->torrents()->torrent(hash).savePath);
        m_locatedAt.insert(server + QLatin1Char('\n') + hash, QDateTime::currentDateTimeUtc());
    }
    const bool byAgent = !act.word.isEmpty();
    const auto fail = [this, hashes, answer, server](const ApiError &error) {
        for (const QString &hash : hashes)
            m_locatedAt.remove(server + QLatin1Char('\n') + hash);
        answer(error);
    };
    const ServerSession session = m_sessions.current();
    askWhichRan(hashes,
                [this, session, hashes, was, path, byAgent, fills, answer, fail](
                    const Result<SyncEngine::Ran> &ran) {
                    if (ran.isError() || session.over()) {
                        fail(ran.isError() ? ran.error()
                                           : ApiError(ApiError::Kind::Cancelled, QString()));
                        return;
                    }
                    for (const QString &hash : hashes)
                        m_checkedStart->add({hash}, path, ran.value().of(hash), fills);
                    checkStopped(
                        hashes,
                        ran.value().stopped,
                        path,
                        [this, was, path, byAgent]() { recordLocated(was, path, byAgent); },
                        [answer, fail](const Result<Done> &result) {
                            if (result.isError())
                                fail(result.error());
                            else
                                answer(result);
                        });
                });
    return true;
}

void App::staysStopped(const QStringList &hashes)
{
    m_checkedStart->leave(hashes); // out of a pause's hold too (C96 PT1)
    for (const QString &hash : hashes)
        m_addingAgain.removeAll(hash);
    m_checkedStart->leave(m_move->noteStopped(hashes));
    // #409: a link stopped for its names, by the look under way or one that was cut off.
    if (m_delugeLinksFinisher)
        m_delugeLinksFinisher->noteStopped(hashes);
    else if (delugeEngine() != nullptr)
        DelugeTorrentsImport::noteStopped(TorrentsImport::Journal::pathFor(m_server.id), hashes);
}

std::function<void(const Result<Done> &)> App::runsAgain(const QStringList &hashes)
{
    m_engine->problems()->noteStarted(hashes); // DECISIONS C39
    m_checkedStart->fill(hashes);
    m_move->noteStarted(hashes);
    // C96 PT3: started by name, one leaves the pause that holds it, once the server took that. Not
    // while a pause is on its way: that one was pressed after it.
    const QStringList hold = m_pauseHold->hashes();
    QStringList held = hashes;
    held.removeIf([&hold](const QString &hash) { return !hold.contains(hash.toLower()); });
    return [this, held, session = m_sessions.current()](const Result<Done> &result) {
        if (!result.isError() && !held.isEmpty() && !session.over() && !m_pauseHold->busy())
            m_pauseHold->release(held);
    };
}

void App::sayLeftStopped(const QString &id, const QString &name)
{
    QJsonObject stops = StateFile::readSection(kStoppedUnder);
    if (stops.contains(id)) {
        stops.remove(id);
        writeStateSection(kStoppedUnder, stops);
    }
    if (m_server.id == id)
        m_stoppedUnder.clear();
    const int links = DelugeTorrentsImport::linksStopped(TorrentsImport::Journal::pathFor(id));
    if (const int left = m_checkedStart->forgetServer(id) + links; left > 0)
        sayCutOff(tr("%n torrents omaseed had stopped stay stopped", "", left),
                  tr("%1 was removed").arg(name));
}

void App::sayStaysStopped(const QString &hash, bool failed, int percent)
{
    const Torrent torrent = m_engine->torrents()->torrent(hash);
    StoryEntry entry;
    entry.at = QDateTime::currentDateTimeUtc();
    entry.hash = hash;
    entry.what = StoryEntry::What::Place;
    entry.now = torrent.savePath;
    entry.by = StoryEntry::By::Omaseed;
    entry.cause = QStringLiteral("check");
    entry.causeName = failed         ? QStringLiteral("error")
                      : percent >= 0 ? QString::number(percent)
                                     : QString();
    writeEntries(storyServerId(), {entry});
    auto [title, detail] = TorrentStory::placeWords(entry);
    title[0] = title.at(0).toLower();
    qInfo().noquote() << QStringLiteral("%1: %2 · %3").arg(torrent.name, title, detail);
    Q_EMIT actionFailed(QString(), QStringLiteral("%1: %2 · %3").arg(torrent.name, title, detail));
}

} // namespace omaseed::app
