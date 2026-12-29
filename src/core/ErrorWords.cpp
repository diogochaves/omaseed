#include "core/ErrorWords.hpp"

#include "core/Format.hpp"

#include <QCoreApplication>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace omaseed::core {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("ErrorWords", text);
}

/// The name a headline gives the server: its name, else its address, else "the server".
QString serverName(const ErrorWords::Subject &subject)
{
    if (!subject.server.isEmpty())
        return subject.server;
    if (!subject.address.isEmpty())
        return subject.address;
    return tr("the server");
}

QString torrentName(const ErrorWords::Subject &subject)
{
    return subject.torrent.isEmpty() ? tr("the torrent") : subject.torrent;
}

QString addressOf(const ErrorWords::Subject &subject)
{
    return subject.address.isEmpty() ? tr("its address") : subject.address;
}

/// The text after the request: "Connection refused" of "GET sync/maindata: Connection refused".
QString reasonOf(const ApiError &error)
{
    const QString message = error.message();
    const QString request = ErrorWords::request(error);
    QString reason = message;
    if (!request.isEmpty() && message.startsWith(request)) {
        reason = message.mid(request.size());
        if (reason.startsWith(QLatin1String(": ")))
            reason = reason.mid(2);
        else if (reason.startsWith(QLatin1Char(':')))
            reason = reason.mid(1).trimmed();
    }
    return reason.trimmed();
}

/// qBittorrent's (or Qt's) own words, without Qt's "Error transferring URL - " in front.
QString ownText(const ApiError &error)
{
    QString reason = reasonOf(error);
    static const QRegularExpression transferring(QStringLiteral("^Error transferring \\S+ - "));
    reason.remove(transferring);
    return reason;
}

bool hostNotFound(const ApiError &error)
{
    static const QRegularExpression notFound(QStringLiteral("\\bhost\\b.*\\bnot found\\b"),
                                             QRegularExpression::CaseInsensitiveOption);
    return notFound.match(error.message()).hasMatch();
}

/// "no reply within 8000 ms" → 8; -1 when the message has no figure.
int timeoutSeconds(const ApiError &error)
{
    static const QRegularExpression within(QStringLiteral("within (\\d+) ms"));
    const QRegularExpressionMatch match = within.match(error.message());
    if (!match.hasMatch())
        return -1;
    return int(std::lround(match.captured(1).toDouble() / 1000.0));
}

QString joined(const QString &first, const QString &second)
{
    if (first.isEmpty())
        return second;
    if (second.isEmpty())
        return first;
    return first + QLatin1Char(' ') + second;
}

bool isStatus(const ApiError &error, int status)
{
    return error.httpStatus() == status;
}

/// A 403 from setLocation that is about the folder (qBittorrent's "Cannot write to
/// directory"), not the bare "Forbidden" of a session it doesn't know, nor a sign-in omaseed
/// held back (QbtClient keeps the body's text for setLocation's 403).
bool isFolderRefusal(const ApiError &error)
{
    if (error.kind() != ApiError::Kind::Forbidden)
        return false;
    const QString own = ownText(error);
    return !own.isEmpty() && !own.contains(QLatin1String("Forbidden"), Qt::CaseInsensitive) &&
           !own.contains(QLatin1String("sign-in"));
}

QString cantWrite(const QString &folder, const QString &engine = QStringLiteral("qBittorrent"))
{
    return folder.isEmpty() ? tr("%1 can't write to that folder").arg(engine)
                            : tr("%1 can't write to %2").arg(engine, folder);
}

QString engineOr(const QString &engine)
{
    return engine.isEmpty() ? QStringLiteral("qBittorrent") : engine;
}

} // namespace

