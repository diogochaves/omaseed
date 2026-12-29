#include "core/ErrorWords.hpp"
#include "core/Format.hpp"

#include <QTest>
#include <QTimeZone>

using omaseed::core::ApiError;
using omaseed::core::AuthMode;
using omaseed::core::ErrorWords;

// One row per line of docs/33 §10's table (D23), plus the retry figure, the details, the
// short reason a server row prints and the read-only guard's sentence.
class TestErrorWords : public QObject
{
    Q_OBJECT

private:
    static ErrorWords::Subject server(AuthMode mode = AuthMode::Cookie, int retry = 7)
    {
        ErrorWords::Subject subject;
        subject.server = QStringLiteral("private");
        subject.address = QStringLiteral("127.0.0.1:8091");
        subject.authMode = mode;
        subject.retrySeconds = retry;
        return subject;
    }

private slots:
    // docs/44 D11 (DECISIONS C17): nothing there is "unreachable", red, retried.
    void connectionRefused()
    {
        const ApiError error(ApiError::Kind::Network,
                             QStringLiteral("GET sync/maindata: Connection refused"));
        const ErrorWords::Text text = ErrorWords::forServer(error, server());
        QCOMPARE(text.headline, QStringLiteral("private is unreachable"));
        QCOMPARE(text.line,
                 QStringLiteral("Connection refused at 127.0.0.1:8091. Is qBittorrent running? "
                                "omaseed tries again in 7 s."));
        QCOMPARE(text.kind, QStringLiteral("unreachable"));
        QCOMPARE(text.details,
                 QStringLiteral("network error · GET sync/maindata · Connection refused · "
                                "127.0.0.1:8091"));
    }

    // C84: a redirect omaseed doesn't follow names where it pointed, and the address to save
    // when that is the same host over https.
    void redirected()
    {
        const ApiError upgrade(ApiError::Kind::Redirect,
                               QStringLiteral("GET sync/maindata: redirects to "
                                              "https://seedbox.example/qbt, the address to save"));
        const ErrorWords::Text text = ErrorWords::forServer(upgrade, server());
        QCOMPARE(text.headline, QStringLiteral("private redirects to https://seedbox.example/qbt"));
        QCOMPARE(text.line,
                 QStringLiteral("omaseed doesn't follow it. Change the server's address to "
                                "https://seedbox.example/qbt."));
        QCOMPARE(text.kind, QStringLiteral("request"));
        QCOMPARE(ErrorWords::shortReason(upgrade), QStringLiteral("redirected"));
        // The sheet's test has the text alone (App::serverTestProblem).
        QCOMPARE(ApiError::fromString(upgrade.toString()), upgrade);
        QCOMPARE(ErrorWords::forTest(upgrade, server()).line, text.line);

        const ApiError portal(ApiError::Kind::Redirect,
                              QStringLiteral("POST auth/login: redirects to "
                                             "https://portal.example/login"));
        const ErrorWords::Text other = ErrorWords::forServer(portal, server());
        QCOMPARE(other.headline,
                 QStringLiteral("private redirects to https://portal.example/login"));
        QCOMPARE(other.line,
                 QStringLiteral("omaseed doesn't follow it. Check the server's address."));
    }

    void noRoute()
    {
        const ApiError error(ApiError::Kind::Network,
                             QStringLiteral("GET sync/maindata: Network unreachable"));
        const ErrorWords::Text text = ErrorWords::forServer(error, server(AuthMode::Cookie, -1));
        QCOMPARE(text.headline, QStringLiteral("private is unreachable"));
        QCOMPARE(text.line, QStringLiteral("No route to 127.0.0.1:8091. Is qBittorrent running?"));
        QCOMPARE(text.kind, QStringLiteral("unreachable"));
        QCOMPARE(ErrorWords::shortReason(error), QStringLiteral("unreachable"));
    }

    void hostNotFound()
    {
        ErrorWords::Subject subject = server();
        subject.address = QStringLiteral("seedbox.lan:8080");
        const ApiError error(ApiError::Kind::Network,
                             QStringLiteral("GET sync/maindata: Host seedbox.lan not found"));
        const ErrorWords::Text text = ErrorWords::forServer(error, subject);
        QCOMPARE(text.headline, QStringLiteral("private couldn't be found"));
        QCOMPARE(text.line,
                 QStringLiteral("seedbox.lan:8080 doesn't resolve on this computer. "
                                "omaseed tries again in 7 s."));
        QCOMPARE(text.kind, QStringLiteral("unreachable"));
        QCOMPARE(ErrorWords::shortReason(error), QStringLiteral("not found"));
    }

