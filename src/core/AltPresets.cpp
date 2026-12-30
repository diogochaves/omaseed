#include "core/AltPresets.hpp"

#include "core/AltSchedule.hpp"
#include "core/GlobalState.hpp"
#include "core/engines/EngineClient.hpp"
#include "core/engines/qbt/ServerPreferences.hpp"

#include <QEventLoop>
#include <QJsonValue>

#include <algorithm>
#include <memory>
#include <utility>

namespace omaseed::core {

namespace {

const QString kTurtleDl = QStringLiteral("alt_dl_limit");
const QString kTurtleUp = QStringLiteral("alt_up_limit");
const QString kBurstDl = QStringLiteral("burst_dl_limit");
const QString kBurstUp = QStringLiteral("burst_up_limit");
const QString kBurstMinutes = QStringLiteral("burst_minutes");

const QString kRunning = QStringLiteral("running");

qint64 limitOf(const QVariant &value)
{
    // qBittorrent sends -1 or 0 for no limit; both read as 0 here.
    return qMax<qint64>(0, value.toLongLong());
}

/// A limit read back is the one written: exactly, or within one unit of an engine that keeps
/// its own (Transmission's kB of 1000 bytes rounds 2 MiB/s up to 2098 kB/s, C25 K20).
bool sameLimit(qint64 read, qint64 written)
{
    return read == written || (read > 0 && written > 0 && qAbs(read - written) < 1024);
}

int minutesStep(int minutes)
{
    return minutes == 30 || minutes == 0 ? minutes : AltPresets::kDefaultBurstMinutes;
}

} // namespace

AltPresets::AltPresets(QObject *parent)
    : QObject(parent)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this]() {
        if (endDue())
            endIfDue();
        else
            armTimer(); // the timer waits a tick at most
    });
}

void AltPresets::setClient(EngineClient *client)
{
    m_client = client;
}

void AltPresets::setPreferences(ServerPreferences *preferences)
{
    if (m_preferences == preferences)
        return;
    if (m_preferences)
        disconnect(m_preferences, nullptr, this, nullptr);
    m_preferences = preferences;
    if (m_preferences) {
        connect(m_preferences, &ServerPreferences::valuesChanged, this, [this]() {
            recover();
            Q_EMIT changed();
        });
        connect(m_preferences, &ServerPreferences::stateChanged, this, [this]() {
            recover();
            Q_EMIT changed();
        });
        connect(m_preferences, &ServerPreferences::pendingChanged, this, &AltPresets::changed);
    }
    Q_EMIT changed();
}

void AltPresets::setGlobalState(GlobalState *state)
{
    if (m_state == state)
        return;
    if (m_state)
        disconnect(m_state, nullptr, this, nullptr);
    m_state = state;
    if (m_state) {
        connect(m_state, &GlobalState::useAltSpeedLimitsChanged, this, &AltPresets::changed);
        connect(m_state, &GlobalState::connectedChanged, this, &AltPresets::endIfDue);
    }
    Q_EMIT changed();
}

void AltPresets::setClock(std::function<QDateTime()> clock)
{
    m_clock = std::move(clock);
}

void AltPresets::setServer(const QString &id)
{
    if (m_server == id)
        return;
    m_server = id;
    m_recovered = false;
    m_stayed = false;
    m_endOwed = false;
    m_endSent = false;
    m_ours.clear();
    ++m_picks;
    m_timer.stop();
    Q_EMIT changed();
    recover();
}

void AltPresets::leaveServer()
{
    m_timer.stop();
    m_recovered = false;
    m_stayed = true; // until setServer() has another
    ++m_picks;
}

void AltPresets::setStore(const QJsonObject &store)
{
    m_store = store;
    m_recovered = false;
    m_stayed = false;
    m_endOwed = false;
    m_endSent = false;
    m_ours.clear();
    Q_EMIT changed();
    recover();
}

void AltPresets::reloadStore(const QJsonObject &store)
{
    m_store = store;
    Q_EMIT changed();
}