QString ErrorWords::Text::sentence() const
{
    if (line.isEmpty())
        return headline;
    // The line's first sentence, run on after the headline: "…wasn't moved: qBittorrent can't
    // create or write /proc/omaseed".
    QString first = line;
    const qsizetype stop = first.indexOf(QStringLiteral(". "));
    if (stop >= 0)
        first = first.left(stop);
    if (first.endsWith(QLatin1Char('.')))
        first.chop(1);
    // "Nothing is listening" reads on as "nothing is listening"; "API", "ADDRESS" or a name
    // keep their capitals.
    if (first.size() > 1 && first.at(0).isUpper() && first.at(1).isLower())
        first.replace(0, 1, first.at(0).toLower());
    return QStringLiteral("%1: %2").arg(headline, first);
}

QVariantMap ErrorWords::Text::toMap() const
{
    return {
        {QStringLiteral("headline"), headline},
        {QStringLiteral("line"), line},
        {QStringLiteral("details"), details},
        {QStringLiteral("kind"), kind},
        {QStringLiteral("sentence"), sentence()},
    };
}

bool ErrorWords::isRefusedSignIn(const ApiError &error, AuthMode mode)
{
    if (error.kind() == ApiError::Kind::Unauthorized)
        return true;
    // qBittorrent 5.2 answers a bad Bearer key with 403, and a server that wants a login
    // answers 403 to a request with none; to a cookie login, 403 is a ban.
    return error.kind() == ApiError::Kind::Forbidden && mode != AuthMode::Cookie;
}

QString ErrorWords::retryLine(int seconds)
{
    if (seconds < 0)
        return {};
    if (seconds == 0)
        return tr("omaseed tries again now.");
    return tr("omaseed tries again in %1 s.").arg(seconds);
}

QString ErrorWords::waitingLine(int seconds)
{
    return tr("waiting · %1 s").arg(std::max(0, seconds));
}

QString ErrorWords::waitingLine(int seconds, const QString &folder, int busyPercent)
{
    if (folder.isEmpty())
        return waitingLine(seconds);
    return tr("%1 · %2 %3 % busy").arg(waitingLine(seconds), folder).arg(busyPercent);
}

QString ErrorWords::request(const ApiError &error)
{
    // "GET sync/maindata: …", "POST torrents/setLocation: …", "auth/login: …"; and the RPC methods
    // of Transmission ("torrent_add: …", a batch's joined by "+") and Deluge
    // ("core.add_torrent_file: …", a plugin's "label.set_torrent: …") (#405).
    static const QRegularExpression verbPath(
        QStringLiteral("^((?:GET|POST|PUT|DELETE) [A-Za-z0-9_/.-]+|auth/login"
                       "|(?:torrent|session|queue|group|free|port|blocklist)_[a-z_+]+(?=: )"
                       "|(?:auth|core|daemon|label|web)\\.[a-z_]+(?=: ))"));
    const QRegularExpressionMatch match = verbPath.match(error.message());
    return match.hasMatch() ? match.captured(1) : QString();
}

QString ErrorWords::details(const ApiError &error, const QString &address)
{
    if (!error.isError())
        return {};
    QString kind = ApiError::kindName(error.kind());
    if (error.kind() == ApiError::Kind::Network)
        kind = tr("network error");
    if (error.httpStatus() != 0)
        kind += QStringLiteral(" (%1)").arg(error.httpStatus());
    QStringList parts{kind};
    const QString req = request(error);
    if (!req.isEmpty())
        parts << req;
    const QString own = ownText(error);
    if (!own.isEmpty())
        parts << own;
    if (!address.isEmpty())
        parts << address;
    return parts.join(QStringLiteral(" · "));
}

