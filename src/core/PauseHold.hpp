#pragma once

// PauseHold — Pause Torrents and Resume Torrents (DECISIONS C36 M10, amending C13 D24 a and
// C20's stop all and start all): the torrents a pause stopped, held per server until a resume
// starts exactly those again.
//
// Start all used to send qBittorrent `hashes=all`, so it also started torrents kept stopped on
// purpose. Pause asks the server which torrents run (EngineClient::running(), qBittorrent's
// `filter=running`: anything not stopped, queued, stalled, checking and errored ones included),
// writes them into the store before the stop is sent (a crash can't lose them), and stops exactly
// those (never `all`, so a torrent added meanwhile isn't caught). A force-started one is held as
// such and comes back forced. A second pause while one is held adds what runs now. A stop the
// server refused takes the new ones back out; one that may have landed (a network error, a timeout,
// a switch cancelling it) keeps them: a resume's start is a no-op for a torrent already running.
//
// Resume asks which torrents are stopped (EngineClient::stoppedAmong(), `filter=stopped`) and
// starts the held ones among them, then forgets the server's record. A held torrent removed
// meanwhile, or started by hand, is skipped, never sent. A resume that fails keeps the record.
//
// A stop may land a moment after the server answered it (Transmission: `torrent_stop` answers
// while the torrent still reads running; C14 E4, #85). So a resume within `settleMs()` of this
// hold's own stop on that server asks again, every `kSettleStepMs`, while some held torrent
// doesn't read stopped yet, and only then skips it. App sets the window per engine; 0 (none)
// for qBittorrent, whose stop has landed when it answers.
//
// What omaseed stopped itself and is to start (setOwned: a check under way, DECISIONS C88 PE1) is
// held with the rest, but neither stopped again (that would cut its check) nor started by the
// resume: whoever stopped it starts it once the hold is gone, or takes it out (release()). One
// known to be stopped under what it reads (setStopped: qBittorrent lists a stopped torrent as
// running while it is checked) isn't held.
//
// One a person stops, or starts by name, leaves the hold (release()). So does one that was removed
// and added again (DECISIONS C96 PT2): the hold keeps when each was added to the server, and the
// same hash with another time is another torrent, unless whoever owns it did that. One missing from
// a list isn't taken as removed: a server that starts lists its torrents a few at a time.
//
// Per server: the store keeps `{ "<server id>": { "hashes": [...], "forced": [...],
// "added": { "<hash>": <seconds> } } }`; App
// writes it to state.json, so a hold outlives a restart. A reply is booked to the server the
// call was made on, whatever server omaseed is on when it comes.

#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>

namespace omaseed::core {

class ApiError;
class EngineClient;
struct RunningTorrent;

class PauseHold : public QObject
{
    Q_OBJECT
    /// A pause is held on the current server: the menu offers Resume Torrents.
    Q_PROPERTY(bool held READ held NOTIFY changed)
    /// How many torrents it holds there.
    Q_PROPERTY(int count READ count NOTIFY changed)
    /// A pause or a resume is on its way; another is refused until it ends.
    Q_PROPERTY(bool busy READ busy NOTIFY changed)

public:
    explicit PauseHold(QObject *parent = nullptr);

    void setClient(EngineClient *client);
    /// The server omaseed is on ("" for none).
    void setServer(const QString &id);
    QString server() const { return m_server; }
    /// #385 (DECISIONS C70): the server is being left or edited. A resume waiting to ask it again
    /// ends here, its record kept: nothing is in flight then for the switch to cancel, and its
    /// next question would go to the next server.
    void leaveServer();

    /// Every server's held torrents, as state.json keeps them.
    QJsonObject store() const { return m_store; }
    void setStore(const QJsonObject &store);

    void setOwned(std::function<QStringList()> owned) { m_owned = std::move(owned); }
    void setStopped(std::function<bool(const QString &)> stopped)
    {
        m_stopped = std::move(stopped);
    }
    /// When a torrent of the current server was added to it, in seconds; 0 when not known.
    void setAddedOn(std::function<qint64(const QString &)> addedOn)
    {
        m_addedOn = std::move(addedOn);
    }
    /// The current server's list came in: a held torrent added again since is let go.
    void onSynced();
    /// They are to stay stopped, or were started by name: the current server's hold forgets them,
    /// a pause on its way doesn't take them, and a resume doesn't start those it has yet to send.
    void release(const QStringList &hashes);

    bool held() const { return count() > 0; }
    int count() const;
    bool busy() const { return m_busy; }
    /// The current server's held hashes, sorted.
    QStringList hashes() const;
    /// Those of them held force-started, sorted.
    QStringList forced() const;

    /// Stops what runs on the current server and holds it. False when it can't be sent: no
    /// client or server, or one already on its way.
    Q_INVOKABLE bool pause();
    /// Starts what the current server holds and forgets it. False with nothing held, or as
    /// pause.
    Q_INVOKABLE bool resume();

    /// How long after its stop was answered a resume waits for that stop to land (ms); 0 for
    /// an engine whose stop has landed when it answers.
    int settleMs() const { return m_settleMs; }
    void setSettleMs(int ms) { m_settleMs = ms; }
    /// How often a resume in that window asks again (ms).
    static constexpr int kSettleStepMs = 500;

Q_SIGNALS:
    void changed();
    /// `store()` moved: App writes it to state.json at once.
    void storeChanged();
    /// A pause ended: `count` torrents stopped; `error` empty when it went through.
    void paused(int count, const QString &error);
    /// A resume ended: `count` started, `skipped` held but gone or already running.
    void resumed(int count, int skipped, const QString &error);
    /// A resume is sending a start (or a force start) for `hashes` (DECISIONS C39).
    void starting(const QStringList &hashes);

private:
    struct Entry
    {
        QSet<QString> hashes;
        QSet<QString> forced;
        QHash<QString, qint64> added; ///< those it is known for
    };

    QSet<QString> owned() const;
    qint64 addedOn(const QString &hash) const { return m_addedOn ? m_addedOn(hash) : 0; }
    Entry entry(const QString &server) const;
    void setEntry(const QString &server, const Entry &entry);
    void finish();
    void pauseListed(const QString &server, const QList<RunningTorrent> &running);
    void askStopped(const QString &server);
    void resumeListed(const QString &server, const QStringList &stopped);
    void startForced(const QString &server, const QStringList &listed, int started, int skipped);
    void resumeFailed(const ApiError &error);

    QPointer<EngineClient> m_client;
    QJsonObject m_store;
    QString m_server;
    std::function<QStringList()> m_owned;
    std::function<bool(const QString &)> m_stopped;
    std::function<qint64(const QString &)> m_addedOn;
    QSet<QString> m_released; ///< since the pause or resume on its way began
    bool m_busy = false;
    int m_settleMs = 0;
    /// Since this hold's last stop was answered, and on which server.
    QElapsedTimer m_sinceStop;
    QString m_stoppedOn;
    /// Runs while a resume waits to ask m_stoppedOn again.
    QTimer m_settleTimer;
};

} // namespace omaseed::core
