#include "core/engines/qbt/QbtClient.hpp"

#include "core/CertificatePin.hpp"
#include "core/Redirects.hpp"
#include "core/Version.hpp"

#include <QHttpMultiPart>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QSet>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslError>
#include <QTimer>
#include <QVersionNumber>

#include <functional>
#include <type_traits>
#include <utility>

namespace omaseed::core {
namespace {

Q_LOGGING_CATEGORY(lcQbt, "omaseed.qbt", QtInfoMsg)

constexpr auto kApiPrefix = "/api/v2/";
constexpr int kMaxRetriesCap = 10;

/// QUrlQuery stores items already percent-encoded, so every value goes through this.
void addItem(QUrlQuery &query, const QString &key, const QString &value)
{
    query.addQueryItem(QString::fromLatin1(QUrl::toPercentEncoding(key)),
                       QString::fromLatin1(QUrl::toPercentEncoding(value)));
}

/// A value qBittorrent percent-decodes once more, after the form has been: escaped a time more, so
/// its own escapes reach the server (#391). What a URL is made of stays as it is, so one with no
/// escapes reads the same on a server that doesn't.
QString decodedAgain(const QString &value)
{
    return QString::fromLatin1(
        QUrl::toPercentEncoding(value, QByteArrayLiteral(":/?#[]@!$&'()*+,;=")));
}

/// `urls` as one list whose items the server decodes again.
QString decodedAgain(const QStringList &urls, const QString &separator = QStringLiteral("|"))
{
    QStringList items;
    items.reserve(urls.size());
    for (const QString &url : urls)
        items.append(decodedAgain(url));
    return items.join(separator);
}

/// A web seed as the server takes it. It lists one with QUrl::toString(), which shows "%20" as a
/// space, and refuses a space when the URL comes back.
QString webSeedUrl(const QString &url)
{
    const QByteArray encoded = QUrl(url).toEncoded();
    return encoded.isEmpty() ? url : QString::fromLatin1(encoded);
}

QStringList webSeedUrls(const QStringList &urls)
{
    QStringList out;
    out.reserve(urls.size());
    for (const QString &url : urls)
        out.append(webSeedUrl(url));
    return out;
}

/// "v5.3.1" → 5.3.1; null when there is no number.
QVersionNumber versionNumber(const QString &version)
{
    return QVersionNumber::fromString(version.startsWith(QLatin1Char('v')) ? version.mid(1)
                                                                           : version);
}

QString firstLine(const QByteArray &body)
{
    QString text = QString::fromUtf8(body).trimmed();
    const qsizetype newline = text.indexOf(QLatin1Char('\n'));
    if (newline >= 0)
        text.truncate(newline);
    if (text.size() > 120)
        text = text.left(117) + QStringLiteral("...");
    return text;
}

Result<QString> parseText(const QByteArray &body)
{
    return QString::fromUtf8(body).trimmed();
}

QJsonDocument parseJson(const QByteArray &body, const QString &path, ApiError *error)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(body, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        *error = ApiError(ApiError::Kind::Parse,
                          QStringLiteral("%1: %2").arg(path, parseError.errorString()));
    }
    return document;
}

Result<QJsonObject> parseObject(const QByteArray &body, const QString &path)
{
    ApiError error;
    const QJsonDocument document = parseJson(body, path, &error);
    if (error.isError())
        return error;
    if (!document.isObject())
        return ApiError(ApiError::Kind::Parse,
                        QStringLiteral("%1: expected a JSON object").arg(path));
    return document.object();
}

Result<QJsonArray> parseArray(const QByteArray &body, const QString &path)
{
    ApiError error;
    const QJsonDocument document = parseJson(body, path, &error);
    if (error.isError())
        return error;
    if (!document.isArray())
        return ApiError(ApiError::Kind::Parse,
                        QStringLiteral("%1: expected a JSON array").arg(path));
    return document.array();
}

QString contentLayoutName(QbtClient::ContentLayout layout)
{
    switch (layout) {
    case QbtClient::ContentLayout::Original:
        return QStringLiteral("Original");
    case QbtClient::ContentLayout::Subfolder:
        return QStringLiteral("Subfolder");
    case QbtClient::ContentLayout::NoSubfolder:
        return QStringLiteral("NoSubfolder");
    }
    return QStringLiteral("Original");
}

/// A ratio limit as plain decimal text. QString::number's default ('g', 6 significant
/// digits) turns 1.2345678 into 1.23457 and 1234567.5 into 1.23457e+06.
QString ratioText(double ratio)
{
    QString text = QString::number(ratio, 'f', 4);
    if (text.contains(QLatin1Char('.'))) {
        while (text.endsWith(QLatin1Char('0')))
            text.chop(1);
        if (text.endsWith(QLatin1Char('.')))
            text.chop(1);
    }
    return text;
}

/// A multipart filename qBittorrent can read: it ignores the name anyway, and quotes, CR/LF
/// or non-Latin-1 characters would break the header (Qt sends it as Latin-1).
QString safeUploadName(const QString &fileName)
{
    QString out;
    out.reserve(fileName.size());
    for (const QChar c : fileName) {
        const char16_t u = c.unicode();
        if (u < 0x20 || u >= 0x7f || u == u'"' || u == u'\\')
            out += QLatin1Char('_');
        else
            out += c;
    }
    return out.isEmpty() ? QStringLiteral("upload.torrent") : out;
}

void addBoolItem(QUrlQuery &query, const QString &key, bool value)
{
    addItem(query, key, value ? QStringLiteral("true") : QStringLiteral("false"));
}

/// Shared between torrentsAddUrls and torrentsAddFile.
void applyAddOptions(QUrlQuery &form, const QbtClient::AddOptions &options)
{
    if (options.savepath)
        addItem(form, QStringLiteral("savepath"), *options.savepath);
    if (options.downloadPath)
        addItem(form, QStringLiteral("downloadPath"), *options.downloadPath);
    if (options.useDownloadPath)
        addBoolItem(form, QStringLiteral("useDownloadPath"), *options.useDownloadPath);
    if (options.category)
        addItem(form, QStringLiteral("category"), *options.category);
    if (!options.tags.isEmpty())
        addItem(form, QStringLiteral("tags"), options.tags.join(QLatin1Char(',')));
    if (options.stopped) {
        // 5.x renamed `paused` to `stopped`; sending both keeps this working on either.
        addBoolItem(form, QStringLiteral("stopped"), *options.stopped);
        addBoolItem(form, QStringLiteral("paused"), *options.stopped);
    }
    if (options.skipChecking) {
        // Web API 2.16.0 renamed it; a server it can't place gets both (AddOptions::apiVersion).
        const bool known = !QVersionNumber::fromString(options.apiVersion).isNull();
        const bool seedMode = QbtClient::supportsSeedMode(options.apiVersion);
        if (seedMode || !known)
            addBoolItem(form, QStringLiteral("seedMode"), *options.skipChecking);
        if (!seedMode)
            addBoolItem(form, QStringLiteral("skip_checking"), *options.skipChecking);
    }
    if (options.contentLayout)
        addItem(form, QStringLiteral("contentLayout"), contentLayoutName(*options.contentLayout));
    if (options.rename)
        addItem(form, QStringLiteral("rename"), *options.rename);
    if (options.upLimit)
        addItem(form, QStringLiteral("upLimit"), QString::number(*options.upLimit));
    if (options.dlLimit)
        addItem(form, QStringLiteral("dlLimit"), QString::number(*options.dlLimit));
    if (options.ratioLimit)
        addItem(form, QStringLiteral("ratioLimit"), ratioText(*options.ratioLimit));
    if (options.seedingTimeLimit)
        addItem(
            form, QStringLiteral("seedingTimeLimit"), QString::number(*options.seedingTimeLimit));
    if (options.autoTMM)
        addBoolItem(form, QStringLiteral("autoTMM"), *options.autoTMM);
    if (options.sequentialDownload)
        addBoolItem(form, QStringLiteral("sequentialDownload"), *options.sequentialDownload);
    if (options.firstLastPiecePrio)
        addBoolItem(form, QStringLiteral("firstLastPiecePrio"), *options.firstLastPiecePrio);
    if (options.cookie)
        addItem(form, QStringLiteral("cookie"), *options.cookie);
    if (!options.filePriorities.isEmpty()) {
        QStringList priorities;
        priorities.reserve(options.filePriorities.size());
        for (const int priority : options.filePriorities)
            priorities.append(QString::number(priority));
        addItem(form, QStringLiteral("filePriorities"), priorities.join(QLatin1Char(',')));
    }
    if (options.stopCondition)
        addItem(form, QStringLiteral("stopCondition"), *options.stopCondition);
    if (options.downloader)
        addItem(form, QStringLiteral("downloader"), *options.downloader);
}

bool isNetworkFailure(QNetworkReply::NetworkError error)
{
    switch (error) {
    case QNetworkReply::ConnectionRefusedError:
    case QNetworkReply::RemoteHostClosedError:
    case QNetworkReply::HostNotFoundError:
    case QNetworkReply::SslHandshakeFailedError:
    case QNetworkReply::TemporaryNetworkFailureError:
    case QNetworkReply::NetworkSessionFailedError:
    case QNetworkReply::ProxyConnectionRefusedError:
    case QNetworkReply::ProxyConnectionClosedError:
    case QNetworkReply::ProxyNotFoundError:
    case QNetworkReply::UnknownNetworkError:
    case QNetworkReply::UnknownProxyError:
        return true;
    default:
        return false;
    }
}

} // namespace