QDateTime AltPresets::now() const
{
    return m_clock ? m_clock() : QDateTime::currentDateTime();
}

QJsonObject AltPresets::entry() const
{
    return m_server.isEmpty() ? QJsonObject() : m_store.value(m_server).toObject();
}

void AltPresets::setEntry(const QJsonObject &entry)
{
    if (m_server.isEmpty())
        return;
    m_store.insert(m_server, entry);
    Q_EMIT storeChanged();
    Q_EMIT changed();
}

QJsonObject AltPresets::running() const
{
    return entry().value(kRunning).toObject();
}

QString AltPresets::current() const
{
    if (!m_state || !m_state->useAltSpeedLimits())
        return QStringLiteral("off");
    return burstOn() ? QStringLiteral("burst") : QStringLiteral("turtle");
}

bool AltPresets::burstOn() const
{
    return !running().isEmpty();
}

QDateTime AltPresets::burstUntil() const
{
    const QString until = running().value(QStringLiteral("until")).toString();
    // Shown and compared with the schedule as local time. One an older omaseed wrote has no
    // offset and is local already.
    return until.isEmpty() ? QDateTime() : QDateTime::fromString(until, Qt::ISODate).toLocalTime();
}

QString AltPresets::endIn(int minutes) const
{
    return minutes > 0 ? now().toUTC().addSecs(qint64(minutes) * 60).toString(Qt::ISODate)
                       : QString();
}

QString AltPresets::lastPick() const
{
    return entry().value(QStringLiteral("lastPick")).toString() == QLatin1String("burst")
               ? QStringLiteral("burst")
               : QStringLiteral("turtle");
}

int AltPresets::burstMinutes() const
{
    return minutesStep(entry().value(QStringLiteral("burstMinutes")).toInt(kDefaultBurstMinutes));
}

void AltPresets::setBurstMinutes(int minutes)
{
    if (m_server.isEmpty() || burstMinutes() == minutesStep(minutes))
        return;
    QJsonObject e = entry();
    e.insert(QStringLiteral("burstMinutes"), minutesStep(minutes));
    setEntry(e);
}

qint64 AltPresets::serverLimit(const char *key) const
{
    if (!m_preferences || !m_preferences->isLoaded())
        return -1;
    const QVariant value = m_preferences->value(QString::fromLatin1(key));
    return value.isValid() ? limitOf(value) : -1;
}

qint64 AltPresets::turtleDl() const
{
    const QJsonObject run = running();
    return run.isEmpty() ? qMax<qint64>(0, serverLimit("alt_dl_limit"))
                         : run.value(QStringLiteral("turtleDl")).toInteger();
}

qint64 AltPresets::turtleUp() const
{
    const QJsonObject run = running();
    return run.isEmpty() ? qMax<qint64>(0, serverLimit("alt_up_limit"))
                         : run.value(QStringLiteral("turtleUp")).toInteger();
}

qint64 AltPresets::burstDl() const
{
    return qMax<qint64>(0, entry().value(QStringLiteral("burstDl")).toInteger(0));
}

qint64 AltPresets::burstUp() const
{
    return qMax<qint64>(0, entry().value(QStringLiteral("burstUp")).toInteger(kDefaultBurstUp));
}

qint64 AltPresets::offDl() const
{
    return qMax<qint64>(0, serverLimit("dl_limit"));
}

qint64 AltPresets::offUp() const
{
    return qMax<qint64>(0, serverLimit("up_limit"));
}

QString AltPresets::burstThen() const
{
    // As endBurst decides it: the schedule's mode at the moment the burst ends.
    QDateTime at;
    if (burstOn())
        at = burstUntil();
    else if (burstMinutes() > 0)
        at = now().addSecs(qint64(burstMinutes()) * 60);
    if (!at.isValid())
        at = now();
    if (!m_preferences || !m_preferences->isLoaded())
        return QStringLiteral("normal");
    const AltSchedule schedule = AltSchedule::fromPreferences(m_preferences->values());
    return schedule.known() && schedule.enabled() && schedule.onAt(at) ? QStringLiteral("turtle")
                                                                       : QStringLiteral("normal");
}