QString ErrorWords::shortReason(const ApiError &error)
{
    switch (error.kind()) {
    case ApiError::Kind::None:
    case ApiError::Kind::Cancelled:
        return {};
    case ApiError::Kind::Network:
        return hostNotFound(error) ? tr("not found") : tr("unreachable");
    case ApiError::Kind::Timeout:
        return tr("not answering");
    case ApiError::Kind::Certificate:
        return tr("certificate refused");
    case ApiError::Kind::Redirect:
        return tr("redirected");
    case ApiError::Kind::Unauthorized:
        return tr("sign-in refused");
    case ApiError::Kind::Forbidden:
        // Without the auth mode a 403 is read as a refusal: the server said no to omaseed.
        return tr("sign-in refused");
    case ApiError::Kind::Server:
        return tr("internal error");
    case ApiError::Kind::Parse:
        return tr("unreadable answer");
    default:
        break;
    }
    if (isNoDaemon(error))
        return tr("no daemon");
    return tr("error");
}

namespace {

/// A server's name for C28's rows: its name, else its host, else "the server".
QString engineServerName(const Server &server)
{
    if (!server.name.isEmpty())
        return server.name;
    if (!server.url.host().isEmpty())
        return server.url.host();
    return tr("the server");
}

/// "seedbox is a Transmission server" / "seedbox isn't a qBittorrent server".
QString engineHeadline(const Server &server)
{
    const QString name = engineServerName(server);
    const QString engine = server.engineName();
    return engine.isEmpty() ? tr("%1 isn't a qBittorrent server").arg(name)
                            : tr("%1 is a %2 server").arg(name, engine);
}

} // namespace

ErrorWords::Text ErrorWords::forEngine(const Server &server)
{
    Text text;
    text.kind = QStringLiteral("engine");
    text.headline = engineHeadline(server);
    // C25 K9: an engine this build knows but doesn't drive yet is named and refused, in the
    // sheet's words; one it doesn't know (a newer build's, #179) is listed, never asked.
    text.line = server.engine != EngineKind::Unknown
                    ? tr("omaseed can't drive %1 yet. This build drives %2.")
                          .arg(engineDisplayName(server.engine), drivenEnginesText())
                    : tr("This omaseed doesn't know that engine. A newer omaseed may.");
    const QJsonValue stored = server.engine != EngineKind::Unknown
                                  ? QJsonValue(engineKindToString(server.engine))
                                  : server.extra.value(QStringLiteral("engine"));
    text.details = tr("servers.json records engine %1 for this server; this build drives %2")
                       .arg(stored.isString() ? stored.toString() : QStringLiteral("(unreadable)"),
                            drivenEnginesText());
    return text;
}

QString ErrorWords::engineReason(const Server &server)
{
    const QString engine = server.engineName();
    return engine.isEmpty() ? tr("not qBittorrent") : tr("%1 server").arg(engine);
}

QString ErrorWords::guardEngine(const Server &server, const QString &key)
{
    return tr("%1: %2 does nothing here").arg(engineHeadline(server), key);
}

ErrorWords::Text ErrorWords::forVersion(const Server &server, const ApiError &error)
{
    // C25 K8: the engine's own sentence, and EngineSupport's advice (the same for any version).
    const EngineSupport support = engineSupport(server.engine, QString(), QString());
    Text text;
    text.kind = QStringLiteral("engine");
    text.headline = error.message().isEmpty() ? support.refusal : error.message();
    text.line = support.advice;
    text.details = details(error, server.url.toString(QUrl::RemoveUserInfo));
    return text;
}

QString ErrorWords::versionReason()
{
    return tr("too old");
}

QString ErrorWords::guardVersion(const Server &server, const QString &key)
{
    return tr("%1's %2 is too old: %3 does nothing here")
        .arg(engineServerName(server), server.engineName(), key);
}

QString ErrorWords::guard(const QString &server, const QString &key, bool refused, bool waiting)
{
    const QString name = server.isEmpty() ? tr("the server") : server;
    if (refused)
        return tr("%1 refused the sign-in: %2 waits until the login is fixed").arg(name, key);
    if (waiting)
        return tr("%1 isn't answering: %2 waits until it answers").arg(name, key);
    return tr("%1 is unreachable: %2 waits until it answers").arg(name, key);
}