/// One request in the queue. It outlives its QNetworkReply: a retry sends it again.
struct QbtClient::Job
{
    RequestSpec spec;
    int attempt = 0;       ///< attempts already finished
    bool relogged = false; ///< an auth retry was already spent on this job
    bool cancelled = false;
    QPointer<QNetworkReply> networkReply;
    QNetworkReply::NetworkError networkError = QNetworkReply::NoError;
    /// The certificate TLS refused on the last attempt (CertificatePin form), or empty.
    QString refusedCertificate;
    QString refusedCertificateReason;
    /// The HTTP status of the last attempt (0 without one), for the calls whose 2xx statuses
    /// mean different things (torrentsFetchMetadata: 202 still looking, 200 done).
    int httpStatus = 0;
    std::function<void(const QByteArray &, const ApiError &, int)> deliver;
};

QbtClient::QbtClient(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
{
    m_nam->setAutoDeleteReplies(false);
    Redirects::restrict(m_nam);
}

QbtClient::~QbtClient()
{
    cancelAll();
}

QUrl QbtClient::baseUrl() const
{
    return m_baseUrl;
}

void QbtClient::setBaseUrl(const QUrl &baseUrl)
{
    if (m_baseUrl == baseUrl)
        return;
    m_baseUrl = baseUrl;
    m_serverVersion = {};
    // Every job builds its URL when it is sent, so anything still queued, waiting for a
    // login or backing off would otherwise go to the new server with the old server's
    // intent (a delete, a setLocation, a torrent id). Drop it all instead.
    cancelAll();
}

void QbtClient::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey;
}

bool QbtClient::hasApiKey() const
{
    return !m_apiKey.isEmpty();
}

void QbtClient::setCredentials(const QString &username, const QString &password)
{
    // Whoever sets credentials (again) wants them tried: lift the "server said no" latch.
    m_loginRejected = false;
    if (m_username == username && m_password == password)
        return;
    m_username = username;
    m_password = password;
    // A different credential means any session cookie we hold is the wrong one.
    m_nam->setCookieJar(new QNetworkCookieJar());
}

void QbtClient::allowLoginAgain()
{
    m_loginRejected = false;
}

bool QbtClient::hasCredentials() const
{
    return !m_username.isEmpty();
}

void QbtClient::clearAuth()
{
    m_apiKey.clear();
    m_username.clear();
    m_password.clear();
    m_loginRejected = false;
    m_nam->setCookieJar(new QNetworkCookieJar());
    // Queued work was built for the identity just forgotten; see setBaseUrl().
    cancelAll();
    setAuthState(AuthState::Unknown);
}

QbtClient::AuthState QbtClient::authState() const
{
    return m_authState;
}

void QbtClient::setPinnedCertificate(const QString &sha256)
{
    const QString pin = CertificatePin::normalized(sha256);
    if (pin == m_pinnedCertificate)
        return;
    m_pinnedCertificate = pin;
    // A pooled connection keeps the TLS session it was allowed under: one accepted with the
    // old pin must not carry on under a new one (or none).
    m_nam->clearConnectionCache();
}

QString QbtClient::pinnedCertificate() const
{
    return m_pinnedCertificate;
}

std::chrono::milliseconds QbtClient::timeout() const
{
    return m_timeout;
}

void QbtClient::setTimeout(std::chrono::milliseconds timeout)
{
    m_timeout = timeout;
}

int QbtClient::maxRetries() const
{
    return m_maxRetries;
}

void QbtClient::setMaxRetries(int retries)
{
    // Capped so the doubling back-off (1 << attempt) can never overflow.
    m_maxRetries = qBound(0, retries, kMaxRetriesCap);
}

std::chrono::milliseconds QbtClient::retryBackoff() const
{
    return m_retryBackoff;
}

void QbtClient::setRetryBackoff(std::chrono::milliseconds backoff)
{
    m_retryBackoff = backoff;
}

int QbtClient::maxConcurrentRequests() const
{
    return m_maxConcurrent;
}

void QbtClient::setMaxConcurrentRequests(int count)
{
    m_maxConcurrent = qMax(1, count);
    pump();
}

// --- plumbing ---------------------------------------------------------------------------

QUrl QbtClient::endpointUrl(const QString &path, const QUrlQuery &query) const
{
    QUrl url = m_baseUrl;
    QString base = url.path();
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);
    QString tail = path;
    while (tail.startsWith(QLatin1Char('/')))
        tail.remove(0, 1);
    url.setPath(base + QString::fromLatin1(kApiPrefix) + tail);
    if (!query.isEmpty())
        url.setQuery(query);
    return url;
}

template<class T, class Fn>
Reply<T> *QbtClient::submit(RequestSpec spec, Fn parse)
{
    auto *reply = new Reply<T>(this);
    auto job = std::make_shared<Job>();
    job->spec = std::move(spec);

    QPointer<Reply<T>> guard(reply);
    job->deliver = [guard, parse](const QByteArray &body, const ApiError &error, int status) {
        if (guard.isNull())
            return;
        if (error.isError())
            guard->complete(Result<T>(error));
        else if constexpr (std::is_invocable_v<Fn, const QByteArray &, int>)
            guard->complete(parse(body, status));
        else
            guard->complete(parse(body));
    };

    connect(reply, &ReplyBase::abortRequested, this, [this, job]() { cancelJob(job); });
    enqueue(job);
    return reply;
}

void QbtClient::enqueue(const JobPtr &job)
{
    if (m_baseUrl.isEmpty() || !m_baseUrl.isValid()) {
        const ApiError error(ApiError::Kind::Network,
                             QStringLiteral("%1: no server URL is configured").arg(job->spec.path));
        QTimer::singleShot(0, this, [this, job, error]() { finishJob(job, QByteArray(), error); });
        return;
    }
    m_queued.append(job);
    pump();
}

void QbtClient::pump()
{
    // In queue order, except that a job with a slot of its own (sync/maindata) never waits
    // for the shared ones: one of those is out at a time, as SyncEngine asks it.
    int shared = 0;
    int own = 0;
    for (const JobPtr &active : std::as_const(m_active))
        ++(active->spec.ownSlot ? own : shared);
    for (auto it = m_queued.begin(); it != m_queued.end();) {
        const JobPtr job = *it;
        if (job->spec.ownSlot ? own > 0 : shared >= m_maxConcurrent) {
            ++it;
            continue;
        }
        ++(job->spec.ownSlot ? own : shared);
        it = m_queued.erase(it);
        send(job);
    }
}

