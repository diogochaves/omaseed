#pragma once

// AltPresets — turtle and burst, two presets for qBittorrent's one set of alternative limits
// (DECISIONS C32 D8 a, amending C4 D1–D2 and C13's alternative-limits row).
//
// qBittorrent keeps one alternative set, and its scheduler turns on whatever set is stored.
// So turtle *is* that set at rest: the server's `alt_dl_limit`/`alt_up_limit`, which its
// schedule and every other client see. Burst is omaseed's own preset: picking it reads the set
// and saves it as the turtle (in the store, before anything is written, so a crash can't lose
// it; the pick fails when it can't be read), writes burst's
// limits over the set and turns the alternative limits on. When burst ends (picked off or
// turtle, its time up, omaseed quitting) the set is read first: still burst's, the turtle is
// written back; a limit that is anything else someone chose meanwhile, and it stays, the turtle's
// from then on (C85 RC4). The alternative limits then stay on for turtle, go off for off, and
// follow the schedule otherwise. A burst found running when omaseed starts (it crashed, or quit
// before the write landed) is ended at its time: at once if that has passed or it had none, else
// when it comes; a limit someone else changed meanwhile stays then too, and with both changed the
// burst is forgotten. An end the server didn't take is owed: it is sent again until it lands,
// every kTickMs while the server answers and as soon as it does again (#395).
//
// Per server: the presets, the burst's length and the last pick live in `store()` under the
// server's id; App keeps it in state.json. While a burst runs on a server omaseed has left,
// its record waits there and is ended the same way when omaseed is back on it (a switch
// cancels whatever the shared client still had in flight, so nothing is sent on the way out).
//
// Settings' turtle and burst rows read and write through it as they do a ServerPreferences
// (`values`, `has`, `pendingKeys`, `apply`): the turtle's keys go to the server at rest and to
// the saved copy while a burst runs; burst's keys stay here.

#include "core/ApiError.hpp"

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

#include <functional>
#include <utility>

namespace omaseed::core {

class GlobalState;
class EngineClient;
class ServerPreferences;
struct GlobalLimits;

class AltPresets : public QObject
{
    Q_OBJECT
    /// "off", "turtle" or "burst": what the server is on now, as omaseed names it.
    Q_PROPERTY(QString current READ current NOTIFY changed)
    /// omaseed's burst is written over the set on this server.
    Q_PROPERTY(bool burstOn READ burstOn NOTIFY changed)
    /// When it ends; invalid for "until I stop it", or with no burst.
    Q_PROPERTY(QDateTime burstUntil READ burstUntil NOTIFY changed)
    /// "turtle" or "burst": what A turns on (it flips the last one picked).
    Q_PROPERTY(QString lastPick READ lastPick NOTIFY changed)
    /// How long a burst lasts once picked: 30, 60 (the default) or 0, until it is stopped.
    Q_PROPERTY(int burstMinutes READ burstMinutes WRITE setBurstMinutes NOTIFY changed)
    /// The presets' limits in bytes/s, 0 for none: the turtle (the server's set at rest, the
    /// saved copy while a burst runs) and burst (↓ none, ↑ 2 MB/s by default).
    Q_PROPERTY(qint64 turtleDl READ turtleDl NOTIFY changed)
    Q_PROPERTY(qint64 turtleUp READ turtleUp NOTIFY changed)
    Q_PROPERTY(qint64 burstDl READ burstDl NOTIFY changed)
    Q_PROPERTY(qint64 burstUp READ burstUp NOTIFY changed)
    /// Off's limits in bytes/s, 0 for none: the server's global set (DECISIONS C67 WT1).
    Q_PROPERTY(qint64 offDl READ offDl NOTIFY changed)
    Q_PROPERTY(qint64 offUp READ offUp NOTIFY changed)
    /// "normal" or "turtle": what a burst hands back to when it ends, from the schedule at
    /// its end (a running burst's, or one picked now for burstMinutes; now for one until it
    /// is stopped). C67 WT1.
    Q_PROPERTY(QString burstThen READ burstThen NOTIFY changed)
    /// Settings' rows (as ServerPreferences): `alt_dl_limit`, `alt_up_limit` (the turtle),
    /// `burst_dl_limit`, `burst_up_limit`, `burst_minutes`.
    Q_PROPERTY(QVariantMap values READ values NOTIFY changed)
    Q_PROPERTY(bool loaded READ isLoaded NOTIFY changed)
    Q_PROPERTY(QStringList pendingKeys READ pendingKeys NOTIFY changed)

public:
    static constexpr qint64 kDefaultBurstUp = 2 * 1024 * 1024;
    static constexpr int kDefaultBurstMinutes = 60;
    static constexpr int kTickMs = 30 * 1000;