QVariantMap AltPresets::values() const
{
    if (!isLoaded())
        return {};
    return {{kTurtleDl, turtleDl()},
            {kTurtleUp, turtleUp()},
            {kBurstDl, burstDl()},
            {kBurstUp, burstUp()},
            {kBurstMinutes, burstMinutes()}};
}

bool AltPresets::isLoaded() const
{
    return !m_server.isEmpty() && m_preferences && m_preferences->isLoaded();
}

QStringList AltPresets::pendingKeys() const
{
    if (!m_preferences || burstOn())
        return {};
    QStringList keys;
    for (const QString &key : m_preferences->pendingKeys())
        if (key == kTurtleDl || key == kTurtleUp)
            keys << key;
    return keys;
}

bool AltPresets::has(const QString &key) const
{
    return isLoaded() && values().contains(key);
}

bool AltPresets::owns(const QVariantMap &changes) const
{
    for (auto it = changes.constBegin(); it != changes.constEnd(); ++it)
        if (it.key() == kTurtleDl || it.key() == kTurtleUp || it.key() == kBurstDl ||
            it.key() == kBurstUp || it.key() == kBurstMinutes)
            return true;
    return false;
}

void AltPresets::apply(const QVariantMap &changes)
{
    QVariantMap rest;
    QJsonObject e = entry();
    QJsonObject run = e.value(kRunning).toObject();
    bool burstMoved = false;
    bool touched = false;
    for (auto it = changes.constBegin(); it != changes.constEnd(); ++it) {
        const QString &key = it.key();
        if (key == kBurstDl || key == kBurstUp) {
            e.insert(key == kBurstDl ? QStringLiteral("burstDl") : QStringLiteral("burstUp"),
                     limitOf(it.value()));
            burstMoved = true;
            touched = true;
        } else if (key == kBurstMinutes) {
            e.insert(QStringLiteral("burstMinutes"), minutesStep(it.value().toInt()));
            touched = true;
        } else if ((key == kTurtleDl || key == kTurtleUp) && !run.isEmpty()) {
            // While a burst runs the set holds burst's limits: the turtle is the saved copy,
            // written back when the burst ends.
            run.insert(key == kTurtleDl ? QStringLiteral("turtleDl") : QStringLiteral("turtleUp"),
                       limitOf(it.value()));
            touched = true;
        } else {
            rest.insert(key, it.value());
        }
    }
    if (burstMoved && !run.isEmpty()) {
        // A running burst takes its new limits at once. The ones it had stay known as its own:
        // the server may not take these.
        m_ours.append({run.value(QStringLiteral("dl")).toInteger(),
                       run.value(QStringLiteral("up")).toInteger()});
        run.insert(QStringLiteral("dl"), e.value(QStringLiteral("burstDl")).toInteger(0));
        run.insert(QStringLiteral("up"),
                   e.value(QStringLiteral("burstUp")).toInteger(kDefaultBurstUp));
        write({std::nullopt,
               std::nullopt,
               run.value(QStringLiteral("dl")).toInteger(),
               run.value(QStringLiteral("up")).toInteger()},
              true,
              {});
    }
    if (touched) {
        if (!run.isEmpty())
            e.insert(kRunning, run);
        setEntry(e);
    }
    if (!rest.isEmpty() && m_preferences)
        m_preferences->apply(rest);
}

bool AltPresets::scheduleOn() const
{
    if (!m_preferences || !m_preferences->isLoaded())
        return false;
    const AltSchedule schedule = AltSchedule::fromPreferences(m_preferences->values());
    return schedule.known() && schedule.enabled() && schedule.onAt(now());
}