void QbtClient::send(const JobPtr &job)
{
    QNetworkRequest request(endpointUrl(job->spec.path, job->spec.query));
    // RemoveUserInfo: a URL typed as http://user:pass@host must not leak the password
    // into every Origin/Referer header.
    const QByteArray origin = m_baseUrl
                                  .toString(QUrl::RemoveUserInfo | QUrl::RemovePath |
                                            QUrl::RemoveQuery | QUrl::RemoveFragment)
                                  .toUtf8();
    request.setRawHeader("Referer", origin);
    request.setRawHeader("Origin", origin);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("omaseed/%1").arg(version()));
    if (!m_apiKey.isEmpty())
        request.setRawHeader("Authorization", QByteArrayLiteral("Bearer ") + m_apiKey.toUtf8());
    request.setTransferTimeout(m_timeout);

    QNetworkReply *networkReply = nullptr;
    if (job->spec.verb == QLatin1String("POST")) {
        if (job->spec.buildMultiPart) {
            // A fresh body per attempt, owned by the reply that sends it, so the one-shot
            // re-login retry can resend it. QNetworkAccessManager sets its own Content-Type
            // (with the boundary) for us.
            QHttpMultiPart *multiPart = job->spec.buildMultiPart();
            networkReply = m_nam->post(request, multiPart);
            multiPart->setParent(networkReply);
        } else {
            request.setHeader(QNetworkRequest::ContentTypeHeader,
                              QStringLiteral("application/x-www-form-urlencoded"));
            networkReply = m_nam->post(request, job->spec.form.query(QUrl::FullyEncoded).toUtf8());
        }
    } else {
        networkReply = m_nam->get(request);
    }

    Redirects::watch(networkReply);
    job->networkReply = networkReply;
    job->refusedCertificate.clear();
    job->refusedCertificateReason.clear();
    m_active.append(job);
    connect(networkReply,
            &QNetworkReply::sslErrors,
            this,
            [this, job, networkReply](const QList<QSslError> &errors) {
                onSslErrors(job, networkReply, errors);
            });
    connect(
        networkReply, &QNetworkReply::finished, this, [this, job]() { onJobReplyFinished(job); });
}

void QbtClient::onSslErrors(const JobPtr &job,
                            QNetworkReply *networkReply,
                            const QList<QSslError> &errors)
{
    QSslCertificate certificate = networkReply->sslConfiguration().peerCertificate();
    for (const QSslError &error : errors) {
        if (!certificate.isNull())
            break;
        certificate = error.certificate();
    }
    const QString seen = CertificatePin::fingerprint(certificate);
    if (!seen.isEmpty() && seen == m_pinnedCertificate) {
        // Exactly the certificate the person chose to trust for this server: whatever the
        // system holds against it (self-signed, a name that does not match) is accepted.
        networkReply->ignoreSslErrors(errors);
        return;
    }
    job->refusedCertificate = seen;
    job->refusedCertificateReason =
        errors.isEmpty() ? QString() : errors.constFirst().errorString();
}

void QbtClient::onJobReplyFinished(const JobPtr &job)
{
    QNetworkReply *networkReply = job->networkReply;
    if (networkReply == nullptr)
        return;
    job->networkReply = nullptr;
    m_active.removeOne(job);

    const int status = networkReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    job->httpStatus = status;
    // An aborted reply is closed already; reading it would only warn.
    const QByteArray body = networkReply->isReadable() ? networkReply->readAll() : QByteArray();
    job->networkError = networkReply->error();
    const QString reason =
        job->networkError == QNetworkReply::NoError ? firstLine(body) : networkReply->errorString();
    const ApiError redirected = Redirects::refusal(
        networkReply, QStringLiteral("%1 %2").arg(job->spec.verb, job->spec.path), m_baseUrl);
    networkReply->deleteLater();
    ++job->attempt;

    ApiError error =
        redirected.isError() && !job->cancelled ? redirected : mapError(job, status, reason);
    if (job->spec.forbiddenMayNameRequest && status == 403) {
        const QByteArray own = body.trimmed();
        if (!own.isEmpty() && own != QByteArrayLiteral("Forbidden")) {
            error = ApiError(
                ApiError::Kind::Forbidden,
                QStringLiteral("%1 %2: %3").arg(job->spec.verb, job->spec.path, firstLine(own)),
                status);
            finishJob(job, body, error);
            pump();
            return;
        }
    }
    if (job->spec.errorKeepsBody && status >= 400 && status < 500 && status != 401 &&
        status != 403 && !body.trimmed().isEmpty()) {
        error = ApiError::fromHttpStatus(
            status,
            QStringLiteral("%1 %2: %3").arg(job->spec.verb, job->spec.path, firstLine(body)));
    }
    if (job->spec.isLogin) {
        if (!error.isError()) {
            // 5.x answers 204; older builds answer 200 with "Ok." or "Fails.".
            const QByteArray trimmed = body.trimmed();
            if (!trimmed.isEmpty() && trimmed != QByteArrayLiteral("Ok.")) {
                error = ApiError(ApiError::Kind::Unauthorized,
                                 QStringLiteral("auth/login: %1").arg(firstLine(body)),
                                 status);
            }
        }
        // qBittorrent bans the client IP after a handful of failed logins (5 by default,
        // for an hour), so once the server has said no we stop logging in by ourselves
        // until someone hands us credentials again.
        if (!error.isError())
            m_loginRejected = false;
        else if (error.kind() == ApiError::Kind::Unauthorized ||
                 error.kind() == ApiError::Kind::Forbidden) {
            m_loginRejected = true;
            m_loginRejectedKind = error.kind();
        }
    }

    if (!error.isError()) {
        setAuthState(AuthState::Ok);
        finishJob(job, body, ApiError());
        pump();
        return;
    }

    const bool authFailure =
        error.kind() == ApiError::Kind::Unauthorized || error.kind() == ApiError::Kind::Forbidden;
    if (authFailure && !job->spec.isLogin && !job->relogged && hasCredentials() &&
        !m_loginRejected && job->spec.allowReloginRetry) {
        job->relogged = true;
        m_waitingForLogin.append(job);
        qCDebug(lcQbt) << "auth failure on" << job->spec.path << "- logging in and retrying";
        startLogin();
        pump();
        return;
    }
    if (authFailure && !job->spec.isLogin && !job->relogged && hasCredentials() &&
        m_loginRejected && job->spec.allowReloginRetry) {
        // The re-login this call would have made is held back because the server already
        // refused the credential. Answer as that login did (a wrong password stays
        // Unauthorized / NeedsCredential), not with the bare 403 an unauthenticated call gets.
        error = ApiError(m_loginRejectedKind,
                         QStringLiteral("%1 %2: sign-in was refused, not retried")
                             .arg(job->spec.verb, job->spec.path),
                         error.httpStatus());
    }

    if (error.isTransient() && job->spec.retryOnTransient && job->attempt <= m_maxRetries) {
        const auto delay = m_retryBackoff * (1 << (job->attempt - 1));
        qCDebug(lcQbt) << "retrying" << job->spec.path << "attempt" << job->attempt + 1 << "in"
                       << delay.count() << "ms";
        // Parked in m_backingOff so abort()/cancelAll() can still find it; a job cancelled
        // meanwhile is gone from the list and the timer does nothing.
        m_backingOff.append(job);
        QTimer::singleShot(delay, this, [this, job]() {
            if (!m_backingOff.removeOne(job))
                return;
            m_queued.prepend(job);
            pump();
        });
        pump();
        return;
    }

    if (error.kind() == ApiError::Kind::Unauthorized)
        setAuthState(AuthState::NeedsCredential);
    else if (error.kind() == ApiError::Kind::Forbidden)
        setAuthState(AuthState::Forbidden);

    finishJob(job, body, error);
    pump();
}

ApiError QbtClient::mapError(const JobPtr &job, int status, const QString &reason) const
{
    const QString where = QStringLiteral("%1 %2").arg(job->spec.verb, job->spec.path);
    const auto describe = [&where, &reason]() {
        return reason.isEmpty() ? where : QStringLiteral("%1: %2").arg(where, reason);
    };

    if (job->cancelled)
        return ApiError(ApiError::Kind::Cancelled, QStringLiteral("%1: cancelled").arg(where));

    if (job->networkError == QNetworkReply::NoError)
        return ApiError::fromHttpStatus(status, describe());

    if (job->networkError == QNetworkReply::TimeoutError ||
        job->networkError == QNetworkReply::OperationCanceledError) {
        return ApiError(
            ApiError::Kind::Timeout,
            QStringLiteral("%1: no reply within %2 ms").arg(where).arg(m_timeout.count()));
    }

    // A 2xx whose body then stopped short (#389) is no answer: what came is not all of it.
    if (status != 0 && (status < 200 || status >= 300))
        return ApiError::fromHttpStatus(status, describe());

    if (!job->refusedCertificate.isEmpty()) {
        const QString why =
            job->refusedCertificateReason.isEmpty() ? reason : job->refusedCertificateReason;
        return ApiError::certificate(why.isEmpty() ? where
                                                   : QStringLiteral("%1: %2").arg(where, why),
                                     job->refusedCertificate);
    }

    if (isNetworkFailure(job->networkError))
        return ApiError(ApiError::Kind::Network, describe());

    return ApiError(ApiError::Kind::Unknown, describe());
}

