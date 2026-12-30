#pragma once

// The run behind "Free the space…" (docs/44 §2 F2, §7; DECISIONS C17 D3, #118).
//
// FreeSkippedJob: stop the torrent so nothing writes while files go, read its skipped files
// again (the files' priorities, its pieces and what is open now, so a file wanted again since
// the sheet opened, or opened by a player, stays), delete those SkippedOnDisk::plan() says go,
// start it again if it was running, and recheck only when a file holding downloaded pieces
// went on a v1-only torrent. In error it writes nothing and isn't stopped here: its recheck stops
// it (Input::recheck). A Pause Torrents pressed meanwhile keeps it stopped until its resume, a
// person's stop for good, and one whose server is left starts when that server is back
// (Input::checks; DECISIONS C96 PT3, PT5). Never a recheck on a hybrid (#115) or a v2-only torrent
// (C29, #182): such files stay there.
//
// It talks to the server through EngineClient. Adding a hybrid or a v2-only torrent again
// (C29), which frees what this can't, is qBittorrent's: engines/qbt/AddAgainJob.
//
// Each step is logged ("free space: …"), the way omaseed logs what it does to a server.

#include "core/ServerSession.hpp"
#include "core/SkippedOnDisk.hpp"
#include "core/engines/EngineClient.hpp"

#include <QFile>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

namespace omaseed::core {

class CheckedStart;

class FreeSkippedJob : public QObject
{
    Q_OBJECT

public:
    struct Input
    {
        /// The server it is for: once over, nothing more is sent or deleted (#385, DECISIONS C70).
        ServerSession session;
        QString hash;
        QString name;
        bool running = false; ///< started before: stopped first, started after
        /// Under a check, and stopped but for that (TorrentModel::stoppedUnder): not started after.
        bool stoppedUnder = false;
        /// Keeps that it is to be started, and says whether it may be. Without it, it always is.
        QPointer<CheckedStart> checks;
        HashVersion version = HashVersion::V1;
        qint64 torrentSize = 0;
        SkippedOnDisk::LocalPathOf localPathOf;
        QString contentLocal;
        QStringList sharedRoots;
        /// The folders the library is saved in (SkippedOnDisk::readPlaces); empty: text alone.
        QStringList folders;
        QString procRoot = QStringLiteral("/proc");
        SkippedOnDisk::AllocatedReader reader = SkippedOnDisk::readAllocated;
        std::function<bool(const QString &)> remove = [](const QString &path) {
            return QFile::remove(path);
        };
        /// Rechecks it instead of the client's own recheck, and answers: for one in error, which
        /// the job doesn't stop, and whose check qBittorrent never ends then (#415). Empty: the
        /// client's.
        std::function<void(const std::function<void(const Result<Done> &)> &answer)> recheck;
        int pollMs = 500;
        int stopTimeoutMs = 20000;
    };
    struct Outcome
    {
        bool ok = false;
        QString error;
        int deleted = 0;
        qint64 freed = 0;
        int kept = 0;       ///< files that held space and stayed
        QStringList failed; ///< deletes the disk refused
        QStringList openBy; ///< the programs that held a file open, so it stayed
        bool started = false;
        bool rechecked = false;
    };

    explicit FreeSkippedJob(EngineClient *client, QObject *parent = nullptr);

    void start(const Input &input);
    bool isBusy() const { return m_busy; }

Q_SIGNALS:
    /// "stopping", "deleting", "starting", "rechecking".
    void step(const QString &what);
    void finished(const omaseed::core::FreeSkippedJob::Outcome &outcome);

private:
    /// Whether that server was left; it is finished then.
    bool switched();
    void waitStopped(int waited);
    void waitStartedThenStop(int waited);
    void readAndDelete();
    void startAgain();
    /// Starts it, or leaves that to Input::checks; `then` with true once it was started, false when
    /// it wasn't to be now. Its start refused, the job ends: `before`, and why.
    void startTorrent(const QString &before, const std::function<void(bool started)> &then);
    /// Ends it with `error`, the torrent started again if it was stopped for this (#389).
    void giveUp(const QString &error);
    void recheck();
    void finish(const QString &error = QString());

    QPointer<EngineClient> m_client;
    Input m_input;
    QString m_server; ///< Input::checks' then
    Outcome m_outcome;
    FreePlan m_plan;
    FilePlaces m_places;    ///< where the library's folders are, read with m_placed at stake
    QSet<QString> m_placed; ///< the files it was read for
    bool m_changed = false; ///< started or stopped here, and not back as it was yet
    bool m_cycled = false;  ///< started and stopped once so qBittorrent let go of the files
    bool m_busy = false;
};

} // namespace omaseed::core