    // docs/44 W1 (D11): a timeout is a server that is there but slow: yellow, waiting, the
    // seconds it has been silent, and no countdown (omaseed keeps asking).
    void timeout()
    {
        const ApiError error(ApiError::Kind::Timeout,
                             QStringLiteral("GET sync/maindata: no reply within 8000 ms"));
        ErrorWords::Subject subject = server(AuthMode::Cookie, 0);
        subject.silentSeconds = 18;
        const ErrorWords::Text text = ErrorWords::forServer(error, subject);
        QCOMPARE(text.headline, QStringLiteral("private isn't answering"));
        QCOMPARE(text.line,
                 QStringLiteral("qBittorrent is running but hasn't replied for 18 s. It may be "
                                "busy writing to its disk. omaseed keeps asking."));
        QCOMPARE(text.kind, QStringLiteral("waiting"));
        QCOMPARE(ErrorWords::waitingLine(18), QStringLiteral("waiting · 18 s"));
        QCOMPARE(ErrorWords::shortReason(error), QStringLiteral("not answering"));
        // Without the silence known, the timeout's own figure.
        subject.silentSeconds = -1;
        QVERIFY(ErrorWords::forServer(error, subject).line.contains(QStringLiteral("for 8 s.")));
    }

    // DECISIONS C60 BZ7: a timeout while the default save folder's drive is measured
    // saturated names it, on the headline and the line, and the dim line adds how busy.
    // Otherwise D11's words exactly, and never on unreachable (a refusal isn't a slow disk).
    void aTimeoutOnASaturatedDrive()
    {
        const ApiError error(ApiError::Kind::Timeout,
                             QStringLiteral("GET sync/maindata: no reply within 8000 ms"));
        ErrorWords::Subject subject = server(AuthMode::Cookie, 0);
        subject.silentSeconds = 24;
        const ErrorWords::Text plain = ErrorWords::forServer(error, subject);

        subject.busyFolder = QStringLiteral("/data/archive");
        subject.busyPercent = 99;
        const ErrorWords::Text text = ErrorWords::forServer(error, subject);
        QCOMPARE(text.headline,
                 QStringLiteral("private isn't answering · busy writing to /data/archive"));
        // BZ7 b.: under the headline the line doesn't name the drive again, and D11's guess
        // stays gone.
        QCOMPARE(text.line,
                 QStringLiteral("qBittorrent is running but hasn't replied for 24 s. omaseed "
                                "keeps asking."));
        QCOMPARE(text.kind, QStringLiteral("waiting"));
        QCOMPARE(text.details, plain.details);
        QCOMPARE(ErrorWords::waitingLine(24, QStringLiteral("/data/archive"), 99),
                 QStringLiteral("waiting · 24 s · /data/archive 99 % busy"));
        // Read without the headline (status's problem), the line says it.
        ErrorWords::Subject alone = subject;
        alone.lineAlone = true;
        const ErrorWords::Text status = ErrorWords::forServer(error, alone);
        QCOMPARE(status.headline, text.headline);
        QCOMPARE(status.line,
                 QStringLiteral("qBittorrent is running but hasn't replied for 24 s. It is busy "
                                "writing to /data/archive. omaseed keeps asking."));
        subject.silentSeconds = -1;
        subject.engine = QStringLiteral("Transmission");
        QCOMPARE(ErrorWords::forServer(error, subject).line,
                 QStringLiteral("Transmission is running but hasn't replied for 8 s. omaseed "
                                "keeps asking."));
        alone.silentSeconds = -1;
        alone.engine = QStringLiteral("Transmission");
        QCOMPARE(ErrorWords::forServer(error, alone).line,
                 QStringLiteral("Transmission is running but hasn't replied for 8 s. It is busy "
                                "writing to /data/archive. omaseed keeps asking."));
        // lineAlone changes nothing when the drive isn't saturated.
        ErrorWords::Subject plainAlone = server(AuthMode::Cookie, 0);
        plainAlone.silentSeconds = 24;
        plainAlone.lineAlone = true;
        QCOMPARE(ErrorWords::forServer(error, plainAlone).line, plain.line);

        // Not measured saturated: D11's words exactly.
        QCOMPARE(plain.headline, QStringLiteral("private isn't answering"));
        QVERIFY(plain.line.contains(QStringLiteral("It may be busy writing to its disk.")));
        QCOMPARE(ErrorWords::waitingLine(24, QString(), 99), QStringLiteral("waiting · 24 s"));

        // Unreachable never gets it.
        const ApiError refused(ApiError::Kind::Network,
                               QStringLiteral("GET sync/maindata: Connection refused"));
        subject.engine.clear();
        const ErrorWords::Text down = ErrorWords::forServer(refused, subject);
        QCOMPARE(down.headline, QStringLiteral("private is unreachable"));
        QVERIFY(!down.line.contains(QStringLiteral("busy")));
        QVERIFY(!down.headline.contains(QStringLiteral("busy")));
        const ApiError noRoute(ApiError::Kind::Network,
                               QStringLiteral("GET sync/maindata: Host seedbox.lan not found"));
        QVERIFY(!ErrorWords::forServer(noRoute, subject).line.contains(QStringLiteral("busy")));
        // A server sheet's test has its own words, measured or not.
        QVERIFY(!ErrorWords::forTest(error, subject).headline.contains(QStringLiteral("busy")));
    }