bool ErrorWords::isNoDaemon(const ApiError &error)
{
    // DelugeEngine's words, at the probe (web.connected) and at a poll (web.update_ui).
    return error.kind() == ApiError::Kind::Conflict &&
           error.message().contains(QLatin1String("isn't connected to a Deluge daemon"));
}

ErrorWords::Text ErrorWords::forServer(const ApiError &error, const Subject &subject)
{
    Text text;
    text.details = details(error, subject.address);
    const QString name = serverName(subject);
    const QString retry = retryLine(subject.retrySeconds);
    const QString engine = engineOr(subject.engine);

    if (isNoDaemon(error)) {
        // C25 K10: deluge-web is there, the daemon isn't; omaseed connects the server's own
        // daemon again when deluge-web has none, so it is retried as a server that is down.
        text.kind = QStringLiteral("unreachable");
        text.headline = tr("%1's deluge-web has no daemon").arg(name);
        text.line = joined(tr("deluge-web answers, but no Deluge daemon is connected to it. Is "
                              "deluged running?"),
                           retry);
        return text;
    }

    switch (error.kind()) {
    case ApiError::Kind::None:
    case ApiError::Kind::Cancelled:
        return {};
    // docs/44 D11 (DECISIONS C17): nothing there (refused, no route, a name that doesn't
    // resolve) is red; a timeout, a server there but slow, is yellow and waits.
    case ApiError::Kind::Network:
        text.kind = QStringLiteral("unreachable");
        if (hostNotFound(error)) {
            text.headline = tr("%1 couldn't be found").arg(name);
            text.line =
                joined(tr("%1 doesn't resolve on this computer.").arg(addressOf(subject)), retry);
        } else {
            text.headline = tr("%1 is unreachable").arg(name);
            const QString where =
                ownText(error).contains(QLatin1String("refused"), Qt::CaseInsensitive)
                    ? tr("Connection refused at %1.").arg(addressOf(subject))
                    : tr("No route to %1.").arg(addressOf(subject));
            text.line = joined(joined(where, tr("Is %1 running?").arg(engine)), retry);
        }
        return text;
    case ApiError::Kind::Timeout: {
        text.kind = QStringLiteral("waiting");
        text.headline = tr("%1 isn't answering").arg(name);
        const int seconds =
            subject.silentSeconds >= 0 ? subject.silentSeconds : timeoutSeconds(error);
        if (!subject.busyFolder.isEmpty()) {
            // DECISIONS C60 BZ7: measured, not guessed: the default save folder's drive is
            // saturated (BZ2), so the headline names it and D11's guess goes. BZ7 b.: the line
            // under that headline doesn't say it again; read alone (status), it does.
            text.headline =
                tr("%1 isn't answering · busy writing to %2").arg(name, subject.busyFolder);
            if (subject.lineAlone)
                text.line = seconds >= 0
                                ? tr("%1 is running but hasn't replied for %2 s. It is busy "
                                     "writing to %3. omaseed keeps asking.")
                                      .arg(engine)
                                      .arg(seconds)
                                      .arg(subject.busyFolder)
                                : tr("%1 is running but hasn't replied. It is busy writing to "
                                     "%2. omaseed keeps asking.")
                                      .arg(engine, subject.busyFolder);
            else
                text.line = seconds >= 0 ? tr("%1 is running but hasn't replied for %2 s. "
                                              "omaseed keeps asking.")
                                               .arg(engine)
                                               .arg(seconds)
                                         : tr("%1 is running but hasn't replied. omaseed keeps "
                                              "asking.")
                                               .arg(engine);
            return text;
        }
        text.line = seconds >= 0
                        ? tr("%1 is running but hasn't replied for %2 s. It may be busy writing "
                             "to its disk. omaseed keeps asking.")
                              .arg(engine)
                              .arg(seconds)
                        : tr("%1 is running but hasn't replied. It may be busy writing to its "
                             "disk. omaseed keeps asking.")
                              .arg(engine);
        return text;
    }
    case ApiError::Kind::Certificate:
        text.kind = QStringLiteral("certificate");
        // Q27's words, as built (certificateRefusedText).
        text.headline = subject.pinnedCertificate.isEmpty()
                            ? tr("%1's certificate isn't trusted").arg(name)
                            : tr("%1's certificate changed").arg(name);
        text.line = tr("Review it in Settings › Servers before omaseed trusts it.");
        return text;
    case ApiError::Kind::Redirect: {
        // C84: "redirects to ADDRESS", and ", the address to save" for the same host over https.
        static const QRegularExpression pointed(
            QStringLiteral("redirects to (\\S+?)(, the address to save)?$"));
        const QRegularExpressionMatch match = pointed.match(error.message());
        const QString to = match.hasMatch() ? match.captured(1) : tr("another address");
        text.kind = QStringLiteral("request");
        text.headline = tr("%1 redirects to %2").arg(name, to);
        text.line =
            match.capturedLength(2) > 0
                ? tr("omaseed doesn't follow it. Change the server's address to %1.").arg(to)
                : tr("omaseed doesn't follow it. Check the server's address.");
        return text;
    }
    case ApiError::Kind::Unauthorized:
    case ApiError::Kind::Forbidden:
        if (isRefusedSignIn(error, subject.authMode)) {
            text.kind = QStringLiteral("refused");
            switch (subject.authMode) {
            case AuthMode::Cookie:
                text.headline = tr("%1 refused the sign-in").arg(name);
                text.line = tr("The username or password omaseed has for it is wrong. It won't "
                               "try again until you change them.");
                break;
            case AuthMode::ApiKey:
                text.headline = tr("%1 refused the sign-in").arg(name);
                text.line = tr("The API key omaseed has for it is wrong. It won't try again "
                               "until you change it.");
                break;
            case AuthMode::Password:
                text.headline = tr("%1 refused the sign-in").arg(name);
                text.line = tr("The password omaseed has for it is wrong. It won't try again "
                               "until you change it.");
                break;
            case AuthMode::None:
                text.headline = tr("%1 asks for a login").arg(name);
                text.line = tr("omaseed has none for it. Add one in Settings › Servers.");
                break;
            }
            return text;
        }
        text.kind = QStringLiteral("banned");
        text.headline = tr("%1 refused omaseed").arg(name);
        text.line = tr("Too many failed sign-ins, or this computer's address is banned in its "
                       "Web UI settings.");
        return text;
    case ApiError::Kind::Server:
        text.kind = QStringLiteral("server");
        text.headline = tr("%1 had an internal error").arg(name);
        // C25 K24: only qBittorrent has a log omaseed can point to.
        if (!subject.engine.isEmpty())
            text.line = error.httpStatus() > 0
                            ? tr("%1 answered %2.").arg(engine).arg(error.httpStatus())
                            : QString();
        else
            text.line =
                error.httpStatus() > 0
                    ? tr("qBittorrent answered %1; its log may say why.").arg(error.httpStatus())
                    : tr("Its log may say why.");
        return text;
    case ApiError::Kind::Parse:
        text.kind = QStringLiteral("parse");
        text.headline = tr("%1 answered something omaseed can't read").arg(name);
        text.line = subject.engine.isEmpty()
                        ? tr("Is %1 a qBittorrent Web UI?").arg(addressOf(subject))
                        : tr("Is %1 %2's address?").arg(addressOf(subject), engine);
        return text;
    default:
        break;
    }
    text.kind = QStringLiteral("request");
    const QString own = ownText(error);
    text.headline =
        own.isEmpty() ? tr("%1 refused").arg(name) : tr("%1 refused: %2").arg(name, own);
    // An RPC method says nothing to a person: the details have it (#405).
    const QString req = request(error);
    if (req.contains(QLatin1Char('/')))
        text.line = tr("omaseed asked for %1.").arg(req);
    return text;
}

