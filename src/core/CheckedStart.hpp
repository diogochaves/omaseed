#pragma once

// CheckedStart — torrents that are started only once a check has read their files whole
// (DECISIONS C88 PE1, C50 GT2; #415, #418).
//
// A torrent that runs while its files are unread downloads over whatever isn't as it should be.
// So one pointed at files found elsewhere, and one in error or missing its files when it is
// rechecked, is stopped first (App), checked while stopped, and started here: at 100 %, or
// whatever it reads when it is to fill what is missing (`fills`). Anything else leaves it
// stopped, and ended() says what the check read. qBittorrent needs the stop for the check to end
// at all, and loses a start sent during it (research/415-point-in-error), so the start waits.
//
// add() is written into the store before the stop is sent, so a quit or a switch in between never
// loses that omaseed stopped it: back at its server, it is checked again from the start (what
// happened to the check meanwhile can't be told), and one never pointed is started again where it
// was. go() follows the answers to the stop and the re-point; from there each poll moves it on.
// A person's stop is drop(); a person's start, which the engine may have lost, is fill().
//
// It holds no client: it asks by signals (recheckRequested, startRequested, stopRequested) and is
// told by onSynced(), onRecheckResult() and onStartResult(), as MoveJob is.

#include "core/ApiError.hpp"
#include "core/CheckReading.hpp"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

namespace omaseed::core {

class TorrentModel;

class CheckedStart : public QObject
{
    Q_OBJECT

public:
    /// Why one wasn't started: the check read less than 100 %; the torrent went into error; it
    /// never ended, or never could be told to have.
    enum class Why { Short, Errored, NotEnded };
    Q_ENUM(Why)

    explicit CheckedStart(QObject *parent = nullptr);

    void setTorrents(TorrentModel *torrents) { m_torrents = torrents; }
    /// The server omaseed is on ("" for none, or one with no id: kept in memory only).
    void setServer(const QString &id);
    /// The server is being left: what waited there is taken up when it is back.
    void leaveServer();
    /// `{ "<server id>": { "<hash>": { "to", "starts", "fills" } } }`, as state.json keeps it.
    QJsonObject store() const { return m_store; }
    void setStore(const QJsonObject &store) { m_store = store; }
    /// While it is true (Pause Torrents) nothing is started: it waits.
    void setHold(std::function<bool()> held) { m_held = std::move(held); }
    void setClock(std::function<QDateTime()> clock) { m_clock = std::move(clock); }

    /// `hashes` are about to be stopped, pointed at `to` ("" where they are) and checked.
    /// `starts`: it ran, so it starts once whole; else only what the check read is said.
    /// `fills`: it starts whatever the check reads.
    void add(const QStringList &hashes, const QString &to, bool starts, bool fills);
    /// Their stop and re-point went out: checked from the next polls on.
    void go(const QStringList &hashes);
    void drop(const QStringList &hashes);
    /// They were asked to start: they do, whatever the check reads.
    void fill(const QStringList &hashes);
    bool waits(const QString &hash) const { return m_items.contains(hash); }
    /// It waits, and is started once its files are read whole.
    bool starts(const QString &hash) const { return m_items.value(hash).starts; }

    void onSynced(bool fullUpdate);
    void onRecheckResult(const QStringList &hashes, const ApiError &error);
    /// One is let go once its start was taken; refused or unanswered, it is sent again.
    void onStartResult(const QStringList &hashes, const ApiError &error);

Q_SIGNALS:
    void storeChanged();
    void stopRequested(const QStringList &hashes);
    void recheckRequested(const QStringList &hashes);
    void startRequested(const QStringList &hashes);
    /// The check is over and it stays stopped; `percent` is what it read (Why::Short), else -1.
    void ended(const QString &hash, omaseed::core::CheckedStart::Why why, int percent);

private:
    enum class Stage { Held, Sent, Checking, Whole, Starting };
    struct Item : CheckReading
    {
        QString to;
        bool starts = false;
        bool fills = false;
        Stage stage = Stage::Held;
        bool restored = false; ///< from the store: nothing is known of it since
        QDateTime since;       ///< go()
        int polls = 0;         ///< since go()
        int stops = 0;         ///< stops sent again, one still running
        int startsSent = 0;
        bool readNothing = false; ///< a check that read 0 % was asked again
    };
    enum class Next { Wait, Check, Start, Stop, Drop };

    QDateTime now() const;
    void load();
    void save();
    Next follow(const QString &hash, Item &item, bool fullUpdate, double reading);

    QPointer<TorrentModel> m_torrents;
    QJsonObject m_store;
    QString m_server;
    QHash<QString, Item> m_items;
    std::function<bool()> m_held;
    std::function<QDateTime()> m_clock;
};

} // namespace omaseed::core