    // docs/33 N5, docs/35 N7: a server sheet's failed test. No retry; what to check.
    void aFailedTest()
    {
        ErrorWords::Subject subject = server(AuthMode::Cookie, 7);
        subject.address = QStringLiteral("127.0.0.1:8095");
        const ApiError refused(ApiError::Kind::Network,
                               QStringLiteral("GET app/version: Connection refused"));
        ErrorWords::Text text = ErrorWords::forTest(refused, subject);
        QCOMPARE(text.headline, QStringLiteral("Nothing answered at 127.0.0.1:8095"));
        QCOMPARE(text.line,
                 QStringLiteral("Check the address and port, and that qBittorrent's Web UI is on "
                                "(Tools › Options › Web UI)."));
        QCOMPARE(text.kind, QStringLiteral("unreachable"));
        QCOMPARE(text.details,
                 QStringLiteral("network error · GET app/version · Connection refused · "
                                "127.0.0.1:8095"));

        const ApiError slow(ApiError::Kind::Timeout,
                            QStringLiteral("GET app/version: no reply within 8000 ms"));
        text = ErrorWords::forTest(slow, subject);
        QCOMPARE(text.headline, QStringLiteral("private isn't answering"));
        QCOMPARE(text.line,
                 QStringLiteral("It took the connection but didn't reply in 8 s. Test again in a "
                                "moment."));
        QCOMPARE(text.kind, QStringLiteral("waiting"));

        const ApiError login =
            ApiError::fromHttpStatus(401, QStringLiteral("auth/login: Unauthorized"));
        text = ErrorWords::forTest(login, subject, QStringLiteral("wrong username or password"));
        QCOMPARE(text.headline, QStringLiteral("private refused the sign-in"));
        QCOMPARE(text.line, QStringLiteral("Wrong username or password."));
        QCOMPARE(text.kind, QStringLiteral("refused"));
        QVERIFY(!text.line.contains(QStringLiteral("tries again")));
    }

    void certificate()
    {
        const ApiError error = ApiError::certificate(
            QStringLiteral("GET sync/maindata: self-signed"), QStringLiteral("ab"));
        ErrorWords::Subject subject = server();
        QCOMPARE(ErrorWords::forServer(error, subject).headline,
                 QStringLiteral("private's certificate isn't trusted"));
        subject.pinnedCertificate = QStringLiteral("cd");
        const ErrorWords::Text changed = ErrorWords::forServer(error, subject);
        QCOMPARE(changed.headline, QStringLiteral("private's certificate changed"));
        QCOMPARE(changed.kind, QStringLiteral("certificate"));
        QVERIFY(changed.line.contains(QStringLiteral("Settings › Servers")));
    }

    void signInRefused_data()
    {
        QTest::addColumn<int>("kind");
        QTest::addColumn<int>("status");
        QTest::addColumn<int>("mode");
        QTest::addColumn<QString>("headline");
        QTest::addColumn<QString>("lineStart");

        QTest::newRow("401, a cookie login")
            << int(ApiError::Kind::Unauthorized) << 401 << int(AuthMode::Cookie)
            << QStringLiteral("private refused the sign-in")
            << QStringLiteral("The username or password omaseed has for it is wrong.");
        QTest::newRow("403, an API key")
            << int(ApiError::Kind::Forbidden) << 403 << int(AuthMode::ApiKey)
            << QStringLiteral("private refused the sign-in")
            << QStringLiteral("The API key omaseed has for it is wrong.");
        QTest::newRow("403, no credential")
            << int(ApiError::Kind::Forbidden) << 403 << int(AuthMode::None)
            << QStringLiteral("private asks for a login") << QStringLiteral("omaseed has none");
    }

    void signInRefused()
    {
        QFETCH(int, kind);
        QFETCH(int, status);
        QFETCH(int, mode);
        QFETCH(QString, headline);
        QFETCH(QString, lineStart);
        const ApiError error(ApiError::Kind(kind), QStringLiteral("auth/login: Fails."), status);
        const ErrorWords::Text text = ErrorWords::forServer(error, server(AuthMode(mode)));
        QCOMPARE(text.headline, headline);
        QVERIFY2(text.line.startsWith(lineStart), qPrintable(text.line));
        QCOMPARE(text.kind, QStringLiteral("refused"));
        // No retry: omaseed won't keep trying a password it knows is wrong.
        QVERIFY(!text.line.contains(QStringLiteral("tries again")));
        QVERIFY(ErrorWords::isRefusedSignIn(error, AuthMode(mode)));
        QCOMPARE(ErrorWords::request(error), QStringLiteral("auth/login"));
    }

    void forbiddenCookieIsABan()
    {
        const ApiError error(
            ApiError::Kind::Forbidden, QStringLiteral("auth/login: Forbidden"), 403);
        const ErrorWords::Text text = ErrorWords::forServer(error, server(AuthMode::Cookie));
        QCOMPARE(text.headline, QStringLiteral("private refused omaseed"));
        QVERIFY(text.line.startsWith(QStringLiteral("Too many failed sign-ins")));
        QCOMPARE(text.kind, QStringLiteral("banned"));
        QVERIFY(!ErrorWords::isRefusedSignIn(error, AuthMode::Cookie));
    }