ErrorWords::Text
ErrorWords::forTest(const ApiError &error, const Subject &subject, const QString &refusedText)
{
    if (!error.isError() || error.kind() == ApiError::Kind::Cancelled)
        return {};
    Subject once = subject;
    once.retrySeconds = -1;
    once.busyFolder.clear(); // C60 BZ7 is the current server's, never a sheet's test
    Text text = forServer(error, once);
    if (error.kind() == ApiError::Kind::Network && !hostNotFound(error)) {
        // docs/33 N5, as board 35 draws it in the sheet.
        text.headline = tr("Nothing answered at %1").arg(addressOf(subject));
        text.line =
            subject.engine.isEmpty()
                ? tr("Check the address and port, and that qBittorrent's Web UI is on "
                     "(Tools › Options › Web UI).")
                : tr("Check the address and port, and that %1 is running.").arg(subject.engine);
    } else if (error.kind() == ApiError::Kind::Timeout) {
        const int seconds = timeoutSeconds(error);
        text.line = seconds > 0 ? tr("It took the connection but didn't reply in %1 s. Test "
                                     "again in a moment.")
                                      .arg(seconds)
                                : tr("It took the connection but didn't reply in time. Test "
                                     "again in a moment.");
    } else if (!refusedText.isEmpty() &&
               (text.kind == QLatin1String("refused") || text.kind == QLatin1String("banned") ||
                text.kind == QLatin1String("certificate"))) {
        // The sheet's own words for what it can fix there.
        text.line = refusedText.at(0).toUpper() + refusedText.mid(1) + QLatin1Char('.');
    }
    return text;
}

