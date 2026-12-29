// App's checks: a recheck, and torrents pointed at files found elsewhere (`do locate`, "download
// the rest there"). One that ran is stopped first and started by CheckedStart, only once its files
// are read whole (DECISIONS C88 PE1; #415, #418). Kept out of App.cpp so it reads as one piece.
#include "ui/app/App.hpp"

#include "core/CheckedStart.hpp"
#include "core/ProblemLog.hpp"
#include "core/StateFile.hpp"
#include "core/TorrentStory.hpp"

#include <algorithm>
#include <optional>

namespace omaseed::app {

using namespace omaseed::core;

namespace {

/// Transmission's error of a torrent asked to start while its files were gone. It still starts it
/// by itself once a verify has read files there, whatever they read, a stop or not
/// (research/415-point-in-error).
bool startsByItself(const Torrent &torrent)
{
    return torrent.status.phase == TorrentPhase::Errored &&
           torrent.errorMessage.contains(QLatin1String("No data found"), Qt::CaseInsensitive);
}

/// It was downloading, so what its files lack is its to fill. An error may read 0 % on
/// qBittorrent, whatever it had, so one that was whole once is taken as whole.
bool wasDownloading(const Torrent &torrent)
{
    return !torrent.completionOn.isValid() || (torrent.progress > 0 && torrent.progress < 1);
}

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
    m_checkedStart->setHold([this]() { return m_pauseHold->held(); });
    connect(m_checkedStart, &CheckedStart::storeChanged, this, [this]() {
        writeStateSection(QStringLiteral("checkedStart"), m_checkedStart->store());
    });
    connect(this, &App::serverLeft, m_checkedStart, &CheckedStart::leaveServer);
    connect(this, &App::serverChanged, this, [this]() {
        m_checkedStart->setServer(m_demoMode || !m_hasServer ? QString() : m_server.id);
    });
    connect(m_engine, &SyncEngine::synced, m_checkedStart, &CheckedStart::onSynced);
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
                      const std::function<void(const Result<Ran> &)> &done)
{
    QStringList ask;
    QStringList remembered;
    for (const QString &hash : hashes) {
        const Torrent torrent = m_engine->torrents()->torrent(hash);
        if (torrent.status.phase == TorrentPhase::Stopped)
            continue;
        if (addEngine() == EngineKind::Transmission && startsByItself(torrent))
            remembered << hash;
        else
            ask << hash;
    }
    if (ask.isEmpty()) {
        done(Ran{remembered, remembered});
        return;
    }
    // qBittorrent's state says only "error"; whether a person stopped it is asked (C20).
    m_client->stoppedAmong(ask)->then(
        this, [ask, remembered, done](const Result<QStringList> &stopped) {
            if (stopped.isError()) {
                done(stopped.error());
                return;
            }
            Ran ran{ask, remembered};
            ran.ran.removeIf([&](const QString &hash) { return stopped.value().contains(hash); });
            ran.ran << remembered;
            done(ran);
        });
}

void App::checkStopped(const QStringList &hashes,
                       const Ran &ran,
                       const QString &path,
                       const std::function<void()> &pointed,
                       const std::function<void(const Result<Done> &)> &answer)
{
    const ServerSession session = m_sessions.current();
    QStringList stop = ran.ran;
    stop.removeIf([&](const QString &hash) { return ran.remembered.contains(hash); });

    // Refused: as they were. No answer: they may be stopped or pointed, and the polls tell. Left
    // with their server: m_checkedStart takes them up there when it is back.
    const auto fail = [this, session, hashes, stop, answer](const ApiError &error, bool stopped) {
        if (!session.over()) {
            if (error.leavesUnknown()) {
                m_checkedStart->go(hashes);
            } else {
                m_checkedStart->drop(hashes);
                if (stopped && !stop.isEmpty()) {
                    m_engine->problems()->noteStarted(stop);
                    m_client->start(stop);
                }
            }
        }
        answer(error);
    };
    const auto ready = [this, session, hashes, ran, answer, fail]() {
        if (ran.remembered.isEmpty()) {
            m_checkedStart->go(hashes);
            answer(Done());
            return;
        }
        // Transmission forgets that it is to start them only once they did and were stopped.
        m_engine->problems()->noteStarted(ran.remembered);
        m_client->start(ran.remembered)
            ->then(this, [this, session, hashes, ran, answer, fail](const Result<Done> &started) {
                if (started.isError() || session.over()) {
                    fail(started.isError() ? started.error()
                                           : ApiError(ApiError::Kind::Cancelled, QString()),
                         false);
                    return;
                }
                m_client->stop(ran.remembered)
                    ->then(this, [this, session, hashes, answer, fail](const Result<Done> &off) {
                        if (off.isError()) {
                            fail(off.error(), false);
                            return;
                        }
                        if (!session.over())
                            m_checkedStart->go(hashes);
                        answer(off);
                    });
            });
    };
    const auto point = [this, session, hashes, path, pointed, ready, fail]() {
        if (path.isEmpty()) {
            ready();
            return;
        }
        m_client->pointAt(hashes, path)
            ->then(this, [session, pointed, ready, fail](const Result<Done> &result) {
                if (result.isError()) {
                    fail(result.error(), true);
                    return;
                }
                if (session.over()) {
                    fail(ApiError(ApiError::Kind::Cancelled, QString()), true);
                    return;
                }
                if (pointed)
                    pointed();
                ready();
            });
    };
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
    const auto plain = [this](const QStringList &those,
                              const std::function<void(const Result<Done> &)> &answer) {
        // Board 44 §2: a hybrid that errors after this is libtorrent's hybrid error (C17 D3).
        m_engine->problems()->noteRechecked(those);
        m_client->recheck(those)->then(this, answer);
    };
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
    if (!others.isEmpty())
        plain(others, answer);
    if (failed.isEmpty())
        return true;
    const ServerSession session = m_sessions.current();
    askWhichRan(failed, [this, session, failed, plain, answer](const Result<Ran> &ran) {
        if (ran.isError() || session.over()) {
            answer(ran.isError() ? ran.error() : ApiError(ApiError::Kind::Cancelled, QString()));
            return;
        }
        QStringList stopped = failed;
        stopped.removeIf([&](const QString &hash) { return ran.value().ran.contains(hash); });
        if (ran.value().ran.isEmpty()) {
            plain(stopped, answer);
            return;
        }
        for (const QString &hash : ran.value().ran)
            m_checkedStart->add(
                {hash}, QString(), true, wasDownloading(m_engine->torrents()->torrent(hash)));
        checkStopped(ran.value().ran,
                     ran.value(),
                     QString(),
                     {},
                     [session, stopped, plain, answer](const Result<Done> &result) {
                         if (result.isError() || session.over() || stopped.isEmpty())
                             answer(result);
                         else
                             plain(stopped, answer);
                     });
    });
    return true;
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
    askWhichRan(
        hashes,
        [this, session, hashes, was, path, byAgent, fills, answer, fail](const Result<Ran> &ran) {
            if (ran.isError() || session.over()) {
                fail(ran.isError() ? ran.error() : ApiError(ApiError::Kind::Cancelled, QString()));
                return;
            }
            for (const QString &hash : hashes)
                m_checkedStart->add({hash}, path, fills || ran.value().ran.contains(hash), fills);
            checkStopped(
                hashes,
                ran.value(),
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