void QbtClient::finishJob(const JobPtr &job, const QByteArray &body, const ApiError &error)
{
    if (error.isError())
        qCDebug(lcQbt) << "failed:" << error.toString();
    if (job->deliver)
        job->deliver(body, error, job->httpStatus);
}

void QbtClient::cancelJob(const JobPtr &job)
{
    const ApiError cancelled(
        ApiError::Kind::Cancelled,
        QStringLiteral("%1 %2: cancelled").arg(job->spec.verb, job->spec.path));
    if (m_queued.removeOne(job) || m_waitingForLogin.removeOne(job) ||
        m_backingOff.removeOne(job)) {
        finishJob(job, QByteArray(), cancelled);
        pump();
        return;
    }
    if (m_active.contains(job)) {
        job->cancelled = true;
        if (job->networkReply)
            job->networkReply->abort(); // finishes through onJobReplyFinished
        return;
    }
}

void QbtClient::cancelAll()
{
    const QList<JobPtr> jobs = m_queued + m_waitingForLogin + m_backingOff + m_active;
    for (const JobPtr &job : jobs)
        cancelJob(job);
}

void QbtClient::startLogin()
{
    if (m_loginInFlight)
        return;
    if (!hasCredentials()) {
        onLoginFinished(
            ApiError(ApiError::Kind::Unauthorized, QStringLiteral("auth/login: no credentials")));
        return;
    }
    m_loginInFlight = true;

    RequestSpec spec;
    spec.verb = QStringLiteral("POST");
    spec.path = QStringLiteral("auth/login");
    addItem(spec.form, QStringLiteral("username"), m_username);
    addItem(spec.form, QStringLiteral("password"), m_password);
    spec.retryOnTransient = false;
    spec.isLogin = true;

    auto job = std::make_shared<Job>();
    job->spec = std::move(spec);
    job->deliver = [this](const QByteArray &, const ApiError &error, int) {
        onLoginFinished(error);
    };
    m_queued.prepend(job);
    pump();
}

void QbtClient::onLoginFinished(const ApiError &error)
{
    m_loginInFlight = false;
    const QList<JobPtr> waiting = m_waitingForLogin;
    m_waitingForLogin.clear();

    if (error.kind() == ApiError::Kind::Cancelled) {
        // cancelAll() or the destructor dropped the login: that says nothing about the
        // credentials, so the auth state stays as it was.
        for (const JobPtr &job : waiting)
            finishJob(job, QByteArray(), error);
        pump();
        return;
    }

    if (error.isError()) {
        setAuthState(error.kind() == ApiError::Kind::Forbidden ? AuthState::Forbidden
                                                               : AuthState::NeedsCredential);
        for (const JobPtr &job : waiting)
            finishJob(job, QByteArray(), error);
        pump();
        return;
    }

    setAuthState(AuthState::Ok);
    for (const JobPtr &job : waiting)
        m_queued.append(job);
    pump();
}

void QbtClient::setAuthState(AuthState state)
{
    if (m_authState == state)
        return;
    m_authState = state;
    Q_EMIT authStateChanged(state);
}

// --- generic calls ------------------------------------------------------------------------

Reply<QByteArray> *QbtClient::get(const QString &path, const QUrlQuery &query)
{
    RequestSpec spec;
    spec.path = path;
    spec.query = query;
    return submit<QByteArray>(std::move(spec),
                              [](const QByteArray &body) { return Result<QByteArray>(body); });
}

Reply<QByteArray> *QbtClient::post(const QString &path, const QUrlQuery &form)
{
    RequestSpec spec;
    spec.verb = QStringLiteral("POST");
    spec.path = path;
    spec.form = form;
    spec.retryOnTransient = false;
    return submit<QByteArray>(std::move(spec),
                              [](const QByteArray &body) { return Result<QByteArray>(body); });
}

// --- typed calls --------------------------------------------------------------------------

Reply<QString> *QbtClient::appVersion()
{
    RequestSpec spec;
    spec.path = QStringLiteral("app/version");
    return submit<QString>(std::move(spec), parseText);
}

Reply<QJsonArray> *QbtClient::appDirectoryContent(const QString &dirPath)
{
    RequestSpec spec;
    spec.path = QStringLiteral("app/getDirectoryContent");
    addItem(spec.query, QStringLiteral("dirPath"), dirPath);
    addItem(spec.query, QStringLiteral("mode"), QStringLiteral("all"));
    spec.errorKeepsBody = true;
    const QString path = spec.path;
    return submit<QJsonArray>(std::move(spec),
                              [path](const QByteArray &body) { return parseArray(body, path); });
}

Reply<QString> *QbtClient::webApiVersion()
{
    RequestSpec spec;
    spec.path = QStringLiteral("app/webapiVersion");
    return submit<QString>(std::move(spec), parseText);
}

Reply<QJsonObject> *QbtClient::appPreferences()
{
    RequestSpec spec;
    spec.path = QStringLiteral("app/preferences");
    const QString path = spec.path;
    return submit<QJsonObject>(std::move(spec),
                               [path](const QByteArray &body) { return parseObject(body, path); });
}

Reply<QByteArray> *QbtClient::appSetPreferences(const QJsonObject &changes)
{
    QUrlQuery form;
    addItem(form,
            QStringLiteral("json"),
            QString::fromUtf8(QJsonDocument(changes).toJson(QJsonDocument::Compact)));
    return post(QStringLiteral("app/setPreferences"), form);
}

Reply<QJsonObject> *QbtClient::appBuildInfo()
{
    RequestSpec spec;
    spec.path = QStringLiteral("app/buildInfo");
    const QString path = spec.path;
    return submit<QJsonObject>(std::move(spec),
                               [path](const QByteArray &body) { return parseObject(body, path); });
}

Reply<QJsonObject> *QbtClient::syncMainData(int rid)
{
    RequestSpec spec;
    spec.path = QStringLiteral("sync/maindata");
    spec.ownSlot = true;
    addItem(spec.query, QStringLiteral("rid"), QString::number(rid));
    const QString path = spec.path;
    return submit<QJsonObject>(std::move(spec),
                               [path](const QByteArray &body) { return parseObject(body, path); });
}

Reply<QJsonArray> *QbtClient::torrentsInfo(const TorrentsInfoQuery &query)
{
    RequestSpec spec;
    spec.path = QStringLiteral("torrents/info");
    if (query.filter)
        addItem(spec.query, QStringLiteral("filter"), *query.filter);
    if (query.category)
        addItem(spec.query, QStringLiteral("category"), *query.category);
    if (query.tag)
        addItem(spec.query, QStringLiteral("tag"), *query.tag);
    if (!query.hashes.isEmpty())
        addItem(spec.query, QStringLiteral("hashes"), query.hashes.join(QLatin1Char('|')));
    if (query.sort) {
        addItem(spec.query, QStringLiteral("sort"), *query.sort);
        addItem(spec.query,
                QStringLiteral("reverse"),
                query.reverse ? QStringLiteral("true") : QStringLiteral("false"));
    }
    if (query.limit > 0)
        addItem(spec.query, QStringLiteral("limit"), QString::number(query.limit));
    if (query.offset != 0)
        addItem(spec.query, QStringLiteral("offset"), QString::number(query.offset));
    const QString path = spec.path;
    return submit<QJsonArray>(std::move(spec),
                              [path](const QByteArray &body) { return parseArray(body, path); });
}

Reply<QJsonObject> *QbtClient::torrentsProperties(const QString &hash)
{
    RequestSpec spec;
    spec.path = QStringLiteral("torrents/properties");
    addItem(spec.query, QStringLiteral("hash"), hash);
    const QString path = spec.path;
    return submit<QJsonObject>(std::move(spec),
                               [path](const QByteArray &body) { return parseObject(body, path); });
}

Reply<QJsonArray> *QbtClient::torrentsFiles(const QString &hash)
{
    RequestSpec spec;
    spec.path = QStringLiteral("torrents/files");
    addItem(spec.query, QStringLiteral("hash"), hash);
    const QString path = spec.path;
    return submit<QJsonArray>(std::move(spec),
                              [path](const QByteArray &body) { return parseArray(body, path); });
}