    // C15 M19 (board 42 §8): setLocation's refusals are about the folder.
    void setLocationConflict()
    {
        const ApiError error = ApiError::fromHttpStatus(
            409,
            QStringLiteral("POST torrents/setLocation: Error transferring "
                           "http://127.0.0.1:8090/api/v2/torrents/setLocation - server replied: "
                           "Conflict"));
        ErrorWords::Subject subject = server();
        subject.server = QStringLiteral("box");
        subject.address = QStringLiteral("127.0.0.1:8090");
        subject.torrent = QStringLiteral("Field Recordings Vol. 3 [FLAC]");
        subject.folder = QStringLiteral("/proc/omaseed");
        const ErrorWords::Text text = ErrorWords::forRequest(error, subject);
        QCOMPARE(text.headline, QStringLiteral("qBittorrent can't create /proc/omaseed"));
        QCOMPARE(text.line,
                 QStringLiteral("Check that the drive is mounted and its parent folder exists."));
        QCOMPARE(text.details,
                 QStringLiteral("conflict (409) · POST torrents/setLocation · server replied: "
                                "Conflict · 127.0.0.1:8090"));
        QCOMPARE(text.sentence(),
                 QStringLiteral("qBittorrent can't create /proc/omaseed: check that the drive is "
                                "mounted and its parent folder exists"));
    }

    void setLocationNoFolder()
    {
        const ApiError error = ApiError::fromHttpStatus(
            400, QStringLiteral("POST torrents/setLocation: Save path is empty"));
        const ErrorWords::Text text = ErrorWords::forRequest(error, server());
        QCOMPARE(text.headline, QStringLiteral("No folder given"));
        QCOMPARE(text.line, QStringLiteral("Type the folder's new path."));
    }

    void setLocationForbiddenFolder()
    {
        // What QbtClient makes of a 403 whose body is qBittorrent's own text.
        const ApiError error(ApiError::Kind::Forbidden,
                             QStringLiteral("POST torrents/setLocation: Cannot write to directory"),
                             403);
        ErrorWords::Subject subject = server(AuthMode::Cookie);
        subject.folder = QStringLiteral("/mnt/fast/games");
        const ErrorWords::Text text = ErrorWords::forRequest(error, subject);
        QCOMPARE(text.headline, QStringLiteral("qBittorrent can't write to /mnt/fast/games"));
        QCOMPARE(text.line,
                 QStringLiteral("Its user has no write access there. This is not about the "
                                "sign-in."));
        QCOMPARE(text.kind, QStringLiteral("request"));
    }

    void setLocationBareForbiddenIsStillTheSignIn()
    {
        // A session qBittorrent doesn't know answers the bare "Forbidden": not a folder word.
        const ApiError error(ApiError::Kind::Forbidden,
                             QStringLiteral("POST torrents/setLocation: Error transferring "
                                            "http://127.0.0.1:8090/api/v2/torrents/setLocation "
                                            "- server replied: Forbidden"),
                             403);
        ErrorWords::Subject subject = server(AuthMode::Cookie);
        subject.folder = QStringLiteral("/mnt/fast/games");
        const ErrorWords::Text text = ErrorWords::forRequest(error, subject);
        QVERIFY2(!text.headline.contains(QStringLiteral("can't write")), qPrintable(text.headline));
    }

    void moveFailurePermissionDenied()
    {
        // T2: 200, then "Failed to move torrent … Permission denied" in the log.
        const ErrorWords::Text text =
            ErrorWords::forMoveFailure(QStringLiteral("Tiny Platformers Bundle"),
                                       QStringLiteral("/mnt/fast/games"),
                                       QStringLiteral("/mnt/fast"),
                                       QStringLiteral("noAccess"),
                                       QStringLiteral("Permission denied"));
        QCOMPARE(text.headline, QStringLiteral("qBittorrent can't write to /mnt/fast/games"));
        QCOMPARE(text.line,
                 QStringLiteral("Tiny Platformers Bundle didn't move: “Permission denied”."));
    }

    void moveFailureDiskFull()
    {
        const ErrorWords::Text text =
            ErrorWords::forMoveFailure(QStringLiteral("Big Box Scans"),
                                       QStringLiteral("/mnt/fast/games"),
                                       QStringLiteral("/mnt/fast"),
                                       QStringLiteral("diskFull"),
                                       QStringLiteral("No space left on device"));
        QCOMPARE(text.headline, QStringLiteral("/mnt/fast is full"));
        QCOMPARE(text.line, QStringLiteral("Big Box Scans didn't move. The move is paused."));
    }

    void moveFailureMissing()
    {
        // #97's box: 200, then "No such file or directory" (a drive gone mid-move).
        const ErrorWords::Text text =
            ErrorWords::forMoveFailure(QStringLiteral("Open Movie Night (2026)"),
                                       QStringLiteral("/mnt/fast/games"),
                                       QStringLiteral("/mnt/fast"),
                                       QStringLiteral("missing"),
                                       QStringLiteral("No such file or directory"));
        QCOMPARE(text.headline, QStringLiteral("qBittorrent can't reach /mnt/fast/games"));
        QCOMPARE(text.line,
                 QStringLiteral("Open Movie Night (2026) didn't move: “No such file or "
                                "directory”. Check that both drives are mounted."));
        QVERIFY(!text.headline.contains(QStringLiteral("sign")));
    }

