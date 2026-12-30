#pragma once

// CheckedStart — the one place omaseed starts a torrent it stopped (DECISIONS C88 PE1, C50 GT2;
// #415, #418).
//
// It starts one only when it knows that the torrent was running, or in error with nobody having
// stopped it (SyncEngine::askRan); that a check read its files whole, or what they lack is to be
// filled in; that nobody stopped it here since; and that no Pause holds it. Any of these not known,
// it stays stopped, and ended() says so.
//
// So one pointed at files found elsewhere, and one in error or missing its files when it is
// rechecked, is stopped, checked while stopped, and started at 100 %, or whatever it reads when it
// is to fill what is missing (`fills`). qBittorrent needs the stop for the check to end at all, and
// loses a start sent during it (research/415-point-in-error), so the start waits. One whose stop or
// re-point the server refused, or that was never pointed, is where it was: it starts again there
// only if it was running, not if it was in error. A move's job stops and checks the copies it uses
// by itself (MoveJob) and hands their starts over here: startAgain(), or leave().
//
// add() is written into the store before the stop is sent, so a quit or a switch in between never
// loses that omaseed stopped it: back at its server, it is checked again from the start (what
// happened to the check meanwhile can't be told). go() follows the answers to the stop and the
// re-point; from there each poll moves it on. A person's stop is leave(); a person's start, which
// the engine may have lost, is fill(). A stop sent from another client isn't told apart: cut, a
// check reads short on qBittorrent and Deluge, and there it stays stopped; Transmission says
// nothing of it, and the check is asked again (DECISIONS C88 RU 3).
//
// "Free the space…" stops a running torrent for a few seconds and starts it itself: it borrows it
// (borrow(), giveBack()) in the same store, so a pause pressed meanwhile holds it, a person's stop
// stands, and one its server was left with starts when that server is back (DECISIONS C96 PT3,
// PT5).
//
// One that ends in error stays noted (Item::left): what stopped it was omaseed, so a later recheck
// of it, its drive back, may start it (stoppedRunning).
//
// Pause Torrents (PauseHold) counts what waits here in what it holds, sends it no stop, and leaves
// its start to this: once the hold is gone, and only once read. What isn't to start leaves the
// hold too, so that the resume doesn't start it.
//
// It holds no client: it asks by signals (recheckRequested, startRequested, stopRequested,
// startThenStopRequested) and is told by onSynced(), onRecheckResult(), onStartResult() and
// onStartThenStopResult(), as MoveJob is.

#include "core/ApiError.hpp"
#include "core/CheckReading.hpp"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <array>
#include <functional>
#include <optional>
#include <utility>

namespace omaseed::core {

class PauseHold;
class TorrentModel;

class CheckedStart : public QObject
{
    Q_OBJECT

public:
    /// Why one wasn't started: the check read less than 100 %; the torrent went into error; it
    /// never ended, or never could be told to have.
    enum class Why { Short, Errored, NotEnded };
    Q_ENUM(Why)
    /// What giveBack() says of its start: it isn't to run; it is started here, once it may; or
    /// it is to be started now, by who asks, with the answer in onStartResult().
    enum class Start { Never, Later, Now };

    explicit CheckedStart(QObject *parent = nullptr);

    /// It was downloading, so what its files lack is its to fill. An error may read 0 % on
    /// qBittorrent, whatever it had, so one that was whole once is taken as whole.
    static bool wasDownloading(const Torrent &torrent);

    void setTorrents(TorrentModel *torrents) { m_torrents = torrents; }
    /// The server omaseed is on ("" for none, or one with no id: kept in memory only).
    void setServer(const QString &id);
    /// The server is being left: what waited there is taken up when it is back.
    void leaveServer();
    /// `{ "<server id>": { "<hash>": { "to", and what is true of Item } } }`, as state.json keeps
    /// it.
    QJsonObject store() const { return m_store; }
    void setStore(const QJsonObject &store) { m_store = store; }
    /// While it holds, nothing is started: it waits.
    void setPauseHold(PauseHold *hold);
    void setClock(std::function<QDateTime()> clock) { m_clock = std::move(clock); }