ErrorWords::Text ErrorWords::forRequest(const ApiError &error, const Subject &subject)
{
    if (!error.isError() || error.kind() == ApiError::Kind::Cancelled)
        return {};
    const QString req = request(error);
    const bool add = req.endsWith(QLatin1String("torrents/add"));

    // setLocation (C15 M19, board 42 §8): what qBittorrent refused is the folder, never the
    // sign-in.
    if (req.endsWith(QLatin1String("torrents/setLocation"))) {
        Text text;
        text.kind = QStringLiteral("request");
        text.details = details(error, subject.address);
        if (isStatus(error, 400)) {
            text.headline = tr("No folder given");
            text.line = tr("Type the folder's new path.");
            return text;
        }
        if (error.kind() == ApiError::Kind::Conflict) {
            text.headline =
                subject.folder.isEmpty()
                    ? tr("%1 can't create that folder").arg(engineOr(subject.engine))
                    : tr("%1 can't create %2").arg(engineOr(subject.engine), subject.folder);
            text.line = tr("Check that the drive is mounted and its parent folder exists.");
            return text;
        }
        if (isFolderRefusal(error)) {
            text.headline = cantWrite(subject.folder, engineOr(subject.engine));
            text.line = tr("Its user has no write access there. This is not about the sign-in.");
            return text;
        }
    }
    // 415 on add: the .torrent itself (C9).
    if (add && isStatus(error, 415)) {
        Text text;
        text.kind = QStringLiteral("request");
        text.details = details(error, subject.address);
        text.headline = tr("%1 couldn't read the .torrent of %2")
                            .arg(engineOr(subject.engine), torrentName(subject));
        return text;
    }
    // An add the server stopped answering in the middle of (docs/33 N3).
    if (add &&
        (error.kind() == ApiError::Kind::Network || error.kind() == ApiError::Kind::Timeout)) {
        Text text;
        text.kind = QStringLiteral("down");
        text.details = details(error, subject.address);
        const QString name = serverName(subject);
        text.headline = tr("%1 didn't take the torrent").arg(name);
        text.line = tr("It stopped answering. Nothing was added; what you typed is kept, and "
                       "“add when back” sends it as soon as %1 answers.")
                        .arg(name);
        return text;
    }
    if (error.kind() == ApiError::Kind::NotFound && !subject.torrent.isEmpty()) {
        Text text;
        text.kind = QStringLiteral("request");
        text.details = details(error, subject.address);
        text.headline = tr("%1 isn't on %2 any more").arg(subject.torrent, serverName(subject));
        return text;
    }
    if (error.kind() == ApiError::Kind::Conflict || error.kind() == ApiError::Kind::NotFound ||
        error.kind() == ApiError::Kind::Unknown) {
        Text text;
        text.kind = QStringLiteral("request");
        text.details = details(error, subject.address);
        const QString own = ownText(error);
        const QString name = serverName(subject);
        text.headline =
            own.isEmpty() ? tr("%1 refused").arg(name) : tr("%1 refused: %2").arg(name, own);
        return text;
    }
    // A server's problem met by an action: the server's words, without a retry figure.
    Subject plain = subject;
    plain.retrySeconds = -1;
    return forServer(error, plain);
}