    void moveFailureReadOnly()
    {
        const ErrorWords::Text text =
            ErrorWords::forMoveFailure(QStringLiteral("x"),
                                       QStringLiteral("/mnt/fast/games"),
                                       QString(),
                                       QStringLiteral("readOnly"),
                                       QStringLiteral("Read-only file system"));
        QCOMPARE(text.headline, QStringLiteral("qBittorrent can't write to /mnt/fast/games"));
    }

    void moveFailureOther()
    {
        const ErrorWords::Text text =
            ErrorWords::forMoveFailure(QStringLiteral("x"),
                                       QStringLiteral("/d"),
                                       QString(),
                                       QStringLiteral("other"),
                                       QStringLiteral("Input/output error"));
        QCOMPARE(text.headline, QStringLiteral("x didn't move"));
        QCOMPARE(text.line, QStringLiteral("“Input/output error”."));
    }

    void nearlyFull()
    {
        const ErrorWords::Text text = ErrorWords::forNearlyFull(
            QStringLiteral("Big Box Scans"), QStringLiteral("/mnt/fast"), 1503238553);
        QCOMPARE(text.headline, QStringLiteral("/mnt/fast is nearly full"));
        QCOMPARE(text.line,
                 QStringLiteral("Big Box Scans would leave 1.40 GB free, under what "
                                "you keep free. The move is paused."));
    }

    void stuck()
    {
        const QDateTime landed(QDate(2026, 10, 18), QTime(14, 2), QTimeZone::LocalTime);
        const ErrorWords::Text text = ErrorWords::forStuck(QStringLiteral("Freeware Classics"),
                                                           std::chrono::minutes(38),
                                                           landed,
                                                           std::chrono::minutes(5));
        QCOMPARE(text.headline, QStringLiteral("qBittorrent stopped moving"));
        QCOMPARE(text.line,
                 QStringLiteral("Freeware Classics has been moving for 38 min and nothing has "
                                "landed since 14:02 (at this move's speed it needs %1). "
                                "Restarting qBittorrent usually frees it.")
                     .arg(omaseed::core::Format::eta(300)));
    }

    void leftOut()
    {
        const ErrorWords::Text text = ErrorWords::forLeftOut(2, QStringLiteral("/mnt/fast/games"));
        QCOMPARE(text.headline, QStringLiteral("2 left out"));
        QCOMPARE(text.line,
                 QStringLiteral("/mnt/fast/games already has a file with their file's "
                                "name. qBittorrent would keep that file and report "
                                "the move as done."));
    }

    // Board 47 §4, §E (C25 K22, K23): the engine that moves is named, and Transmission's M8
    // outcome is "replace".
    // C25 K24: a server's lines name its engine; only qBittorrent's point to a log.
    void serverLinesNameTheEngine()
    {
        ErrorWords::Subject subject = server(AuthMode::None, -1);
        subject.engine = QStringLiteral("Transmission");
        const auto line = [&subject](ApiError::Kind kind, const QString &text, int status = 0) {
            return ErrorWords::forServer(ApiError(kind, text, status), subject).line;
        };
        QCOMPARE(line(ApiError::Kind::Network, QStringLiteral("POST rpc: Connection refused")),
                 QStringLiteral("Connection refused at 127.0.0.1:8091. Is Transmission running?"));
        QVERIFY(
            line(ApiError::Kind::Timeout, QStringLiteral("POST rpc: no reply within 8000 ms"))
                .startsWith(QStringLiteral("Transmission is running but hasn't replied for 8 s.")));
        QCOMPARE(line(ApiError::Kind::Server, QStringLiteral("POST rpc: 500"), 500),
                 QStringLiteral("Transmission answered 500."));
        QCOMPARE(line(ApiError::Kind::Parse, QStringLiteral("POST rpc: not JSON")),
                 QStringLiteral("Is 127.0.0.1:8091 Transmission's address?"));
        // The setLocation refusals name who can't create or write there.
        subject.folder = QStringLiteral("/srv/new");
        const ErrorWords::Text create = ErrorWords::forRequest(
            ApiError(ApiError::Kind::Conflict, QStringLiteral("POST torrents/setLocation: x"), 409),
            subject);
        QCOMPARE(create.headline, QStringLiteral("Transmission can't create /srv/new"));
        // No engine named is qBittorrent, as before.
        subject.engine.clear();
        QCOMPARE(line(ApiError::Kind::Server, QStringLiteral("POST x: 500"), 500),
                 QStringLiteral("qBittorrent answered 500; its log may say why."));
    }

