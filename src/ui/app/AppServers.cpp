// App's #69/#72 block (docs/33, DECISIONS C12): servers in any state. What omaseed saw last
// on each server (D5), the one switch the rail, the server palette, `:`, the add sheet and
// Settings call (D2–D4, D14), a refused sign-in as a state of its own (D9), and ErrorWords'
// words for the window, the footer and the desktop notice (D23). Kept out of App.cpp so it
// reads as one piece; the declarations sit at the end of App.hpp.
#include "ui/app/App.hpp"

#include "core/ErrorWords.hpp"
#include "core/Format.hpp"
#include "integration/Notifier.hpp"

#include <QDebug>
#include <QJsonArray>
#include <QJsonObject>
#include <QTimer>

namespace omaseed::app {

using namespace omaseed::core;

namespace {

/// The last-seen figures are written at most this often while the count does not move.
constexpr int kSeenEverySeconds = 60;

/// The words of an add its server's switch ended, before it was sent or after.
ErrorWords::Text addLeftWords(const QString &torrent, bool sent)
{
    ErrorWords::Text words;
    words.kind = QStringLiteral("left"); // the sheet keeps it through the switch
    // An answer that never came says nothing of what the server did (DECISIONS C70 SS5).
    words.headline =
        (sent ? App::tr("%1 may not have been added") : App::tr("%1 wasn't added")).arg(torrent);
    words.line = sent ? App::tr("the server was switched before it answered")
                      : App::tr("the server was switched");
    return words;
}

} // namespace

void App::setUpServers()
{
    m_seenSave = new QTimer(this);
    m_seenSave->setSingleShot(true);
    m_seenSave->setInterval(1000);
    connect(m_seenSave, &QTimer::timeout, this, [this]() {
        writeStateSection(QStringLiteral("servers"), m_serverList->lastSeenJson());
    });
    connect(
        m_serverList, &ServerListModel::lastSeenChanged, m_seenSave, qOverload<>(&QTimer::start));
    loadLastSeen();

    // The palette's rows follow the list, the live figures and the switch.
    connect(m_serverList, &QAbstractItemModel::dataChanged, this, &App::serverRowsChanged);
    connect(m_serverList, &QAbstractItemModel::modelReset, this, &App::serverRowsChanged);
    connect(this, &App::serverChanged, this, &App::serverRowsChanged);
    connect(
        m_engine->globalState(), &GlobalState::serverVersionChanged, this, &App::serverRowsChanged);

    connect(this, &App::serverChanged, this, &App::updateServerState);
    // `serverLost` follows m_serverLost, which App.cpp's own handlers set first.
    const auto noteLost = [this]() {
        if (m_lostShown == m_serverLost)
            return;
        m_lostShown = m_serverLost;
        Q_EMIT serverStateChanged();
    };
    connect(this, &App::serverChanged, this, noteLost);
    connect(m_engine, &SyncEngine::serverLost, this, noteLost);
    connect(m_engine, &SyncEngine::authRequired, this, noteLost);
    connect(m_engine, &SyncEngine::serverBack, this, noteLost);
    connect(m_engine, &SyncEngine::synced, this, noteLost);
    // docs/44 D11: whether the latest failure is a timeout, kept through the loss so the
    // notice after it says "answered again".
    connect(m_engine->globalState(), &GlobalState::lastErrorChanged, this, [this]() {
        const QString text = m_engine->globalState()->lastError();
        if (text.isEmpty())
            return;
        const bool waiting = ApiError::fromString(text).kind() == ApiError::Kind::Timeout;
        if (waiting == m_lostWaiting)
            return;
        m_lostWaiting = waiting;
        Q_EMIT serverStateChanged();
        updateServerState();
    });
    connect(m_engine->globalState(), &GlobalState::connectedChanged, this, &App::updateServerState);
    connect(m_engine->globalState(), &GlobalState::syncingChanged, this, &App::updateServerState);
    connect(m_engine, &SyncEngine::synced, this, [this]() {
        if (m_serverRefused) {
            m_serverRefused = false;
            Q_EMIT serverStateChanged();
        }
        rememberSeen();
        updateServerState();
    });
    connect(m_engine, &SyncEngine::serverLost, this, [this](const ApiError &error) {
        rememberFailure(error);
        updateServerState();
    });
    connect(m_engine, &SyncEngine::authRequired, this, [this](const ApiError &error) {
        // D9: polling has stopped (SyncEngine), and the window says why in its own words.
        m_serverRefused = true;
        rememberFailure(error);
        Q_EMIT serverStateChanged();
        updateServerState();
    });
    connect(m_engine, &SyncEngine::versionRefused, this, [this](const ApiError &error) {
        // C25 K8: a Transmission older than 4.1 (the probe's refusal). Polling has stopped;
        // the window says why in K8's words, red, with nothing retried.
        qWarning().noquote() << QStringLiteral("server refused: %1").arg(error.toString());
        m_serverError = error;
        m_serverLost = true;
        m_serverVersionRefused = true;
        setServerConnecting(false);
        if (!m_demoMode && m_hasServer && !m_server.id.isEmpty())
            m_serverList->setLastFailure(m_server.id,
                                         ErrorWords::versionReason(),
                                         ErrorWords::forVersion(m_server, error).headline,
                                         QDateTime::currentDateTime());
        Q_EMIT serverStateChanged();
        updateServerState();
        updateTray();
    });
    // A new start (a switch, "retry now", an edited login) is a new attempt.
    connect(m_engine, &SyncEngine::runningChanged, this, [this]() {
        if (m_engine->isRunning() && (m_serverRefused || m_serverVersionRefused)) {
            m_serverRefused = false;
            m_serverVersionRefused = false;
            Q_EMIT serverStateChanged();
            updateServerState();
        }
    });
    connect(m_engine->counts(), &FilterCounts::changed, this, &App::updateServerState);
}

void App::loadLastSeen()
{
    m_serverList->loadLastSeen(stateSection(QStringLiteral("servers")));
}

void App::rememberSeen()
{
    if (m_demoMode || !m_hasServer || m_server.id.isEmpty())
        return;
    const int count = m_engine->torrents()->count();
    const QDateTime now = QDateTime::currentDateTime();
    // Each poll would rewrite state.json every 1.5 s: once a minute is "last seen" enough,
    // and a count that moves is written straight away.
    if (count == m_seenCount && m_seenAt.isValid() && m_seenAt.secsTo(now) < kSeenEverySeconds)
        return;
    m_seenCount = count;
    m_seenAt = now;
    m_serverList->setLastSeen(m_server.id, count, now);
}

void App::rememberFailure(const ApiError &error)
{
    m_serverError = error;
    if (m_demoMode || !m_hasServer || m_server.id.isEmpty())
        return;
    const bool refused = ErrorWords::isRefusedSignIn(error, m_server.authMode);
    QString reason = ErrorWords::shortReason(error);
    if (!refused && error.kind() == ApiError::Kind::Forbidden)
        reason = tr("refused omaseed");
    QString detail = credentialRefusedText(error, m_server.authMode);
    if (error.kind() == ApiError::Kind::Certificate)
        detail = certificateRefusedText(m_server.certificateSha256);
    if (detail.isEmpty())
        detail = serverLostReasonText(error);
    m_serverList->setLastFailure(m_server.id, reason, detail, QDateTime::currentDateTime());
    // The next answer is written again, whatever its count.
    m_seenAt = QDateTime();
}

void App::updateServerState()
{
    if (!m_hasServer) {
        m_serverList->setCurrent(QString(), QString(), -1);
        return;
    }
    const GlobalState *state = m_engine->globalState();
    const int count = m_engine->torrents()->count();
    QString word = QStringLiteral("live");
    if (!m_demoMode) {
        if (serverRefused()) // a refused sign-in, or a server of another engine (C28)
            word = QStringLiteral("refused");
        else if (m_serverLost && m_serverError.kind() == ApiError::Kind::Certificate)
            word = QStringLiteral("certificate");
        else if (serverWaiting())
            word = QStringLiteral("waiting"); // docs/44 D11: a timeout
        else if (m_serverConnecting && !m_serverLost)
            word = QStringLiteral("connecting"); // #201 F4: a switch under way, not a loss
        else if (m_serverLost || (!state->connected() && !state->syncing()))
            word = QStringLiteral("down");
        else if (!state->connected())
            word = QStringLiteral("syncing");
    }
    const bool counted = m_demoMode || state->connected();
    m_serverList->setCurrent(m_server.id, word, counted ? count : -1);
}

bool App::switchServer(const QString &id)
{
    if (id.isEmpty())
        return false;
    if (m_hasServer && m_server.id == id)
        return true;
    // Leaving a server: what it showed last is written now, not a minute later.
    if (m_hasServer && !m_demoMode && !m_server.id.isEmpty() &&
        m_engine->globalState()->connected()) {
        m_seenAt = QDateTime();
        rememberSeen();
    }
    m_seenCount = -1;
    m_seenAt = QDateTime();
    m_serverError = ApiError();
    m_lostWaiting = false;
    if (m_serverRefused || m_serverVersionRefused) {
        m_serverRefused = false;
        m_serverVersionRefused = false;
        Q_EMIT serverStateChanged();
    }
    return setDefaultServer(id);
}

ErrorWords::Subject App::errorSubject() const
{
    ErrorWords::Subject subject;
    subject.server = m_server.name;
    subject.address = serverHostPortText();
    subject.authMode = m_server.authMode;
    subject.pinnedCertificate = m_server.certificateSha256;
    // C25 K24: the lines name who runs there; "" keeps qBittorrent's own words.
    subject.engine = m_server.engineName();
    return subject;
}

void App::setServerConnecting(bool connecting)
{
    if (m_serverConnecting == connecting)
        return;
    m_serverConnecting = connecting;
    Q_EMIT serverStateChanged();
    updateServerState();
}

bool App::serverWaiting() const
{
    return m_serverLost && !serverRefused() && m_lostWaiting;
}

QVariantMap
App::serverProblem(const QString &lastError, int retryInSeconds, int silentSeconds) const
{
    if (serverOtherEngine() && !m_demoMode) {
        // C28: never asked, so no retry and nothing technical but the engine on record.
        QVariantMap words = ErrorWords::forEngine(m_server).toMap();
        words.insert(QStringLiteral("lineBase"), words.value(QStringLiteral("line")));
        words.insert(QStringLiteral("retry"), QString());
        words.insert(QStringLiteral("retryChars"), 0);
        words.insert(QStringLiteral("reason"), ErrorWords::engineReason(m_server));
        return words;
    }
    if (m_serverVersionRefused && !m_demoMode) {
        // C25 K8: refused for its version; nothing retries until someone asks.
        QVariantMap words = ErrorWords::forVersion(m_server, m_serverError).toMap();
        words.insert(QStringLiteral("lineBase"), words.value(QStringLiteral("line")));
        words.insert(QStringLiteral("retry"), QString());
        words.insert(QStringLiteral("retryChars"), 0);
        words.insert(QStringLiteral("reason"), ErrorWords::versionReason());
        return words;
    }
    if (lastError.isEmpty() && !m_serverRefused)
        return {};
    ApiError error = m_serverError;
    if (error.toString() != lastError && !lastError.isEmpty())
        error = ApiError::fromString(lastError);
    if (!error.isError())
        return {};
    ErrorWords::Subject subject = errorSubject();
    // Q16: the engine's retry, counted down; none after a refused sign-in (D9).
    const bool refused = m_serverRefused || ErrorWords::isRefusedSignIn(error, m_server.authMode);
    subject.retrySeconds = refused ? -1 : retryInSeconds;
    subject.silentSeconds =
        silentSeconds >= 0 ? silentSeconds : m_engine->globalState()->silentSeconds();
    addBusyDrive(subject); // C60 BZ7: read only by a timeout's words
    QVariantMap words = ErrorWords::forServer(error, subject).toMap();
    // C25 K10: deluge-web there, its daemon not; the status line says "no daemon", as the
    // band and the server's row do.
    words.insert(QStringLiteral("noDaemon"), ErrorWords::isNoDaemon(error));
    // docs/35 N5: the window draws the retry in a slot of its own, so the line without it,
    // the retry alone, and the slot's width (its longest form).
    ErrorWords::Subject base = subject;
    base.retrySeconds = -1;
    words.insert(QStringLiteral("lineBase"), ErrorWords::forServer(error, base).line);
    // C60 BZ7 b.: the same line read without the headline (status's problem for agents), where
    // a saturated drive is named in the line itself.
    base.lineAlone = true;
    words.insert(QStringLiteral("lineAlone"), ErrorWords::forServer(error, base).line);
    // docs/44 W1: a timeout shows how long it has waited where the countdown would be.
    const QString kind = words.value(QStringLiteral("kind")).toString();
    const bool waiting = kind == QLatin1String("waiting");
    const bool retried = waiting || kind == QLatin1String("unreachable");
    // C60 BZ7: the dim line keeps D11's seconds and adds the saturated drive.
    const QString busyFolder = waiting ? subject.busyFolder : QString();
    words.insert(QStringLiteral("busyFolder"), busyFolder);
    words.insert(QStringLiteral("busyPercent"), busyFolder.isEmpty() ? 0 : subject.busyPercent);
    words.insert(
        QStringLiteral("retry"),
        waiting   ? ErrorWords::waitingLine(subject.silentSeconds, busyFolder, subject.busyPercent)
        : retried ? ErrorWords::retryLine(subject.retrySeconds)
                  : QString());
    words.insert(QStringLiteral("retryChars"),
                 waiting   ? int(ErrorWords::waitingLine(888, busyFolder, 100).size())
                 : retried ? int(ErrorWords::retryLine(88).size())
                           : 0);
    return words;
}

QVariantMap App::serverTestProblem(const QVariantMap &fields,
                                   const QString &error,
                                   const QString &errorDetail,
                                   const QVariantMap &info) const
{
    if (error.isEmpty() && errorDetail.isEmpty())
        return {};
    // C25 K10: the daemon step is the sheet's own question, not a failure.
    if (info.value(QStringLiteral("daemonStep")).toBool())
        return {};
    if (info.value(QStringLiteral("noDaemon")).toBool())
        return {{QStringLiteral("headline"), error},
                {QStringLiteral("line"), errorDetail},
                {QStringLiteral("details"), QString()},
                {QStringLiteral("kind"), QStringLiteral("request")}};
    // C25 K8, K9: refused for its version or its engine, in the test's words and what to do;
    // no "save anyway" (the sheet reads `refused`). An answer from no engine says so (K8).
    if (info.value(QStringLiteral("refused")).toBool()) {
        // K6: where it answered, when that isn't the address typed (Transmission's RPC).
        QString line = errorDetail;
        const QUrl endpoint(info.value(QStringLiteral("endpoint")).toString());
        const Server typed = ServerListModel::serverFromMap(fields);
        if (endpoint.isValid() && !endpoint.path().isEmpty() &&
            endpoint.adjusted(QUrl::StripTrailingSlash) !=
                typed.url.adjusted(QUrl::StripTrailingSlash))
            line = tr("%1 It answered at %2.")
                       .arg(line, endpoint.toString(QUrl::RemoveUserInfo))
                       .trimmed();
        return {{QStringLiteral("headline"), error},
                {QStringLiteral("line"), line},
                {QStringLiteral("details"), QString()},
                {QStringLiteral("kind"), QStringLiteral("refused")}};
    }
    if (info.value(QStringLiteral("unrecognised")).toBool())
        return {{QStringLiteral("headline"), error},
                {QStringLiteral("line"),
                 tr("Check the address, or pick its engine and test again. Saved anyway, it is "
                    "tested again when used.")},
                {QStringLiteral("details"), errorDetail},
                {QStringLiteral("kind"), QStringLiteral("unrecognised")}};
    const Server server = ServerListModel::serverFromMap(fields);
    ErrorWords::Subject subject;
    const QUrl &url = server.url;
    if (url.isValid() && !url.host().isEmpty())
        subject.address =
            url.port() > 0 ? QStringLiteral("%1:%2").arg(url.host()).arg(url.port()) : url.host();
    subject.server = server.name.isEmpty() ? subject.address : server.name;
    subject.engine = server.engineName();
    subject.authMode = server.authMode;
    subject.pinnedCertificate = server.certificateSha256;
    // runServerTest: the raw error alone, or the sheet's words with the raw one under them.
    const QString raw = errorDetail.isEmpty() ? error : errorDetail;
    const QString refusedText = errorDetail.isEmpty() ? QString() : error;
    const ApiError parsed = ApiError::fromString(raw);
    if (parsed.kind() == ApiError::Kind::Unknown) {
        // Not a request that failed ("not a URL"): the words are the sheet's own.
        return {{QStringLiteral("headline"), raw},
                {QStringLiteral("line"), QString()},
                {QStringLiteral("details"), QString()},
                {QStringLiteral("kind"), QStringLiteral("request")}};
    }
    return ErrorWords::forTest(parsed, subject, refusedText).toMap();
}

QString App::guardNote(const QString &key) const
{
    if (serverOtherEngine())
        return ErrorWords::guardEngine(m_server, key);
    if (m_serverVersionRefused)
        return ErrorWords::guardVersion(m_server, key);
    return ErrorWords::guard(m_server.name, key, m_serverRefused, serverWaiting());
}

void App::notifyServerLost(const ApiError &error, int retrySeconds)
{
    ErrorWords::Subject subject = errorSubject();
    subject.retrySeconds = retrySeconds;
    subject.silentSeconds = m_engine->globalState()->silentSeconds();
    addBusyDrive(subject); // C60 BZ7: the notice's body names the saturated drive
    const ErrorWords::Text text = ErrorWords::forServer(error, subject);
    m_notifier->notifyServerLost(m_server.id, text.headline, text.line);
}

QString App::actionFailureText(const ApiError &error, const QString &torrent, const QString &folder)
{
    ErrorWords::Subject subject = errorSubject();
    subject.torrent = torrent;
    subject.folder = folder;
    const ErrorWords::Text words = ErrorWords::forRequest(error, subject);
    m_actionFailure = words.toMap();
    Q_EMIT actionFailureChanged();
    const QString sentence = words.sentence();
    return sentence.isEmpty() ? error.toString() : sentence;
}

QVariantList App::serverRows() const
{
    QVariantList current;
    QVariantList others;
    const auto torrentsText = [](int count) { return tr("%n torrents", nullptr, count); };
    for (int row = 0; row < m_serverList->count(); ++row) {
        const QModelIndex at = m_serverList->index(row, 0);
        const auto role = [&](ServerListModel::Role r) { return m_serverList->data(at, r); };
        const QString id = role(ServerListModel::IdRole).toString();
        const QString address = role(ServerListModel::UrlTextRole).toString();
        const QString state = role(ServerListModel::StateRole).toString();
        const bool isCurrent = role(ServerListModel::IsCurrentRole).toBool();
        QStringList detail{address};
        QString meta;
        if (isCurrent) {
            meta = tr("on it now");
            // docs/44 D11: waiting on a timeout, or nothing there.
            if (state == QLatin1String("waiting"))
                detail << tr("isn't answering");
            else if (state == QLatin1String("down"))
                // C25 K10: deluge-web there, its daemon not.
                detail << (ErrorWords::isNoDaemon(m_serverError)
                               ? ErrorWords::shortReason(m_serverError)
                               : tr("unreachable"));
            else if (state == QLatin1String("refused"))
                detail << (serverOtherEngine()      ? ErrorWords::engineReason(m_server)
                           : m_serverVersionRefused ? ErrorWords::versionReason()
                                                    : tr("sign-in refused"));
            else if (state == QLatin1String("certificate"))
                detail << tr("certificate refused");
            else if (state == QLatin1String("syncing"))
                detail << tr("first sync");
            else if (state == QLatin1String("connecting"))
                detail << tr("connecting");
            else
                detail << torrentsText(m_engine->torrents()->count());
            // C25 K12: the engine and the version it answered with, "qBittorrent 5.3.0".
            const QString version = m_engine->globalState()->serverVersion();
            if (!version.isEmpty() && state != QLatin1String("down") &&
                state != QLatin1String("waiting") && state != QLatin1String("refused"))
                detail << tr("%1 %2").arg(serverEngineName(),
                                          version.startsWith(QLatin1Char('v')) ? version.mid(1)
                                                                               : version);
        } else if (state == QLatin1String("refused")) {
            // C28: another engine's server, never asked.
            meta = role(ServerListModel::LastReasonRole).toString();
            detail << role(ServerListModel::LastDetailRole).toString();
        } else if (state == QLatin1String("failed")) {
            meta = role(ServerListModel::LastReasonRole).toString();
            detail << role(ServerListModel::EngineTextRole).toString(); // C25 K12
            detail << tr("last try %1").arg(role(ServerListModel::LastSeenRole).toString());
            const QString why = role(ServerListModel::LastDetailRole).toString();
            if (!why.isEmpty())
                detail << why;
        } else if (state == QLatin1String("seen")) {
            const int count = role(ServerListModel::LastCountRole).toInt();
            if (count >= 0)
                meta = torrentsText(count);
            detail << role(ServerListModel::EngineTextRole).toString(); // C25 K12
            detail << tr("last seen %1").arg(role(ServerListModel::LastSeenRole).toString());
        } else {
            detail << role(ServerListModel::EngineTextRole).toString(); // C25 K12
            detail << tr("not seen yet");
        }
        detail.removeAll(QString());
        const QVariantMap item{
            {QStringLiteral("key"), id},
            {QStringLiteral("title"), role(ServerListModel::NameRole)},
            {QStringLiteral("meta"), meta},
            {QStringLiteral("detail"), detail.join(QStringLiteral(" · "))},
            {QStringLiteral("current"), isCurrent},
            {QStringLiteral("state"), state},
            {QStringLiteral("address"), address},
            {QStringLiteral("countText"), role(ServerListModel::CountTextRole)},
            {QStringLiteral("lastReason"), role(ServerListModel::LastReasonRole)},
            {QStringLiteral("lastCount"), role(ServerListModel::LastCountRole)},
        };
        (isCurrent ? current : others).append(item);
    }
    return current + others;
}

QVariantMap App::busiestOtherServer() const
{
    const QString id = m_serverList->busiestOther();
    const int row = m_serverList->indexOfId(id);
    if (row < 0)
        return {};
    const QModelIndex at = m_serverList->index(row, 0);
    return {
        {QStringLiteral("id"), id},
        {QStringLiteral("name"), m_serverList->data(at, ServerListModel::NameRole)},
        {QStringLiteral("count"), m_serverList->data(at, ServerListModel::LastCountRole)},
    };
}

ErrorWords::Text App::addFailureWords(const ApiError &error, const QString &torrent) const
{
    if (error.kind() == ApiError::Kind::Cancelled)
        return addLeftWords(torrent.isEmpty() ? tr("The torrent") : torrent, true);
    ErrorWords::Subject subject = errorSubject();
    subject.torrent = torrent;
    return ErrorWords::forRequest(error, subject);
}

void App::failAdd(const ApiError &error, const QVariantMap &request)
{
    if (error.kind() == ApiError::Kind::Cancelled) {
        failAddLeft(request, true);
        return;
    }
    const ErrorWords::Text words =
        addFailureWords(error, request.value(QStringLiteral("name")).toString());
    m_addFailure = words.toMap();
    Q_EMIT addFailureChanged();
    const QString sentence = words.sentence();
    finishAdd(request, false, sentence.isEmpty() ? error.message() : sentence, QString());
}

void App::failAddInPart(const AddResult &added, const QVariantMap &request)
{
    const QVariantList items = request.value(QStringLiteral("items")).toList();
    ErrorWords::Subject subject = errorSubject();
    // Which item each answer is for: the .torrents are sent before the magnets and links.
    QList<QVariantMap> sent;
    for (const bool files : {true, false}) {
        for (const QVariant &value : items) {
            const QVariantMap item = value.toMap();
            const QString kind = item.value(QStringLiteral("kind")).toString();
            if (files ? kind == QLatin1String("file")
                      : kind == QLatin1String("magnet") || kind == QLatin1String("url"))
                sent.append(item);
        }
    }
    const bool oneByOne = added.each.size() == sent.size();
    // The one left out by name, when the server says which or the ids tell it from the others (a
    // link has none). And the links that went in, which the sheet has no hash to know by (#405).
    QStringList unseen;
    QStringList linksIn;
    for (qsizetype i = 0; i < sent.size(); ++i) {
        const QVariantMap &item = sent.at(i);
        const QString id =
            TorrentFile::torrentIdFor(item.value(QStringLiteral("infoHashV1")).toString(),
                                      item.value(QStringLiteral("infoHashV2")).toString());
        const AddResult::Took took = oneByOne ? added.each.at(i) : AddResult::Took::Unsaid;
        if (oneByOne ? took == AddResult::Took::Refused
                     : id.isEmpty() || !added.addedIds.contains(id, Qt::CaseInsensitive))
            unseen.append(item.value(QStringLiteral("name")).toString());
        if (id.isEmpty() &&
            (took == AddResult::Took::Added || took == AddResult::Took::AlreadyThere))
            linksIn.append(item.value(QStringLiteral("value")).toString());
    }
    if (added.missing == 1 && unseen.size() == 1)
        subject.torrent = unseen.first();
    const ErrorWords::Text words =
        ErrorWords::forAddedInPart(added.missing, int(items.size()), added.why, subject);
    qWarning().noquote() << QStringLiteral("batch add: %1").arg(words.sentence());
    m_addFailure = words.toMap();
    m_addFailure[QStringLiteral("linksIn")] = linksIn;
    Q_EMIT addFailureChanged();
    finishAdd(request, false, words.sentence(), QString());
}

void App::sayAddUnset(const AddResult &added, const QVariantMap &request)
{
    if (added.unset == AddResult::FollowUp::None)
        return;
    const bool limits = added.unset == AddResult::FollowUp::SpeedLimits;
    const qsizetype count = added.unsetIds.size();
    QString name = request.value(QStringLiteral("name")).toString();
    for (const QVariant &value : request.value(QStringLiteral("items")).toList()) {
        const QVariantMap item = value.toMap();
        const QString id =
            TorrentFile::torrentIdFor(item.value(QStringLiteral("infoHashV1")).toString(),
                                      item.value(QStringLiteral("infoHashV2")).toString());
        if (count == 1 && added.unsetIds.first().compare(id, Qt::CaseInsensitive) == 0)
            name = item.value(QStringLiteral("name")).toString();
    }
    if (name.isEmpty())
        name = tr("The torrent");
    ErrorWords::Text words;
    words.kind = QStringLiteral("request");
    if (count > 1)
        words.headline = (limits ? tr("%1 torrents were added, but their speed limits were not set")
                                 : tr("%1 torrents were added, but their label was not set"))
                             .arg(count);
    else
        words.headline = (limits ? tr("%1 was added, but its speed limits were not set")
                                 : tr("%1 was added, but its label was not set"))
                             .arg(name);
    const ErrorWords::Text reason = ErrorWords::forRequest(added.unsetWhy, errorSubject());
    words.details = reason.details;
    words.line = added.unsetWhy.kind() == ApiError::Kind::Cancelled ? tr("the server was switched")
                                                                    : reason.headline;
    qWarning().noquote() << QStringLiteral("add: %1").arg(words.sentence());
    m_actionFailure = words.toMap();
    Q_EMIT actionFailureChanged();
    Q_EMIT actionFailed(QString(), words.sentence());
}

void App::failAddLeft(const QVariantMap &request, bool sent)
{
    QString torrent = request.value(QStringLiteral("name")).toString();
    if (torrent.isEmpty())
        torrent =
            request.contains(QStringLiteral("items")) ? tr("The torrents") : tr("The torrent");
    const ErrorWords::Text words = addLeftWords(torrent, sent);
    m_addFailure = words.toMap();
    Q_EMIT addFailureChanged();
    finishAdd(request, false, words.sentence(), QString());
}

void App::loadEmptyDemo()
{
    startDemo(1, false);
    QJsonArray removed;
    for (const QString &hash : m_engine->torrents()->hashes())
        removed.append(hash);
    QJsonObject diff;
    diff[QStringLiteral("rid")] = 2;
    diff[QStringLiteral("torrents_removed")] = removed;
    applyDemoData(diff);
}

bool App::serversFolded() const
{
    const_cast<App *>(this)->loadSettings();
    return m_serversFolded;
}

void App::setServersFolded(bool folded)
{
    loadSettings();
    if (m_serversFolded == folded)
        return;
    m_serversFolded = folded;
    saveSettings();
    Q_EMIT settingsChanged();
}

} // namespace omaseed::app