    explicit AltPresets(QObject *parent = nullptr);

    void setClient(EngineClient *client);
    void setPreferences(ServerPreferences *preferences);
    void setGlobalState(GlobalState *state);
    /// The time it works with; the system clock until set (tests).
    void setClock(std::function<QDateTime()> clock);
    /// How often a burst's end is looked at, and one that didn't land sent again; kTickMs until
    /// set (tests).
    void setTick(int ms) { m_tickMs = ms; }
    /// The server omaseed is on ("" for none, the demo, first run). A burst left running on
    /// it is looked at once its preferences have answered.
    void setServer(const QString &id);
    /// The server is left, or edited (C70 SS2; App::serverLeft): a pick still reading the turtle
    /// is dropped, and a burst here is looked at again once a server of this id answers.
    void leaveServer();

    /// Every server's presets and running burst, as state.json keeps them.
    QJsonObject store() const { return m_store; }
    void setStore(const QJsonObject &store);
    /// The store after a restore of a backup, which keeps what is running (DECISIONS C77 RS2):
    /// the burst goes on as it was.
    void reloadStore(const QJsonObject &store);

    QString current() const;
    bool burstOn() const;
    QDateTime burstUntil() const;
    QString lastPick() const;
    int burstMinutes() const;
    void setBurstMinutes(int minutes);
    qint64 turtleDl() const;
    qint64 turtleUp() const;
    qint64 burstDl() const;
    qint64 burstUp() const;
    qint64 offDl() const;
    qint64 offUp() const;
    QString burstThen() const;
    QVariantMap values() const;
    bool isLoaded() const;
    QStringList pendingKeys() const;

    Q_INVOKABLE bool has(const QString &key) const;
    Q_INVOKABLE QVariant value(const QString &key) const { return values().value(key); }
    /// `changes` holds a key of the presets (Settings routes them here).
    Q_INVOKABLE bool owns(const QVariantMap &changes) const;
    /// The presets' keys as above; any other key goes to the server's preferences.
    Q_INVOKABLE void apply(const QVariantMap &changes);