    void moveRowsNameTheEngine()
    {
        const ErrorWords::Text failed =
            ErrorWords::forMoveFailure(QStringLiteral("Short Film 07"),
                                       QStringLiteral("/tmp/locked/dest"),
                                       QString(),
                                       QStringLiteral("noAccess"),
                                       QStringLiteral("Permission denied"),
                                       QStringLiteral("Transmission"));
        QCOMPARE(failed.headline, QStringLiteral("Transmission can't write to /tmp/locked/dest"));
        const ErrorWords::Text gone = ErrorWords::forMoveFailure(QStringLiteral("x"),
                                                                 QStringLiteral("/d"),
                                                                 QString(),
                                                                 QStringLiteral("missing"),
                                                                 QStringLiteral("No such file"),
                                                                 QStringLiteral("Transmission"));
        QCOMPARE(gone.headline, QStringLiteral("Transmission can't reach /d"));
        const ErrorWords::Text stuck = ErrorWords::forStuck(QStringLiteral("Arcade Set 18"),
                                                            std::chrono::minutes(12),
                                                            QDateTime(),
                                                            std::chrono::seconds(0),
                                                            QStringLiteral("Transmission"));
        QCOMPARE(stuck.headline, QStringLiteral("Transmission stopped moving"));
        QVERIFY(stuck.line.endsWith(QStringLiteral("Restarting Transmission usually frees it.")));
        const ErrorWords::Text replaced = ErrorWords::forLeftOut(
            1, QStringLiteral("/tmp/fast/games"), QString(), QStringLiteral("Transmission"), true);
        QCOMPARE(replaced.line,
                 QStringLiteral("/tmp/fast/games already has a file with their file's name. "
                                "Transmission would replace that file with theirs."));
        const ErrorWords::Text kept = ErrorWords::forLeftOut(
            1, QStringLiteral("/d"), QStringLiteral("an empty file"), QStringLiteral("Deluge"));
        QCOMPARE(kept.line,
                 QStringLiteral("/d already has a file with their file's name (an empty file). "
                                "Deluge would keep that file and report the move as done."));
    }

    void leftOutSaysWhatIsThere()
    {
        // #161 (a): the size of the file there and whether a torrent owns it.
        QCOMPARE(ErrorWords::whatIsThere(0, false, true, QString()),
                 QStringLiteral("an empty file no torrent owns"));
        QCOMPARE(ErrorWords::whatIsThere(0, true, false, QString()),
                 QStringLiteral("an empty folder"));
        QCOMPARE(ErrorWords::whatIsThere(-1, false, true, QStringLiteral("Feature")),
                 QStringLiteral("Feature owns it"));
        QCOMPARE(ErrorWords::whatIsThere(-1, true, true, QString()),
                 QStringLiteral("no torrent owns it"));
        QCOMPARE(ErrorWords::whatIsThere(5, false, true, QStringLiteral("Feature")),
                 QStringLiteral("a file of 5 B that Feature owns"));
        QVERIFY(ErrorWords::whatIsThere(-1, false, false, QString()).isEmpty());
        const QString sized = ErrorWords::whatIsThere(3000, true, true, QString());
        QVERIFY2(sized.startsWith(QStringLiteral("a folder of ")) &&
                     sized.endsWith(QStringLiteral(" no torrent owns")),
                 qPrintable(sized));
        const ErrorWords::Text text = ErrorWords::forLeftOut(
            1, QStringLiteral("/mnt/slow/movies"), QStringLiteral("an empty file no torrent owns"));
        QCOMPARE(text.headline, QStringLiteral("1 left out"));
        QCOMPARE(text.line,
                 QStringLiteral("/mnt/slow/movies already has a file with their file's name (an "
                                "empty file no torrent owns). qBittorrent would keep that file "
                                "and report the move as done."));
    }

    void addUnsupportedMediaType()
    {
        const ApiError error = ApiError::fromHttpStatus(
            415, QStringLiteral("POST torrents/add: Torrent file is not valid"));
        ErrorWords::Subject subject = server();
        subject.torrent = QStringLiteral("distro.iso");
        const ErrorWords::Text text = ErrorWords::forRequest(error, subject);
        QCOMPARE(text.headline,
                 QStringLiteral("qBittorrent couldn't read the .torrent of distro.iso"));
        QVERIFY(text.details.contains(QStringLiteral("Torrent file is not valid")));
    }

    void addWhileDown()
    {
        const ApiError error(ApiError::Kind::Network,
                             QStringLiteral("POST torrents/add: Connection refused"));
        const ErrorWords::Text text = ErrorWords::forRequest(error, server());
        QCOMPARE(text.headline, QStringLiteral("private didn't take the torrent"));
        QVERIFY(text.line.contains(QStringLiteral("Nothing was added")));
        QVERIFY(!text.line.contains(QStringLiteral("Connection refused")));
    }

    void serverError()
    {
        const ApiError error = ApiError::fromHttpStatus(
            500, QStringLiteral("GET sync/maindata: Internal Server Error"));
        const ErrorWords::Text text = ErrorWords::forServer(error, server());
        QCOMPARE(text.headline, QStringLiteral("private had an internal error"));
        QCOMPARE(text.line, QStringLiteral("qBittorrent answered 500; its log may say why."));
    }