void AltPresets::setMode(bool on, std::function<void(const ApiError &)> done)
{
    m_client->setAltSpeed(on)->then(this, [this, on, done](const Result<Done> &result) {
        // A server without setSpeedLimitsMode (404) is flipped when it is not where it should be.
        // Never after another error: one that didn't answer in time, or whose answer an edit of
        // the server cut off, may have done it (#395).
        if (result.error().kind() != ApiError::Kind::NotFound || !m_client) {
            done(result.error());
            return;
        }
        if (!m_state || m_state->useAltSpeedLimits() == on) {
            done(ApiError());
            return;
        }
        m_client->toggleAltSpeed()->then(
            this, [done](const Result<Done> &flipped) { done(flipped.error()); });
    });
}

std::pair<bool, bool> AltPresets::areOurs(const QJsonObject &run, qint64 dl, qint64 up) const
{
    auto sets = m_ours;
    sets.append(
        {run.value(QStringLiteral("dl")).toInteger(), run.value(QStringLiteral("up")).toInteger()});
    sets.append({run.value(QStringLiteral("turtleDl")).toInteger(),
                 run.value(QStringLiteral("turtleUp")).toInteger()});
    std::pair<bool, bool> ours;
    for (const auto &[ourDl, ourUp] : std::as_const(sets)) {
        ours.first = ours.first || sameLimit(dl, ourDl);
        ours.second = ours.second || sameLimit(up, ourUp);
    }
    return ours;
}

void AltPresets::write(const GlobalLimits &set, bool on, std::function<void(const ApiError &)> done)
{
    if (!m_client) {
        if (done)
            done(ApiError(ApiError::Kind::Cancelled, QStringLiteral("no server")));
        return;
    }
    // Both go out at once: whichever lands first, the server ends on the same set and mode.
    struct Pair
    {
        int left = 2;
        ApiError error; ///< the first one's
    };
    auto pair = std::make_shared<Pair>();
    const bool modeAlone = set == GlobalLimits();
    if (modeAlone)
        pair->left = 1;
    m_writes += pair->left;
    const auto landed = [this, pair, done](const QString &what, const ApiError &error) {
        --m_writes;
        if (error.isError()) {
            qWarning().noquote() << QStringLiteral("alternative limits: %1 not written: %2")
                                        .arg(what, error.toString());
            if (!pair->error.isError())
                pair->error = error;
        }
        if (--pair->left > 0)
            return;
        if (m_preferences)
            m_preferences->reload();
        if (done)
            done(pair->error);
    };
    if (!modeAlone) {
        m_ours.append({set.altDownload.value_or(0), set.altUpload.value_or(0)});
        m_client->setGlobalLimits(set)->then(this, [landed](const Result<Done> &result) {
            landed(QStringLiteral("set"), result.error());
        });
    }
    setMode(on, [landed](const ApiError &error) { landed(QStringLiteral("mode"), error); });
}

void AltPresets::fail(const QString &kind, const ApiError &error)
{
    // Dropped here, as a switch or an edit of the server does: nobody is waiting for it there.
    if (error.kind() != ApiError::Kind::Cancelled)
        Q_EMIT pickFailed(kind, error);
}

bool AltPresets::pick(const QString &kind)
{
    if (m_server.isEmpty() || !m_client)
        return false;
    if (kind == QLatin1String("burst"))
        return startBurst(burstMinutes());
    const bool on = kind == QLatin1String("turtle");
    if (!on && kind != QLatin1String("off"))
        return false;
    ++m_picks;
    if (on) {
        QJsonObject e = entry();
        e.insert(QStringLiteral("lastPick"), QStringLiteral("turtle"));
        setEntry(e);
    }
    const QString picking = kind;
    const QString server = m_server;
    // `dl` and `up`: what turtle puts in force.
    const auto landed = [this, picking, server, on](const ApiError &error, qint64 dl, qint64 up) {
        if (server != m_server)
            return;
        if (error.isError())
            fail(picking, error);
        else
            Q_EMIT picked(picking, on ? dl : 0, on ? up : 0, 0);
    };
    if (burstOn()) {
        finishBurst(on, landed);
        return true;
    }
    // Read now, as they are as the pick is made.
    const qint64 dl = isLoaded() ? turtleDl() : -1;
    const qint64 up = isLoaded() ? turtleUp() : -1;
    setMode(on, [landed, dl, up](const ApiError &error) { landed(error, dl, up); });
    return true;
}