Reply<QJsonArray> *QbtClient::torrentsTrackers(const QString &hash)
{
    RequestSpec spec;
    spec.path = QStringLiteral("torrents/trackers");
    addItem(spec.query, QStringLiteral("hash"), hash);
    const QString path = spec.path;
    return submit<QJsonArray>(std::move(spec),
                              [path](const QByteArray &body) { return parseArray(body, path); });
}

Reply<QJsonArray> *QbtClient::torrentsPieceStates(const QString &hash)
{
    RequestSpec spec;
    spec.path = QStringLiteral("torrents/pieceStates");
    addItem(spec.query, QStringLiteral("hash"), hash);
    const QString path = spec.path;
    return submit<QJsonArray>(std::move(spec),
                              [path](const QByteArray &body) { return parseArray(body, path); });
}

Reply<QJsonArray> *QbtClient::torrentsWebSeeds(const QString &hash)
{
    RequestSpec spec;
    spec.path = QStringLiteral("torrents/webseeds");
    addItem(spec.query, QStringLiteral("hash"), hash);
    const QString path = spec.path;
    return submit<QJsonArray>(std::move(spec),
                              [path](const QByteArray &body) { return parseArray(body, path); });
}

Reply<QJsonArray> *QbtClient::logMainProblems(int lastKnownId)
{
    RequestSpec spec;
    spec.path = QStringLiteral("log/main");
    addItem(spec.query, QStringLiteral("normal"), QStringLiteral("false"));
    addItem(spec.query, QStringLiteral("info"), QStringLiteral("false"));
    addItem(spec.query, QStringLiteral("warning"), QStringLiteral("true"));
    addItem(spec.query, QStringLiteral("critical"), QStringLiteral("true"));
    addItem(spec.query, QStringLiteral("last_known_id"), QString::number(lastKnownId));
    const QString path = spec.path;
    return submit<QJsonArray>(std::move(spec),
                              [path](const QByteArray &body) { return parseArray(body, path); });
}

Reply<QJsonArray> *QbtClient::logMain(int lastKnownId)
{
    RequestSpec spec;
    spec.path = QStringLiteral("log/main");
    for (const char *level : {"normal", "info", "warning", "critical"})
        addItem(spec.query, QString::fromLatin1(level), QStringLiteral("true"));
    addItem(spec.query, QStringLiteral("last_known_id"), QString::number(lastKnownId));
    const QString path = spec.path;
    return submit<QJsonArray>(std::move(spec),
                              [path](const QByteArray &body) { return parseArray(body, path); });
}

Reply<QJsonObject> *QbtClient::torrentsPeers(const QString &hash, int rid)
{
    RequestSpec spec;
    spec.path = QStringLiteral("sync/torrentPeers");
    addItem(spec.query, QStringLiteral("hash"), hash);
    addItem(spec.query, QStringLiteral("rid"), QString::number(rid));
    const QString path = spec.path;
    return submit<QJsonObject>(std::move(spec),
                               [path](const QByteArray &body) { return parseObject(body, path); });
}

Reply<QJsonObject> *QbtClient::torrentsCategories()
{
    RequestSpec spec;
    spec.path = QStringLiteral("torrents/categories");
    const QString path = spec.path;
    return submit<QJsonObject>(std::move(spec),
                               [path](const QByteArray &body) { return parseObject(body, path); });
}

Reply<QJsonArray> *QbtClient::torrentsTags()
{
    RequestSpec spec;
    spec.path = QStringLiteral("torrents/tags");
    const QString path = spec.path;
    return submit<QJsonArray>(std::move(spec),
                              [path](const QByteArray &body) { return parseArray(body, path); });
}

Reply<QJsonObject> *QbtClient::transferInfo()
{
    RequestSpec spec;
    spec.path = QStringLiteral("transfer/info");
    const QString path = spec.path;
    return submit<QJsonObject>(std::move(spec),
                               [path](const QByteArray &body) { return parseObject(body, path); });
}

Reply<bool> *QbtClient::transferSpeedLimitsMode()
{
    RequestSpec spec;
    spec.path = QStringLiteral("transfer/speedLimitsMode");
    const QString path = spec.path;
    return submit<bool>(std::move(spec), [path](const QByteArray &body) -> Result<bool> {
        const QByteArray trimmed = body.trimmed();
        if (trimmed == QByteArrayLiteral("0"))
            return false;
        if (trimmed == QByteArrayLiteral("1"))
            return true;
        return ApiError(
            ApiError::Kind::Parse,
            QStringLiteral("%1: expected 0 or 1, got \"%2\"").arg(path, firstLine(body)));
    });
}

Reply<QByteArray> *QbtClient::transferToggleSpeedLimitsMode()
{
    return post(QStringLiteral("transfer/toggleSpeedLimitsMode"));
}

Reply<QByteArray> *QbtClient::transferSetSpeedLimitsMode(bool on)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("mode"), on ? QStringLiteral("1") : QStringLiteral("0"));
    return post(QStringLiteral("transfer/setSpeedLimitsMode"), form);
}

Reply<bool> *QbtClient::login()
{
    RequestSpec spec;
    spec.verb = QStringLiteral("POST");
    spec.path = QStringLiteral("auth/login");
    addItem(spec.form, QStringLiteral("username"), m_username);
    addItem(spec.form, QStringLiteral("password"), m_password);
    spec.retryOnTransient = false;
    spec.isLogin = true;
    return submit<bool>(std::move(spec), [](const QByteArray &) { return Result<bool>(true); });
}

Reply<ServerInfo> *QbtClient::probe()
{
    auto *reply = new Reply<ServerInfo>(this);
    QPointer<Reply<ServerInfo>> guard(reply);
    auto info = std::make_shared<ServerInfo>();
    auto pending = std::make_shared<int>(2);
    auto failed = std::make_shared<bool>(false);

    auto step = [this, info, pending, failed, guard](const ApiError &error) {
        if (*failed)
            return;
        if (error.isError()) {
            *failed = true;
            if (!guard.isNull())
                guard->complete(Result<ServerInfo>(error));
            return;
        }
        if (--(*pending) > 0)
            return;
        m_serverVersion = versionNumber(info->version);
        Q_EMIT serverInfoChanged(info->version, info->apiVersion);
        if (!guard.isNull())
            guard->complete(Result<ServerInfo>(*info));
    };

    QPointer<ReplyBase> versionReply =
        appVersion()->then(this, [info, step](const Result<QString> &result) {
            if (result.isValid())
                info->version = result.value();
            step(result.error());
        });
    QPointer<ReplyBase> apiReply =
        webApiVersion()->then(this, [info, step](const Result<QString> &result) {
            if (result.isValid())
                info->apiVersion = result.value();
            step(result.error());
        });
    // abort() on the probe drops both halves; the first Cancelled finishes the probe.
    connect(reply, &ReplyBase::abortRequested, this, [versionReply, apiReply]() {
        if (!versionReply.isNull())
            versionReply->abort();
        if (!apiReply.isNull())
            apiReply->abort();
    });
    return reply;
}

// --- torrent actions (T2.5) ---------------------------------------------------------------

namespace {

QUrlQuery hashesForm(const QStringList &hashes)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("hashes"), hashes.join(QLatin1Char('|')));
    return form;
}

} // namespace

Reply<QByteArray> *QbtClient::torrentsStart(const QStringList &hashes)
{
    return post(QStringLiteral("torrents/start"), hashesForm(hashes));
}

Reply<QByteArray> *QbtClient::torrentsStop(const QStringList &hashes)
{
    return post(QStringLiteral("torrents/stop"), hashesForm(hashes));
}

Reply<QByteArray> *QbtClient::torrentsSetForceStart(const QStringList &hashes, bool value)
{
    QUrlQuery form = hashesForm(hashes);
    addBoolItem(form, QStringLiteral("value"), value);
    return post(QStringLiteral("torrents/setForceStart"), form);
}

Reply<QByteArray> *QbtClient::torrentsRecheck(const QStringList &hashes)
{
    return post(QStringLiteral("torrents/recheck"), hashesForm(hashes));
}

Reply<QByteArray> *QbtClient::torrentsReannounce(const QStringList &hashes)
{
    return post(QStringLiteral("torrents/reannounce"), hashesForm(hashes));
}