ErrorWords::Text
ErrorWords::forAddedInPart(int missing, int asked, const ApiError &why, const Subject &subject)
{
    Subject server = subject;
    server.torrent.clear();
    const Text reason = forRequest(why, server);
    Text text;
    text.kind = QStringLiteral("request");
    text.details = reason.details;
    text.headline = missing == 1 && !subject.torrent.isEmpty()
                        ? tr("%1 wasn't added").arg(subject.torrent)
                        : tr("Not added: %1 of %2 torrents").arg(missing).arg(asked);
    text.line =
        tr("%1. The rest are on %2.")
            .arg(reason.headline.isEmpty() ? tr("%1 doesn't say why").arg(engineOr(subject.engine))
                                           : reason.headline,
                 serverName(subject));
    return text;
}

ErrorWords::Text ErrorWords::forMoveFailure(const QString &torrent,
                                            const QString &folder,
                                            const QString &drive,
                                            const QString &causeKey,
                                            const QString &reason,
                                            const QString &engineName)
{
    const QString engine = engineOr(engineName);
    Text text;
    text.kind = QStringLiteral("request");
    text.details = reason;
    const QString name = torrent.isEmpty() ? tr("the torrent") : torrent;
    if (causeKey == QLatin1String("silent")) {
        // Board 47 §E on Deluge: the move taken, the torrent never moved, no word why.
        text.headline = tr("%1 didn't move %2").arg(engine, name);
        text.line = tr("%1 doesn't say why.").arg(engine);
        return text;
    }
    if (causeKey == QLatin1String("noAccess") || causeKey == QLatin1String("readOnly")) {
        // T2: answered 200, then "Permission denied" in the log.
        text.headline = cantWrite(folder, engine);
        text.line = tr("%1 didn't move: “%2”.").arg(name, reason);
        return text;
    }
    if (causeKey == QLatin1String("diskFull")) {
        const QString where = drive.isEmpty() ? folder : drive;
        text.headline = where.isEmpty() ? tr("The drive is full") : tr("%1 is full").arg(where);
        text.line = tr("%1 didn't move. The move is paused.").arg(name);
        return text;
    }
    if (causeKey == QLatin1String("missing")) {
        // libtorrent names the source file even when the destination is what went away, so
        // the words don't guess which side: a drive unmounted mid-move, on either side.
        text.headline = folder.isEmpty() ? tr("%1 can't reach that folder").arg(engine)
                                         : tr("%1 can't reach %2").arg(engine, folder);
        text.line =
            tr("%1 didn't move: “%2”. Check that both drives are mounted.").arg(name, reason);
        return text;
    }
    text.headline = tr("%1 didn't move").arg(name);
    text.line = reason.isEmpty() ? QString() : tr("“%1”.").arg(reason);
    return text;
}