bool AltPresets::startBurst(int minutes)
{
    if (m_server.isEmpty() || !m_client || !isLoaded())
        return false;
    const quint64 picks = ++m_picks;
    if (burstOn()) {
        startBurstAgain(minutes);
        return true;
    }
    // The turtle is the server's set now, not as last read: another client may have changed it
    // since, or it still reads as the last burst's. A change of ours on its way counts.
    const QStringList pending = pendingKeys();
    const qint64 readDl = qMax<qint64>(0, serverLimit("alt_dl_limit"));
    const qint64 readUp = qMax<qint64>(0, serverLimit("alt_up_limit"));
    m_client->globalLimits()->then(
        this, [this, picks, minutes, pending, readDl, readUp](const Result<GlobalLimits> &result) {
            if (picks != m_picks)
                return; // another pick, or another server, meanwhile
            if (result.isError()) {
                fail(QStringLiteral("burst"), result.error());
                return;
            }
            const GlobalLimits &set = result.value();
            beginBurst(minutes,
                       pending.contains(kTurtleDl) ? readDl : limitOf(set.altDownload.value_or(0)),
                       pending.contains(kTurtleUp) ? readUp : limitOf(set.altUpload.value_or(0)));
        });
    return true;
}

void AltPresets::startBurstAgain(int minutes)
{
    const QJsonObject before = running();
    const quint64 picks = m_picks;
    ++m_writes; // no tick starts an end meanwhile
    m_client->globalLimits()->then(
        this, [this, picks, minutes, before](const Result<GlobalLimits> &result) {
            --m_writes;
            if (picks != m_picks)
                return; // another pick, a quit or a switch meanwhile
            if (result.isError()) {
                armTimer(); // the burst is as it was, its end too
                fail(QStringLiteral("burst"), result.error());
                return;
            }
            // Its end may have landed since: the turtle it kept is the server's again.
            const QJsonObject run = burstOn() ? running() : before;
            const qint64 dl = limitOf(result.value().altDownload.value_or(0));
            const qint64 up = limitOf(result.value().altUpload.value_or(0));
            const auto [oursDl, oursUp] = areOurs(before, dl, up);
            // Someone's choice is the turtle from here on, but not over one typed here since.
            const auto turtle = [&](const QString &key, bool ours, qint64 read) {
                return ours || run.value(key) != before.value(key) ? run.value(key).toInteger()
                                                                   : read;
            };
            const qint64 turtleDl = turtle(QStringLiteral("turtleDl"), oursDl, dl);
            const qint64 turtleUp = turtle(QStringLiteral("turtleUp"), oursUp, up);
            ++m_picks; // an end still reading the set was the old burst's
            beginBurst(minutes, turtleDl, turtleUp);
        });
}

void AltPresets::beginBurst(int minutes, qint64 turtleDl, qint64 turtleUp)
{
    QJsonObject e = entry();
    if (!burstOn())
        m_ours = {{turtleDl, turtleUp}};
    // The turtle is saved before anything is written: a crash from here on still finds it.
    QJsonObject run{{QStringLiteral("turtleDl"), turtleDl}, {QStringLiteral("turtleUp"), turtleUp}};
    run.insert(QStringLiteral("dl"), burstDl());
    run.insert(QStringLiteral("up"), burstUp());
    run.insert(QStringLiteral("until"), endIn(minutes));
    e.insert(kRunning, run);
    e.insert(QStringLiteral("lastPick"), QStringLiteral("burst"));
    m_recovered = true; // what runs is this run's own
    m_endOwed = false;
    m_endSent = false;
    setEntry(e);
    armTimer();
    const qint64 dl = burstDl();
    const qint64 up = burstUp();
    const QString server = m_server;
    write({std::nullopt, std::nullopt, dl, up},
          true,
          [this, server, dl, up, minutes](const ApiError &error) {
              if (server != m_server)
                  return;
              if (error.isError())
                  fail(QStringLiteral("burst"), error);
              else
                  Q_EMIT picked(QStringLiteral("burst"), dl, up, minutes);
          });
}