Reply<QByteArray> *QbtClient::torrentsRemoveTrackers(const QString &hash, const QStringList &urls)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("hash"), hash);
    // 5.0.3 and older take each URL as it is, and a miss is no error. Their Web API version is
    // 5.0.4's (2.11.2), so app/version tells.
    const bool asIs = !m_serverVersion.isNull() && m_serverVersion < QVersionNumber(5, 0, 4);
    addItem(form, QStringLiteral("urls"), asIs ? urls.join(QLatin1Char('|')) : decodedAgain(urls));
    return post(QStringLiteral("torrents/removeTrackers"), form);
}

Reply<QByteArray> *QbtClient::torrentsAddTrackers(const QString &hash, const QStringList &urls)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("hash"), hash);
    addItem(form, QStringLiteral("urls"), urls.join(QLatin1Char('\n')));
    return post(QStringLiteral("torrents/addTrackers"), form);
}

Reply<QByteArray> *QbtClient::torrentsAddWebSeeds(const QString &hash, const QStringList &urls)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("hash"), hash);
    addItem(form, QStringLiteral("urls"), decodedAgain(webSeedUrls(urls)));
    return post(QStringLiteral("torrents/addWebSeeds"), form);
}

Reply<QByteArray> *
QbtClient::torrentsEditWebSeed(const QString &hash, const QString &origUrl, const QString &newUrl)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("hash"), hash);
    addItem(form, QStringLiteral("origUrl"), decodedAgain(webSeedUrl(origUrl)));
    addItem(form, QStringLiteral("newUrl"), decodedAgain(webSeedUrl(newUrl)));
    return post(QStringLiteral("torrents/editWebSeed"), form);
}

Reply<QByteArray> *QbtClient::torrentsRemoveWebSeeds(const QString &hash, const QStringList &urls)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("hash"), hash);
    addItem(form, QStringLiteral("urls"), decodedAgain(webSeedUrls(urls)));
    return post(QStringLiteral("torrents/removeWebSeeds"), form);
}

Reply<QByteArray> *QbtClient::torrentsAddPeers(const QStringList &hashes, const QStringList &peers)
{
    QUrlQuery form = hashesForm(hashes);
    addItem(form, QStringLiteral("peers"), peers.join(QLatin1Char('|')));
    return post(QStringLiteral("torrents/addPeers"), form);
}

Reply<QByteArray> *QbtClient::transferBanPeers(const QStringList &peers)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("peers"), peers.join(QLatin1Char('|')));
    return post(QStringLiteral("transfer/banPeers"), form);
}

Reply<QByteArray> *QbtClient::torrentsSetCategory(const QStringList &hashes,
                                                  const QString &category)
{
    QUrlQuery form = hashesForm(hashes);
    addItem(form, QStringLiteral("category"), category);
    return post(QStringLiteral("torrents/setCategory"), form);
}

Reply<QByteArray> *QbtClient::torrentsCreateCategory(const QString &name, const QString &savePath)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("category"), name);
    addItem(form, QStringLiteral("savePath"), savePath);
    return post(QStringLiteral("torrents/createCategory"), form);
}

Reply<QByteArray> *QbtClient::torrentsEditCategory(const QString &name, const QString &savePath)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("category"), name);
    addItem(form, QStringLiteral("savePath"), savePath);
    return post(QStringLiteral("torrents/editCategory"), form);
}

Reply<QByteArray> *QbtClient::torrentsRemoveCategories(const QStringList &names)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("categories"), names.join(QLatin1Char('\n')));
    return post(QStringLiteral("torrents/removeCategories"), form);
}

Reply<QByteArray> *QbtClient::torrentsAddTags(const QStringList &hashes, const QStringList &tags)
{
    QUrlQuery form = hashesForm(hashes);
    addItem(form, QStringLiteral("tags"), tags.join(QLatin1Char(',')));
    return post(QStringLiteral("torrents/addTags"), form);
}

Reply<QByteArray> *QbtClient::torrentsRemoveTags(const QStringList &hashes, const QStringList &tags)
{
    QUrlQuery form = hashesForm(hashes);
    addItem(form, QStringLiteral("tags"), tags.join(QLatin1Char(',')));
    return post(QStringLiteral("torrents/removeTags"), form);
}

Reply<QByteArray> *QbtClient::torrentsCreateTags(const QStringList &tags)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("tags"), tags.join(QLatin1Char(',')));
    return post(QStringLiteral("torrents/createTags"), form);
}

Reply<QByteArray> *QbtClient::torrentsDeleteTags(const QStringList &tags)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("tags"), tags.join(QLatin1Char(',')));
    return post(QStringLiteral("torrents/deleteTags"), form);
}

Reply<QByteArray> *QbtClient::torrentsSetLocation(const QStringList &hashes,
                                                  const QString &location)
{
    QUrlQuery form = hashesForm(hashes);
    addItem(form, QStringLiteral("location"), location);
    RequestSpec spec;
    spec.verb = QStringLiteral("POST");
    spec.path = QStringLiteral("torrents/setLocation");
    spec.form = form;
    spec.retryOnTransient = false;
    spec.forbiddenMayNameRequest = true;
    return submit<QByteArray>(std::move(spec),
                              [](const QByteArray &body) { return Result<QByteArray>(body); });
}

Reply<QByteArray> *QbtClient::torrentsSetDownloadLimit(const QStringList &hashes,
                                                       qint64 bytesPerSec)
{
    QUrlQuery form = hashesForm(hashes);
    addItem(form, QStringLiteral("limit"), QString::number(bytesPerSec));
    return post(QStringLiteral("torrents/setDownloadLimit"), form);
}

Reply<QByteArray> *QbtClient::torrentsSetUploadLimit(const QStringList &hashes, qint64 bytesPerSec)
{
    QUrlQuery form = hashesForm(hashes);
    addItem(form, QStringLiteral("limit"), QString::number(bytesPerSec));
    return post(QStringLiteral("torrents/setUploadLimit"), form);
}

QString QbtClient::shareLimitActionName(ShareLimitAction action)
{
    switch (action) {
    case ShareLimitAction::Default:
        return QStringLiteral("Default");
    case ShareLimitAction::Stop:
        return QStringLiteral("Stop");
    case ShareLimitAction::Remove:
        return QStringLiteral("Remove");
    case ShareLimitAction::RemoveWithContent:
        return QStringLiteral("RemoveWithContent");
    case ShareLimitAction::EnableSuperSeeding:
        return QStringLiteral("EnableSuperSeeding");
    }
    return QStringLiteral("Default");
}

QbtClient::ShareLimitAction QbtClient::shareLimitActionFromName(QStringView name)
{
    static const ShareLimitAction all[] = {
        ShareLimitAction::Stop,
        ShareLimitAction::Remove,
        ShareLimitAction::RemoveWithContent,
        ShareLimitAction::EnableSuperSeeding,
    };
    for (ShareLimitAction action : all) {
        if (name == shareLimitActionName(action))
            return action;
    }
    return ShareLimitAction::Default;
}

Reply<QByteArray> *
QbtClient::torrentsSetShareLimits(const QStringList &hashes,
                                  double ratioLimit,
                                  qint64 seedingTimeLimit,
                                  qint64 inactiveSeedingTimeLimit,
                                  std::optional<ShareLimitAction> shareLimitAction)
{
    QUrlQuery form = hashesForm(hashes);
    addItem(form, QStringLiteral("ratioLimit"), ratioText(ratioLimit));
    addItem(form, QStringLiteral("seedingTimeLimit"), QString::number(seedingTimeLimit));
    addItem(form,
            QStringLiteral("inactiveSeedingTimeLimit"),
            QString::number(inactiveSeedingTimeLimit));
    if (shareLimitAction) {
        addItem(form, QStringLiteral("shareLimitAction"), shareLimitActionName(*shareLimitAction));
        // Web API 2.15.3 made the mode required, so qBittorrent 5.3 (2.16.2) answers 400
        // without it; 5.2 (2.15.1) takes it and ignores it. Default leaves the torrent on the
        // global rule, as before the field.
        addItem(form, QStringLiteral("shareLimitsMode"), QStringLiteral("Default"));
    }
    return post(QStringLiteral("torrents/setShareLimits"), form);
}

Reply<QByteArray> *QbtClient::torrentsRename(const QString &hash, const QString &name)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("hash"), hash);
    addItem(form, QStringLiteral("name"), name);
    return post(QStringLiteral("torrents/rename"), form);
}

Reply<QByteArray> *QbtClient::tellTaken(Reply<QByteArray> *reply,
                                        const QString &hash,
                                        const QString &from,
                                        const QString &to)
{
    // Before whoever asked hears the answer and sends the next request.
    reply->then(this, [this, hash, from, to](const Result<QByteArray> &answer) {
        if (!answer.isError())
            Q_EMIT renameTaken(hash, from, to);
    });
    return reply;
}