    /// "off", "turtle" or "burst". False when it can't be done yet (no server, the
    /// preferences not read).
    Q_INVOKABLE bool pick(const QString &kind);
    /// DECISIONS C67 WT2 a: as pick, but a burst lasts `minutes` from now (0 until it is
    /// stopped), and a running burst only has its end moved. The server's burstMinutes is not
    /// changed. Turtle and off ignore `minutes`; false for a negative one.
    Q_INVOKABLE bool pickFor(const QString &kind, int minutes);
    /// A: off while the alternative limits are on, else the last pick on.
    Q_INVOKABLE bool toggle();
    /// Ends a running burst now: the turtle written back unless someone else wrote the set, the
    /// alternative limits as the schedule has them.
    Q_INVOKABLE void endBurst();
    /// At quit: endBurst(), and waits up to `ms` for the server to take it.
    void endBurstAndWait(int ms);

Q_SIGNALS:
    void changed();
    /// `store()` moved: App writes it to state.json at once.
    void storeChanged();
    /// A `pick` has landed on the server (DECISIONS C36 M9: the notice waits for this, not for
    /// the request). `kind` as picked; the limits it put in force in bytes/s, 0 for none and
    /// -1 when the server's set was not read yet (off: 0 and 0); for a burst its minutes, 0
    /// until it is stopped. Not for a pick that failed or that the server switch left behind,
    /// nor for a burst ending on its own.
    void picked(const QString &kind, qint64 dl, qint64 up, int minutes);
    /// A `pick` the server didn't take (#395), `kind` as picked. Not for one that a switch or an
    /// edit of the server cut off.
    void pickFailed(const QString &kind, const omaseed::core::ApiError &error);

private:
    QDateTime now() const;
    /// The end of a burst of `minutes` from now as the store keeps it: in UTC, a moment and not
    /// a time of day (#395); "" for one until it is stopped.
    QString endIn(int minutes) const;
    /// pick("burst") for `minutes` (0 until it is stopped).
    bool startBurst(int minutes);
    /// The same on a burst already kept: a limit someone else chose since is the turtle's (C96
    /// BP1).
    void startBurstAgain(int minutes);
    /// The second half of both, once the turtle is known: kept, then burst written over the set.
    void beginBurst(int minutes, qint64 turtleDl, qint64 turtleUp);
    QJsonObject entry() const;
    void setEntry(const QJsonObject &entry);
    QJsonObject running() const;
    /// The server's alternative set as it reads now (pending changes included); -1 when not
    /// read.
    qint64 serverLimit(const char *key) const;
    /// Turns the alternative limits on or off; `done` with no error once they are.
    void setMode(bool on, std::function<void(const ApiError &)> done);
    /// Writes the set (an empty one: the mode alone) and the mode, then reads the preferences
    /// again; `done` after both, with the first error of the two.
    void write(const GlobalLimits &set, bool on, std::function<void(const ApiError &)> done);
    /// Whether each of these limits on the server is the doing of the burst `run`: burst's, the
    /// turtle's, or any it wrote on the way (C85 RC4), as an engine rounds them.
    std::pair<bool, bool> areOurs(const QJsonObject &run, qint64 dl, qint64 up) const;
    /// pickFailed(), unless the request was dropped with its server.
    void fail(const QString &kind, const ApiError &error);
    /// Reads the set, writes the turtle over burst's (C85 RC4) and the mode. `done` with the
    /// turtle the server is left with, or with why it isn't; not when another pick, a quit or a
    /// switch took over meanwhile.
    void finishBurst(bool mode, std::function<void(const ApiError &, qint64, qint64)> done = {});
    /// Whether the schedule has the alternative limits on now.
    bool scheduleOn() const;
    /// A burst left running on this server, once its preferences answered.
    void recover();
    /// Its time has come, or an end asked for has not landed yet.
    bool endDue() const;
    /// Ends the burst if it is due and the server is there to take it; else at the next tick.
    void endIfDue();
    void armTimer();

    QPointer<EngineClient> m_client;
    QPointer<ServerPreferences> m_preferences;
    QPointer<GlobalState> m_state;
    std::function<QDateTime()> m_clock;
    QTimer m_timer;
    QJsonObject m_store;
    QString m_server;
    bool m_recovered = false;
    bool m_stayed = false;  ///< left by an edit: the same server, as far as is known
    bool m_endSent = false; ///< an end of this burst went out, landed whole or not
    bool m_endOwed = false; ///< endBurst() was asked for this burst
    quint64 m_picks = 0;    ///< picks made: what a write that lands looks at for a newer one
    /// The sets this burst found, wrote or left as someone else's: what areOurs() knows.
    QList<std::pair<qint64, qint64>> m_ours;
    int m_writes = 0; ///< writes on their way, and the reads before an end or a burst again
    int m_tickMs = kTickMs;
};

} // namespace omaseed::core