    void cannotParse()
    {
        const ApiError error(ApiError::Kind::Parse,
                             QStringLiteral("GET sync/maindata: illegal value"));
        const ErrorWords::Text text = ErrorWords::forServer(error, server());
        QCOMPARE(text.headline, QStringLiteral("private answered something omaseed can't read"));
        QCOMPARE(text.line, QStringLiteral("Is 127.0.0.1:8091 a qBittorrent Web UI?"));
    }

    void anythingElse()
    {
        const ApiError error = ApiError::fromHttpStatus(
            409,
            QStringLiteral("POST torrents/rename: Error transferring http://x/api/v2/torrents/"
                           "rename - server replied: Conflict"));
        const ErrorWords::Text text = ErrorWords::forRequest(error, server());
        QCOMPARE(text.headline, QStringLiteral("private refused: server replied: Conflict"));
    }

    void retryFigure()
    {
        QCOMPARE(ErrorWords::retryLine(7), QStringLiteral("omaseed tries again in 7 s."));
        QCOMPARE(ErrorWords::retryLine(0), QStringLiteral("omaseed tries again now."));
        QVERIFY(ErrorWords::retryLine(-1).isEmpty());
    }

    void shortReasons()
    {
        QCOMPARE(ErrorWords::shortReason(ApiError(ApiError::Kind::Network, QStringLiteral("x"))),
                 QStringLiteral("unreachable"));
        QCOMPARE(
            ErrorWords::shortReason(ApiError(ApiError::Kind::Unauthorized, QStringLiteral("x"))),
            QStringLiteral("sign-in refused"));
        QVERIFY(ErrorWords::shortReason(ApiError()).isEmpty());
    }

    void guard()
    {
        QCOMPARE(ErrorWords::guard(QStringLiteral("private"), QStringLiteral("p"), false),
                 QStringLiteral("private is unreachable: p waits until it answers"));
        QCOMPARE(ErrorWords::guard(QStringLiteral("private"), QStringLiteral("p"), false, true),
                 QStringLiteral("private isn't answering: p waits until it answers"));
        QCOMPARE(ErrorWords::guard(QStringLiteral("seedbox"), QStringLiteral("d"), true),
                 QStringLiteral("seedbox refused the sign-in: d waits until the login is fixed"));
    }

    // DECISIONS C28: a server of an engine this build doesn't drive (#84, C25 K9).
    void anotherEngine()
    {
        omaseed::core::Server seedbox;
        seedbox.id = QStringLiteral("d-1");
        seedbox.name = QStringLiteral("seedbox");
        seedbox.url = QUrl(QStringLiteral("http://127.0.0.1:8112"));
        seedbox.engine = omaseed::core::EngineKind::Deluge;
        const ErrorWords::Text text = ErrorWords::forEngine(seedbox);
        QCOMPARE(text.headline, QStringLiteral("seedbox is a Deluge server"));
        // C25 K9's words.
        QCOMPARE(text.line,
                 QStringLiteral("omaseed can't drive Deluge yet. This build drives "
                                "qBittorrent, Transmission and Deluge."));
        QCOMPARE(text.kind, QStringLiteral("engine"));
        QVERIFY(text.details.contains(QStringLiteral("deluge")));
        QCOMPARE(text.sentence(),
                 QStringLiteral("seedbox is a Deluge server: omaseed can't drive "
                                "Deluge yet"));
        QCOMPARE(ErrorWords::engineReason(seedbox), QStringLiteral("Deluge server"));
        QCOMPARE(ErrorWords::guardEngine(seedbox, QStringLiteral("p")),
                 QStringLiteral("seedbox is a Deluge server: p does nothing here"));

        // An engine with no name to give, and a server with no name.
        omaseed::core::Server odd = seedbox;
        odd.name.clear();
        odd.engine = omaseed::core::EngineKind::Unknown; // servers.json said `"engine": 3`
        odd.extra.insert(QStringLiteral("engine"), 3);
        QCOMPARE(ErrorWords::forEngine(odd).headline,
                 QStringLiteral("127.0.0.1 isn't a qBittorrent server"));
        QCOMPARE(ErrorWords::engineReason(odd), QStringLiteral("not qBittorrent"));
        // #179: an engine a newer build drives is named as servers.json spells it.
        odd.extra.insert(QStringLiteral("engine"), QStringLiteral("rtorrent"));
        const ErrorWords::Text future = ErrorWords::forEngine(odd);
        QCOMPARE(future.headline, QStringLiteral("127.0.0.1 is a rtorrent server"));
        QCOMPARE(future.line,
                 QStringLiteral("This omaseed doesn't know that engine. A newer omaseed may."));
        QVERIFY(future.details.contains(QStringLiteral("rtorrent")));
    }