Reply<QByteArray> *
QbtClient::torrentsRenameFile(const QString &hash, const QString &oldPath, const QString &newPath)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("hash"), hash);
    addItem(form, QStringLiteral("oldPath"), oldPath);
    addItem(form, QStringLiteral("newPath"), newPath);
    return tellTaken(post(QStringLiteral("torrents/renameFile"), form), hash, oldPath, newPath);
}

Reply<QByteArray> *
QbtClient::torrentsRenameFolder(const QString &hash, const QString &oldPath, const QString &newPath)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("hash"), hash);
    addItem(form, QStringLiteral("oldPath"), oldPath);
    addItem(form, QStringLiteral("newPath"), newPath);
    return tellTaken(post(QStringLiteral("torrents/renameFolder"), form), hash, oldPath, newPath);
}

Reply<QByteArray> *QbtClient::torrentsIncreasePrio(const QStringList &hashes)
{
    return post(QStringLiteral("torrents/increasePrio"), hashesForm(hashes));
}

Reply<QByteArray> *QbtClient::torrentsDecreasePrio(const QStringList &hashes)
{
    return post(QStringLiteral("torrents/decreasePrio"), hashesForm(hashes));
}

Reply<QByteArray> *QbtClient::torrentsTopPrio(const QStringList &hashes)
{
    return post(QStringLiteral("torrents/topPrio"), hashesForm(hashes));
}

Reply<QByteArray> *QbtClient::torrentsBottomPrio(const QStringList &hashes)
{
    return post(QStringLiteral("torrents/bottomPrio"), hashesForm(hashes));
}

Reply<QByteArray> *
QbtClient::torrentsSetFilePrio(const QString &hash, const QList<int> &fileIds, int priority)
{
    QStringList ids;
    ids.reserve(fileIds.size());
    for (int id : fileIds)
        ids.append(QString::number(id));

    QUrlQuery form;
    addItem(form, QStringLiteral("hash"), hash);
    addItem(form, QStringLiteral("id"), ids.join(QLatin1Char('|')));
    addItem(form, QStringLiteral("priority"), QString::number(priority));
    return post(QStringLiteral("torrents/filePrio"), form);
}

Reply<QByteArray> *QbtClient::torrentsToggleSequentialDownload(const QStringList &hashes)
{
    return post(QStringLiteral("torrents/toggleSequentialDownload"), hashesForm(hashes));
}

Reply<QByteArray> *QbtClient::torrentsToggleFirstLastPiecePrio(const QStringList &hashes)
{
    return post(QStringLiteral("torrents/toggleFirstLastPiecePrio"), hashesForm(hashes));
}

Reply<QByteArray> *QbtClient::torrentsSetAutoManagement(const QStringList &hashes, bool enable)
{
    QUrlQuery form = hashesForm(hashes);
    addBoolItem(form, QStringLiteral("enable"), enable);
    return post(QStringLiteral("torrents/setAutoManagement"), form);
}

Reply<QByteArray> *QbtClient::torrentsSetSuperSeeding(const QStringList &hashes, bool value)
{
    QUrlQuery form = hashesForm(hashes);
    addBoolItem(form, QStringLiteral("value"), value);
    return post(QStringLiteral("torrents/setSuperSeeding"), form);
}

Reply<QByteArray> *QbtClient::torrentsDelete(const QStringList &hashes, bool deleteFiles)
{
    QUrlQuery form = hashesForm(hashes);
    addBoolItem(form, QStringLiteral("deleteFiles"), deleteFiles);
    return post(QStringLiteral("torrents/delete"), form);
}

bool QbtClient::supportsSeedMode(const QString &apiVersion)
{
    const QVersionNumber version = QVersionNumber::fromString(apiVersion);
    return !version.isNull() && version >= QVersionNumber(2, 16, 0);
}

Reply<QbtClient::FetchedMetadata> *QbtClient::torrentsFetchMetadata(const QString &source,
                                                                    const QString &downloader)
{
    RequestSpec spec;
    spec.verb = QStringLiteral("POST");
    spec.path = QStringLiteral("torrents/fetchMetadata");
    // 5.2.0 to 5.3.0 decode it once more: a magnet's tracker then lost what follows its first '&',
    // and the add used that one. 5.3.1 has 5.3.0's Web API version, so app/version tells.
    const bool again =
        m_serverVersion >= QVersionNumber(5, 2, 0) && m_serverVersion < QVersionNumber(5, 3, 1);
    addItem(spec.form, QStringLiteral("source"), again ? decodedAgain(source) : source);
    if (!downloader.isEmpty())
        addItem(spec.form, QStringLiteral("downloader"), downloader);
    // Asking again is how this call is used, so a lost answer is simply the next poll's job.
    spec.retryOnTransient = false;
    return submit<FetchedMetadata>(
        std::move(spec), [](const QByteArray &body, int status) -> Result<FetchedMetadata> {
            // 202 carries the hashes (or `{}` for a link still downloading); 200 the metadata.
            FetchedMetadata fetched;
            fetched.ready = status == 200;
            if (!body.trimmed().isEmpty()) {
                ApiError error;
                const QJsonDocument document =
                    parseJson(body, QStringLiteral("torrents/fetchMetadata"), &error);
                if (error.isError())
                    return error;
                if (!document.isObject())
                    return ApiError(ApiError::Kind::Parse,
                                    QStringLiteral("torrents/fetchMetadata: not an object"));
                fetched.body = document.object();
            }
            if (fetched.ready && !fetched.body.value(QStringLiteral("info")).isObject())
                return ApiError(ApiError::Kind::Parse,
                                QStringLiteral("torrents/fetchMetadata: 200 without info"));
            return fetched;
        });
}

Reply<QByteArray> *QbtClient::torrentsAddUrls(const QStringList &urls, const AddOptions &options)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("urls"), urls.join(QLatin1Char('\n')));
    applyAddOptions(form, options);
    return post(QStringLiteral("torrents/add"), form);
}

Reply<QByteArray> *QbtClient::torrentsAddFile(const QString &fileName,
                                              const QByteArray &bytes,
                                              const AddOptions &options)
{
    return torrentsAddMany({AddFile{fileName, bytes}}, {}, options);
}

Reply<QByteArray> *QbtClient::torrentsAddMany(const QList<AddFile> &files,
                                              const QStringList &urls,
                                              const AddOptions &options)
{
    QUrlQuery optionsForm;
    applyAddOptions(optionsForm, options);
    const QList<QPair<QString, QString>> items = optionsForm.queryItems(QUrl::FullyDecoded);
    QList<AddFile> uploads;
    uploads.reserve(files.size());
    // #380: of two uploads under one name qBittorrent keeps the last, and counts no failure.
    QSet<QString> names;
    for (const AddFile &file : files) {
        const QString safe = safeUploadName(file.fileName);
        QString name = safe;
        for (int n = 2; names.contains(name); ++n)
            name = QStringLiteral("%1-%2").arg(n).arg(safe);
        names.insert(name);
        uploads.append(AddFile{name, file.bytes});
    }
    const QString links = urls.join(QLatin1Char('\n'));

    // Built again for every attempt (see postMultipart), from values captured by copy.
    auto build = [uploads, links, items]() {
        auto *multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);

        for (const AddFile &upload : uploads) {
            QHttpPart filePart;
            filePart.setHeader(QNetworkRequest::ContentTypeHeader,
                               QStringLiteral("application/x-bittorrent"));
            filePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                               QStringLiteral("form-data; name=\"torrents\"; filename=\"%1\"")
                                   .arg(upload.fileName));
            filePart.setBody(upload.bytes);
            multiPart->append(filePart);
        }

        if (!links.isEmpty()) {
            QHttpPart part;
            part.setHeader(QNetworkRequest::ContentDispositionHeader,
                           QStringLiteral("form-data; name=\"urls\""));
            part.setBody(links.toUtf8());
            multiPart->append(part);
        }

        for (const auto &[key, value] : items) {
            QHttpPart part;
            part.setHeader(QNetworkRequest::ContentDispositionHeader,
                           QStringLiteral("form-data; name=\"%1\"").arg(key));
            part.setBody(value.toUtf8());
            multiPart->append(part);
        }
        return multiPart;
    };

    return postMultipart(QStringLiteral("torrents/add"), std::move(build));
}