ErrorWords::Text
ErrorWords::forNearlyFull(const QString &torrent, const QString &drive, qint64 freeAfter)
{
    Text text;
    text.kind = QStringLiteral("request");
    text.headline =
        drive.isEmpty() ? tr("The drive is nearly full") : tr("%1 is nearly full").arg(drive);
    text.line = tr("%1 would leave %2 free, under what you keep free. The move is paused.")
                    .arg(torrent.isEmpty() ? tr("The next torrent") : torrent,
                         Format::size(std::max<qint64>(0, freeAfter)));
    return text;
}

ErrorWords::Text ErrorWords::forStuck(const QString &torrent,
                                      std::chrono::seconds moving,
                                      const QDateTime &lastLanded,
                                      std::chrono::seconds expected,
                                      const QString &engineName)
{
    const QString engine = engineOr(engineName);
    Text text;
    text.kind = QStringLiteral("request");
    text.headline = tr("%1 stopped moving").arg(engine);
    const QString name = torrent.isEmpty() ? tr("A torrent") : torrent;
    const qint64 minutes = std::max<qint64>(1, moving.count() / 60);
    QString first = tr("%1 has been moving for %2 min").arg(name).arg(minutes);
    if (lastLanded.isValid())
        first = tr("%1 and nothing has landed since %2")
                    .arg(first, lastLanded.toLocalTime().toString(QStringLiteral("HH:mm")));
    QString second;
    if (expected.count() > 0)
        second = tr(" (at this move's speed it needs %1)").arg(Format::eta(expected.count()));
    text.line = tr("%1%2. Restarting %3 usually frees it.").arg(first, second, engine);
    return text;
}

ErrorWords::Text ErrorWords::forLeftOut(int count,
                                        const QString &folder,
                                        const QString &there,
                                        const QString &engineName,
                                        bool replaces)
{
    const QString engine = engineOr(engineName);
    Text text;
    text.kind = QStringLiteral("request");
    text.headline = tr("%1 left out").arg(count);
    const QString where = folder.isEmpty() ? tr("The new folder") : folder;
    // C25 K23 (board 47 §3, checked): Transmission replaces the file there with the torrent's.
    if (replaces) {
        text.line = there.isEmpty()
                        ? tr("%1 already has a file with their file's name. %2 would replace "
                             "that file with theirs.")
                              .arg(where, engine)
                        : tr("%1 already has a file with their file's name (%2). %3 would "
                             "replace that file with theirs.")
                              .arg(where, there, engine);
        return text;
    }
    if (engine != QLatin1String("qBittorrent")) {
        text.line = there.isEmpty()
                        ? tr("%1 already has a file with their file's name. %2 would keep that "
                             "file and report the move as done.")
                              .arg(where, engine)
                        : tr("%1 already has a file with their file's name (%2). %3 would keep "
                             "that file and report the move as done.")
                              .arg(where, there, engine);
        return text;
    }
    text.line = there.isEmpty()
                    ? tr("%1 already has a file with their file's name. qBittorrent would keep "
                         "that file and report the move as done.")
                          .arg(where)
                    : tr("%1 already has a file with their file's name (%2). qBittorrent would "
                         "keep that file and report the move as done.")
                          .arg(where, there);
    return text;
}

QString ErrorWords::whatIsThere(qint64 bytes, bool folder, bool ownerKnown, const QString &owner)
{
    // #161 (a): a leftover of an earlier failed copy, owned by no torrent, reads as one.
    if (bytes < 0) {
        // Not seen here (a server's listing names it, no more): only whose it is.
        if (!ownerKnown)
            return {};
        return owner.isEmpty() ? tr("no torrent owns it") : tr("%1 owns it").arg(owner);
    }
    const QString thing =
        bytes == 0 ? (folder ? tr("an empty folder") : tr("an empty file"))
                   : (folder ? tr("a folder of %1") : tr("a file of %1")).arg(Format::size(bytes));
    if (!ownerKnown)
        return thing;
    return owner.isEmpty() ? tr("%1 no torrent owns").arg(thing)
                           : tr("%1 that %2 owns").arg(thing, owner);
}

} // namespace omaseed::core