    // C25 K8: a Transmission that answered with a version omaseed refuses (E4).
    void aVersionRefused()
    {
        omaseed::core::Server seedbox;
        seedbox.name = QStringLiteral("seedbox");
        seedbox.url = QUrl(QStringLiteral("http://127.0.0.1:9091/transmission/web/"));
        seedbox.engine = omaseed::core::EngineKind::Transmission;
        const ApiError error(ApiError::Kind::Conflict,
                             QStringLiteral("Transmission 4.0.6 is too old: omaseed needs 4.1 or "
                                            "later"));
        const ErrorWords::Text text = ErrorWords::forVersion(seedbox, error);
        QCOMPARE(text.headline, error.message());
        QVERIFY(text.line.contains(QStringLiteral("Update Transmission")));
        QCOMPARE(text.kind, QStringLiteral("engine"));
        QCOMPARE(ErrorWords::versionReason(), QStringLiteral("too old"));
        QCOMPARE(ErrorWords::guardVersion(seedbox, QStringLiteral("p")),
                 QStringLiteral("seedbox's Transmission is too old: p does nothing here"));
    }

    // C25 K10: deluge-web with no daemon reads as a server that is down, and is retried.
    void delugeWebWithoutADaemon()
    {
        ErrorWords::Subject subject = server(AuthMode::Password, 7);
        subject.server = QStringLiteral("nas");
        subject.engine = QStringLiteral("Deluge");
        for (const QString &message :
             {QStringLiteral("web.connected: deluge-web isn't connected to a Deluge daemon"),
              QStringLiteral("web.update_ui: deluge-web isn't connected to a Deluge daemon")}) {
            const ApiError error(ApiError::Kind::Conflict, message);
            QVERIFY(ErrorWords::isNoDaemon(error));
            // As GlobalState keeps it, and serverProblem reads it back.
            QVERIFY(ErrorWords::isNoDaemon(ApiError::fromString(error.toString())));
            const ErrorWords::Text text = ErrorWords::forServer(error, subject);
            QCOMPARE(text.headline, QStringLiteral("nas's deluge-web has no daemon"));
            QVERIFY2(text.line.startsWith(QStringLiteral("deluge-web answers, but no Deluge "
                                                         "daemon is connected to it.")),
                     qPrintable(text.line));
            QVERIFY(text.line.contains(ErrorWords::retryLine(7)));
            QCOMPARE(text.kind, QStringLiteral("unreachable"));
            QCOMPARE(ErrorWords::shortReason(error), QStringLiteral("no daemon"));
        }
        // Any other Conflict is not it (K8's version refusal is one).
        QVERIFY(!ErrorWords::isNoDaemon(
            ApiError(ApiError::Kind::Conflict, QStringLiteral("Deluge 2.0.3 is too old"))));
        QVERIFY(!ErrorWords::isNoDaemon(ApiError(
            ApiError::Kind::Network, QStringLiteral("isn't connected to a Deluge daemon"))));
    }

    void noErrorNoWords()
    {
        QVERIFY(ErrorWords::forServer(ApiError(), server()).headline.isEmpty());
        QVERIFY(ErrorWords::forRequest(ApiError(), server()).headline.isEmpty());
        QVERIFY(ErrorWords::forServer(ApiError(ApiError::Kind::Cancelled, QStringLiteral("x")),
                                      server())
                    .headline.isEmpty());
    }

    // #405: Transmission's and Deluge's errors name the RPC method they answer: it goes in the
    // details, as qBittorrent's request does, never in the sentence.
    void anRpcMethodStaysInTheDetails_data()
    {
        QTest::addColumn<QString>("method");
        QTest::addColumn<QString>("own");
        QTest::newRow("Transmission") << "torrent_add"
                                      << "unrecognized info";
        QTest::newRow("a batch of its calls") << "torrent_add+torrent_add"
                                              << "unrecognized info";
        QTest::newRow("Deluge") << "core.add_torrent_file"
                                << "Unable to add torrent, decoding filedump failed";
        QTest::newRow("a Deluge plugin") << "label.set_torrent"
                                         << "Unknown Label";
        QTest::newRow("no method") << ""
                                   << "labels can't have a comma: a,b";
    }

    void anRpcMethodStaysInTheDetails()
    {
        QFETCH(QString, method);
        QFETCH(QString, own);
        const ApiError error(ApiError::Kind::Conflict,
                             method.isEmpty() ? own : method + QStringLiteral(": ") + own);
        ErrorWords::Subject subject = server();
        subject.engine = QStringLiteral("Transmission");
        const ErrorWords::Text text = ErrorWords::forRequest(error, subject);
        QCOMPARE(text.headline, QStringLiteral("private refused: ") + own);
        QCOMPARE(text.details,
                 QStringLiteral("conflict · ") +
                     (method.isEmpty() ? QString() : method + QStringLiteral(" · ")) + own +
                     QStringLiteral(" · 127.0.0.1:8091"));
        // The server's own problem too, and its line doesn't name the call either.
        const ErrorWords::Text lost = ErrorWords::forServer(error, subject);
        QCOMPARE(lost.headline, text.headline);
        QCOMPARE(lost.line, QString());
    }
};

QTEST_GUILESS_MAIN(TestErrorWords)
#include "tst_errorwords.moc"