bool AltPresets::pickFor(const QString &kind, int minutes)
{
    if (kind != QLatin1String("burst"))
        return pick(kind);
    if (minutes < 0 || m_server.isEmpty() || !m_client)
        return false;
    // A burst whose limits are off on the server (turned off elsewhere) is started again. So is
    // one whose end was sent: the set may be the turtle's by now, though the end failed.
    if (current() != QLatin1String("burst") || m_endSent)
        return startBurst(minutes);
    // C67 WT2 a: a running burst keeps its limits; only its end moves, counted from now.
    QJsonObject e = entry();
    QJsonObject run = e.value(kRunning).toObject();
    run.insert(QStringLiteral("until"), endIn(minutes));
    e.insert(kRunning, run);
    e.insert(QStringLiteral("lastPick"), QStringLiteral("burst"));
    ++m_picks;
    m_endOwed = false; // an end still reading the set, or whose read failed, is this one now
    setEntry(e);
    armTimer();
    // Nothing to send: the set already holds burst's limits, so it has landed.
    Q_EMIT picked(QStringLiteral("burst"),
                  run.value(QStringLiteral("dl")).toInteger(),
                  run.value(QStringLiteral("up")).toInteger(),
                  minutes);
    return true;
}

bool AltPresets::toggle()
{
    const bool on = m_state && m_state->useAltSpeedLimits();
    return pick(on ? QStringLiteral("off") : lastPick());
}

void AltPresets::endBurst()
{
    if (!burstOn())
        return;
    m_endOwed = true;
    finishBurst(scheduleOn());
}

bool AltPresets::endDue() const
{
    if (!burstOn())
        return false;
    const QDateTime until = burstUntil();
    return m_endOwed || (until.isValid() && until <= now());
}

void AltPresets::endIfDue()
{
    if (!m_recovered || !endDue())
        return;
    // A write still on its way may be the end itself; a server that is away takes none.
    if (m_writes > 0 || (m_state && !m_state->connected()))
        m_timer.start(m_tickMs);
    else
        endBurst();
}

void AltPresets::finishBurst(bool mode, std::function<void(const ApiError &, qint64, qint64)> done)
{
    const QJsonObject before = running();
    if (before.isEmpty())
        return;
    m_timer.stop();
    const QString server = m_server;
    const quint64 picks = m_picks;
    // Kept on a failure: sent again while it is due, and by the next start or visit.
    const auto failed = [this, server, done](const ApiError &error) {
        if (server == m_server)
            armTimer();
        if (done)
            done(error, 0, 0);
    };
    if (!m_client) {
        failed(ApiError(ApiError::Kind::Cancelled, QStringLiteral("no server")));
        return;
    }
    ++m_writes; // the read too: a quit waits for it, and no tick starts a second end
    m_client->globalLimits()->then(
        this,
        [this, before, server, mode, picks, failed, done](const Result<GlobalLimits> &result) {
            --m_writes;
            if (picks != m_picks || !burstOn())
                return; // another pick, a quit or a switch meanwhile: the end is theirs
            if (result.isError()) {
                qWarning().noquote() << QStringLiteral("alternative limits: not read: %1")
                                            .arg(result.error().toString());
                failed(result.error());
                return;
            }
            const qint64 dl = limitOf(result.value().altDownload.value_or(0));
            const qint64 up = limitOf(result.value().altUpload.value_or(0));
            GlobalLimits set;
            // C85 RC4: a limit this burst didn't write is someone's choice: it stays, the turtle's
            // from here on, and the other goes back. Not over one typed here since the end began
            // (C76 BU1).
            const auto [oursDl, oursUp] = areOurs(running(), dl, up);
            const bool chosen = !(oursDl && oursUp) && running() == before;
            if (chosen) {
                QJsonObject e = entry();
                QJsonObject run = before;
                if (!oursDl)
                    run.insert(QStringLiteral("turtleDl"), dl);
                if (!oursUp)
                    run.insert(QStringLiteral("turtleUp"), up);
                e.insert(kRunning, run);
                m_ours.append({dl, up});
                setEntry(e);
            }
            if (!chosen || oursDl || oursUp) {
                set.altDownload = turtleDl();
                set.altUpload = turtleUp();
            }
            m_endSent = true;
            const QJsonObject run = running();
            write(set, mode, [this, server, run, mode, picks, failed, done](const ApiError &error) {
                if (error.isError()) {
                    failed(error);
                    return;
                }
                QJsonObject e = m_store.value(server).toObject();
                const QJsonObject left = e.value(kRunning).toObject();
                if (left != run || (server == m_server && !m_endSent)) {
                    // A new burst meanwhile (its record may read the same), or the same one with
                    // another turtle typed: that is the one to write back.
                    if (picks == m_picks && server == m_server && !left.isEmpty())
                        finishBurst(mode, done);
                    return;
                }
                e.remove(kRunning);
                m_store.insert(server, e);
                Q_EMIT storeChanged();
                Q_EMIT changed();
                if (done)
                    done(ApiError(),
                         run.value(QStringLiteral("turtleDl")).toInteger(),
                         run.value(QStringLiteral("turtleUp")).toInteger());
            });
        });
}