    /// `hashes` are about to be stopped, pointed at `to` ("" where they are) and checked.
    /// `ran`: it starts once whole; else, or not known, it stays stopped, which is said when it
    /// isn't known. `fills`: it starts whatever the check reads.
    void add(const QStringList &hashes, const QString &to, std::optional<bool> ran, bool fills);
    /// Their stop and re-point went out: checked from the next polls on. `stopped` false when the
    /// stop wasn't sent, or not answered: it is sent (again) first.
    void go(const QStringList &hashes, bool stopped = true);
    /// The server refused their stop, or, `stopped`, their re-point: they are as they were.
    void undo(const QStringList &hashes, bool stopped);
    /// `hash` is about to be stopped for a moment. `ran`: it isn't stopped under what it reads.
    void borrow(const QString &hash, bool ran);
    /// Files with downloaded pieces are about to go from it: cut off now, it is checked, then
    /// started whatever that reads (what it lacks is its to fill, as it ran). `loses` false: they
    /// stayed after all.
    void borrowedLosesPieces(const QString &hash, bool loses = true);
    /// Started again by who borrowed it, its check was asked, or refused (`error`). Until then it
    /// is kept: with no answer, or its server left, it is stopped, checked and started from here.
    void borrowedIsChecked(const QString &hash, const ApiError &error = {});
    /// The server refused that stop: it runs on.
    void borrowRefused(const QString &hash);
    /// It may run again.
    Start giveBack(const QString &hash);
    /// `hash` is kept to be started on `server`, on show or not.
    bool startsBackOn(const QString &server, const QString &hash) const;
    /// A move's job stopped them and they may run again: they start now, or once the hold is gone.
    void startAgain(const QStringList &hashes);
    /// "Add it again" takes them off the server: what waited here was the torrent there. A Pause
    /// that holds them still does.
    void forget(const QStringList &hashes) { remove(hashes); }
    /// They aren't to be started, waiting here or not (a person stopped them): a resume doesn't
    /// start them either.
    void leave(const QStringList &hashes);
    /// A move's job stopped `hash`, which stays so: ended() says it, its check having read
    /// `percent` (-1: it couldn't be checked), and it is left as leave() does.
    void staysStopped(const QString &hash, int percent);
    /// They were asked to start: they do, whatever the check reads.
    void fill(const QStringList &hashes);
    bool waits(const QString &hash) const;
    /// It waits, and not only for a pause to end: its check is to come, or under way.
    bool reads(const QString &hash) const;
    /// Those that wait here for their start, not sent yet.
    QStringList starting() const;
    /// It ran, and it was omaseed that stopped it: for a check, its last one ended in error too, or
    /// by Pause Torrents. That it is stopped says nothing of a person's stop.
    bool stoppedRunning(const QString &hash) const;
    /// It waits, and is started once its files are read whole.
    bool starts(const QString &hash) const { return waits(hash) && m_items.value(hash).starts; }
    /// The server is gone for good: how many waited there to be started.
    int forgetServer(const QString &id);
    /// The server omaseed is on.
    QString server() const { return m_server; }
    /// Pause Torrents holds there, or is on its way: nothing is started, but for one borrowed that
    /// isn't in the hold.
    bool held() const;

    void onSynced(bool fullUpdate);
    void onRecheckResult(const QStringList &hashes, const ApiError &error);
    /// One is let go once its start was taken. Refused, it is sent again, a few times; with no
    /// answer, at each poll until there is one.
    void onStartResult(const QStringList &hashes, const ApiError &error);
    void onStartThenStopResult(const QStringList &hashes, const ApiError &error);

Q_SIGNALS:
    void storeChanged();
    void stopRequested(const QStringList &hashes);
    void recheckRequested(const QStringList &hashes);
    void startRequested(const QStringList &hashes);
    /// Transmission would start them by itself once checked (CheckReading::startsByItself): they
    /// are to be started, and stopped once that was answered.
    void startThenStopRequested(const QStringList &hashes);
    /// The check is over and it stays stopped; `percent` is what it read (Why::Short), else -1.
    void ended(const QString &hash, omaseed::core::CheckedStart::Why why, int percent);

private:
    enum class Stage { Held, Sent, Cycling, Checking, Whole, Starting };
    struct Item : CheckReading
    {
        QString to;
        // Saved.
        bool starts = false;
        bool fills = false;
        bool running = false;      ///< it ran, not in error: it may go on where it was
        bool whole = false;        ///< it may start: nothing is left to check
        bool unknown = false;      ///< whether it ran isn't known, which is said
        bool startsItself = false; ///< startThenStopRequested() is due
        /// Over, in error: it doesn't wait, and only stoppedRunning() goes by it, for as long as
        /// the error is there and no person stops it.
        bool left = false;
        bool lent = false; ///< borrow() began it: it ran, whatever pause was held by then

        Stage stage = Stage::Held;
        bool borrowed = false;    ///< borrow(), not given back yet
        bool cut = false;         ///< borrowed from its own check, which is to be asked again
        bool restored = false;    ///< from the store: nothing is known of it since
        bool stopFirst = false;   ///< whether it was stopped isn't known
        QDateTime since;          ///< go(), or the last stop
        int polls = 0;            ///< since then
        int stops = 0;            ///< stops sent again, one still running
        int cycles = 0;           ///< times it was started and stopped
        int refusals = 0;         ///< of its start
        bool readNothing = false; ///< a check that read 0 % was asked again
    };
    /// What the store keeps of an Item beside `to`.
    static const std::array<std::pair<const char *, bool Item::*>, 8> kSaved;
    enum class Next { Wait, Check, Cycle, Start, Stop, Drop };

    QDateTime now() const;
    /// Its start waits for a pause to end.
    bool waitsForPause(const QString &hash) const;
    void load();
    void save();
    void remove(const QStringList &hashes);
    void start(const QStringList &hashes);
    /// They are over and stay stopped: leave(), with those in error that ran noted (Item::left).
    void end(const QStringList &hashes);
    Next begin(const QString &hash, Item &item, const Torrent &torrent);
    Next follow(const QString &hash, Item &item, bool fullUpdate, double reading);

    QPointer<TorrentModel> m_torrents;
    QJsonObject m_store;
    QString m_server;
    QHash<QString, Item> m_items;
    QPointer<PauseHold> m_hold;
    std::function<QDateTime()> m_clock;
};

} // namespace omaseed::core