Reply<QByteArray> *QbtClient::transferSetDownloadLimit(qint64 bytesPerSec)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("limit"), QString::number(bytesPerSec));
    return post(QStringLiteral("transfer/setDownloadLimit"), form);
}

Reply<QByteArray> *QbtClient::transferSetUploadLimit(qint64 bytesPerSec)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("limit"), QString::number(bytesPerSec));
    return post(QStringLiteral("transfer/setUploadLimit"), form);
}

Reply<int> *
QbtClient::searchStart(const QString &pattern, const QString &category, const QStringList &plugins)
{
    RequestSpec spec;
    spec.verb = QStringLiteral("POST");
    spec.path = QStringLiteral("search/start");
    addItem(spec.form, QStringLiteral("pattern"), pattern);
    addItem(spec.form, QStringLiteral("category"), category);
    addItem(spec.form, QStringLiteral("plugins"), plugins.join(QLatin1Char('|')));
    spec.retryOnTransient = false;
    spec.errorKeepsBody = true;
    const QString path = spec.path;
    return submit<int>(std::move(spec), [path](const QByteArray &body) -> Result<int> {
        Result<QJsonObject> object = parseObject(body, path);
        if (object.isError())
            return object.error();
        const QJsonValue id = object.value().value(QStringLiteral("id"));
        if (!id.isDouble())
            return ApiError(ApiError::Kind::Parse, QStringLiteral("%1: no id").arg(path));
        return id.toInt();
    });
}

Reply<QJsonArray> *QbtClient::searchStatus(int id)
{
    RequestSpec spec;
    spec.path = QStringLiteral("search/status");
    if (id >= 0)
        addItem(spec.query, QStringLiteral("id"), QString::number(id));
    const QString path = spec.path;
    return submit<QJsonArray>(std::move(spec),
                              [path](const QByteArray &body) { return parseArray(body, path); });
}

Reply<QJsonObject> *QbtClient::searchResults(int id, int limit, int offset)
{
    RequestSpec spec;
    spec.path = QStringLiteral("search/results");
    addItem(spec.query, QStringLiteral("id"), QString::number(id));
    if (limit > 0)
        addItem(spec.query, QStringLiteral("limit"), QString::number(limit));
    if (offset > 0)
        addItem(spec.query, QStringLiteral("offset"), QString::number(offset));
    const QString path = spec.path;
    return submit<QJsonObject>(std::move(spec),
                               [path](const QByteArray &body) { return parseObject(body, path); });
}

Reply<QString> *QbtClient::torrentCreatorAddTask(const CreateTask &task)
{
    RequestSpec spec;
    spec.verb = QStringLiteral("POST");
    spec.path = QStringLiteral("torrentcreator/addTask");
    const auto flag = [](bool on) { return on ? QStringLiteral("true") : QStringLiteral("false"); };
    addItem(spec.form, QStringLiteral("sourcePath"), task.sourcePath);
    addItem(spec.form, QStringLiteral("format"), task.format);
    addItem(spec.form, QStringLiteral("pieceSize"), QString::number(task.pieceSize));
    addItem(spec.form, QStringLiteral("private"), flag(task.isPrivate));
    addItem(spec.form, QStringLiteral("ignoreDotfiles"), flag(task.ignoreDotfiles));
    addItem(spec.form, QStringLiteral("startSeeding"), flag(false));
    const QString tiers = QStringLiteral("||");
    if (!m_serverVersion.isNull() && m_serverVersion < QVersionNumber(5, 2, 0)) {
        addItem(spec.form, QStringLiteral("trackers"), task.trackers.join(tiers));
        addItem(spec.form, QStringLiteral("urlSeeds"), task.urlSeeds.join(QLatin1Char('|')));
    } else {
        // From 5.2.0 on the creator decodes each URL again, and writes it so in the .torrent.
        addItem(spec.form, QStringLiteral("trackers"), decodedAgain(task.trackers, tiers));
        addItem(spec.form, QStringLiteral("urlSeeds"), decodedAgain(task.urlSeeds));
    }
    addItem(spec.form, QStringLiteral("source"), task.source);
    addItem(spec.form, QStringLiteral("comment"), task.comment);
    spec.retryOnTransient = false;
    const QString path = spec.path;
    return submit<QString>(std::move(spec), [path](const QByteArray &body) -> Result<QString> {
        Result<QJsonObject> object = parseObject(body, path);
        if (object.isError())
            return object.error();
        const QString id = object.value().value(QStringLiteral("taskID")).toString();
        if (id.isEmpty())
            return ApiError(ApiError::Kind::Parse, QStringLiteral("%1: no taskID").arg(path));
        return id;
    });
}

Reply<QJsonObject> *QbtClient::torrentCreatorStatus(const QString &taskId)
{
    RequestSpec spec;
    spec.path = QStringLiteral("torrentcreator/status");
    addItem(spec.query, QStringLiteral("taskID"), taskId);
    const QString path = spec.path;
    return submit<QJsonObject>(
        std::move(spec), [path](const QByteArray &body) -> Result<QJsonObject> {
            Result<QJsonArray> array = parseArray(body, path);
            if (array.isError())
                return array.error();
            if (array.value().isEmpty() || !array.value().at(0).isObject())
                return ApiError(ApiError::Kind::Parse, QStringLiteral("%1: no task").arg(path));
            return array.value().at(0).toObject();
        });
}

Reply<QByteArray> *QbtClient::torrentCreatorTorrentFile(const QString &taskId)
{
    RequestSpec spec;
    spec.path = QStringLiteral("torrentcreator/torrentFile");
    addItem(spec.query, QStringLiteral("taskID"), taskId);
    // 409's words: "Torrent creation is still unfinished." or "Torrent creation failed.".
    spec.errorKeepsBody = true;
    return submit<QByteArray>(std::move(spec),
                              [](const QByteArray &body) { return Result<QByteArray>(body); });
}

Reply<QByteArray> *QbtClient::torrentCreatorDeleteTask(const QString &taskId)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("taskID"), taskId);
    return post(QStringLiteral("torrentcreator/deleteTask"), form);
}

bool QbtClient::supportsTorrentCreator(const QString &apiVersion)
{
    const QVersionNumber version = QVersionNumber::fromString(apiVersion);
    return !version.isNull() && version >= QVersionNumber(2, 10, 4);
}

Reply<QByteArray> *QbtClient::searchStop(int id)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("id"), QString::number(id));
    return post(QStringLiteral("search/stop"), form);
}

Reply<QByteArray> *QbtClient::searchDelete(int id)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("id"), QString::number(id));
    return post(QStringLiteral("search/delete"), form);
}

Reply<QJsonArray> *QbtClient::searchPlugins()
{
    RequestSpec spec;
    spec.path = QStringLiteral("search/plugins");
    const QString path = spec.path;
    return submit<QJsonArray>(std::move(spec),
                              [path](const QByteArray &body) { return parseArray(body, path); });
}

Reply<QByteArray> *QbtClient::searchInstallPlugin(const QStringList &sources)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("sources"), sources.join(QLatin1Char('|')));
    return post(QStringLiteral("search/installPlugin"), form);
}

Reply<QByteArray> *QbtClient::searchUninstallPlugin(const QStringList &names)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("names"), names.join(QLatin1Char('|')));
    return post(QStringLiteral("search/uninstallPlugin"), form);
}

Reply<QByteArray> *QbtClient::searchEnablePlugin(const QStringList &names, bool enable)
{
    QUrlQuery form;
    addItem(form, QStringLiteral("names"), names.join(QLatin1Char('|')));
    addBoolItem(form, QStringLiteral("enable"), enable);
    return post(QStringLiteral("search/enablePlugin"), form);
}

Reply<QByteArray> *QbtClient::searchUpdatePlugins()
{
    return post(QStringLiteral("search/updatePlugins"), QUrlQuery());
}

Reply<QByteArray> *QbtClient::postMultipart(const QString &path,
                                            std::function<QHttpMultiPart *()> buildMultiPart)
{
    RequestSpec spec;
    spec.verb = QStringLiteral("POST");
    spec.path = path;
    spec.retryOnTransient = false;
    spec.buildMultiPart = std::move(buildMultiPart);
    return submit<QByteArray>(std::move(spec),
                              [](const QByteArray &body) { return Result<QByteArray>(body); });
}

} // namespace omaseed::core