void AltPresets::endBurstAndWait(int ms)
{
    ++m_picks; // a burst still reading the turtle doesn't start now
    if (!burstOn() || !m_client)
        return;
    endBurst();
    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    QTimer check;
    connect(&check, &QTimer::timeout, &loop, [this, &loop]() {
        if (m_writes == 0)
            loop.quit();
    });
    deadline.start(ms);
    check.start(20);
    loop.exec();
}

void AltPresets::recover()
{
    if (m_recovered || !isLoaded() || !m_state || !m_state->connected())
        return;
    m_recovered = true;
    const bool stayed = std::exchange(m_stayed, false);
    const QJsonObject run = running();
    if (run.isEmpty())
        return;
    // C85 RC4: a limit that isn't burst's is someone's choice since. It stays, the turtle's from
    // here on, and the burst is over the other alone. With none left (the turtle's own set is an
    // end that landed), there is nothing to put back.
    const auto is = [&run](qint64 limit, const char *key) {
        return sameLimit(limit, run.value(QLatin1String(key)).toInteger());
    };
    const qint64 dl = serverLimit("alt_dl_limit");
    const qint64 up = serverLimit("alt_up_limit");
    const bool burstsDl = is(dl, "dl");
    const bool burstsUp = is(up, "up");
    if (!burstsDl || !burstsUp) {
        QJsonObject e = entry();
        if ((!burstsDl && !burstsUp) || (is(dl, "turtleDl") && is(up, "turtleUp"))) {
            e.remove(kRunning);
            setEntry(e);
            return;
        }
        QJsonObject left = run;
        left.insert(burstsDl ? QStringLiteral("turtleUp") : QStringLiteral("turtleDl"),
                    qMax<qint64>(0, burstsDl ? up : dl));
        e.insert(kRunning, left);
        setEntry(e);
    }
    const QDateTime until = burstUntil();
    // One "until I stop it" goes on through an edit of the server; one from an earlier run or
    // visit is ended.
    if (until.isValid() ? until > now() : stayed && !m_endOwed)
        armTimer();
    else
        endBurst();
}

void AltPresets::armTimer()
{
    if (endDue()) {
        m_timer.start(m_tickMs);
        return;
    }
    const QDateTime until = burstUntil();
    if (!until.isValid()) {
        m_timer.stop();
        return;
    }
    // A tick at most: Qt's timers stand still in a suspend and don't follow a clock that is set,
    // and `until` is a time on the wall, as the chip shows it.
    const qint64 ms = qBound<qint64>(0, now().msecsTo(until), qint64(m_tickMs));
    m_timer.start(int(ms));
}

} // namespace omaseed::core
