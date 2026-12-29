#pragma once

// ErrorWords — the one table of plain words for what went wrong (docs/33 §10, D23; DECISIONS
// C12). An `ApiError` and what it was about (the server's name and address, a torrent, a
// folder) become a headline that names the subject, one line on what omaseed does next or
// what to change, and the technical text for "details". The API's and Qt's own words only
// ever reach the details.
//
// Per request where it is known (setLocation's 400/403/409, add's 415), per kind otherwise:
//
// - connection refused (docs/44 D11, red): "NAME is unreachable" / "Connection refused at
//   ADDRESS. Is qBittorrent running?"; no route: "No route to ADDRESS. …"
// - host not found (red, as nothing is there): "NAME couldn't be found" / "ADDRESS doesn't
//   resolve on this computer."
// - timeout (docs/44 W1, yellow): "NAME isn't answering" / "qBittorrent is running but hasn't
//   replied for N s. It may be busy writing to its disk. omaseed keeps asking."; while the
//   default save folder's drive is measured saturated (DECISIONS C60 BZ7, `busyFolder`): "NAME
//   isn't answering · busy writing to FOLDER" / "qBittorrent is running but hasn't replied for
//   N s. omaseed keeps asking." (BZ7 b.: the headline names the drive once); read without the
//   headline (`lineAlone`, status's problem): "… It is busy writing to FOLDER. …"
// - certificate: Q27's words / review it in Settings › Servers
// - a redirect (C84): "NAME redirects to ADDRESS" / "omaseed doesn't follow it. Change the
//   server's address to ADDRESS." (the same host over https), else "… Check the server's
//   address."
// - 401, a sign-in: "NAME refused the sign-in" / credentialRefusedText, in a sentence
// - 403: "NAME refused omaseed" / banned, or too many failed sign-ins
// - setLocation (C15 M19): 400 "No folder given"; 409 "qBittorrent can't create FOLDER";
//   403 about the folder "qBittorrent can't write to FOLDER", never a sign-in word
// - 415 on add: "qBittorrent couldn't read the .torrent of TORRENT"
// - 5xx: "NAME had an internal error" / "qBittorrent answered N; its log may say why."
// - can't parse: "NAME answered something omaseed can't read"
// - anything else: "NAME refused: <qBittorrent's own text>"
//
// A move made by a job (board 42 §8) has its own rows: a failure from the log (forMoveFailure),
// a drive nearly full (forNearlyFull), a stuck queue (forStuck), torrents left out (forLeftOut).
//
// A server sheet's test has its own rows (forTest, docs/33 N5): no retry, what to check.
//
// A server's problem adds the retry (`retryLine`): one figure, the engine's countdown, read
// by the window's notice and the desktop notice alike (Q16). The look of the notice that
// carries these words is board 35's; the words are this table's.
//
// Pure Qt Core, no QML; `tst_errorwords` has a row per line of the table.

#include "core/ApiError.hpp"
#include "core/Server.hpp"

#include <QDateTime>
#include <QString>
#include <QVariantMap>

#include <chrono>

namespace omaseed::core {

class ErrorWords
{
public:
    /// What the error is about. Only the fields a row needs are read.
    struct Subject
    {
        /// The server's name ("private"); its address when it has none.
        QString server;
        /// "127.0.0.1:8091", for the line and the details.
        QString address;
        AuthMode authMode = AuthMode::None;
        /// The certificate trusted for the server (CertificatePin), for Q27's words.
        QString pinnedCertificate;
        /// What is left of the engine's retry, in seconds: > 0 a countdown, 0 "now", < 0 no
        /// retry to speak of (an action, a refused sign-in).
        int retrySeconds = -1;
        /// docs/44 W1: how long a server that times out has gone without a reply, in
        /// seconds; < 0 unknown (the timeout's own figure is used).
        int silentSeconds = -1;
        /// The torrent a request was about ("Field Recordings Vol. 3"), or empty.
        QString torrent;
        /// setLocation's destination folder, or empty.
        QString folder;
        /// The server's engine by name ("Transmission"), who the lines say is running, busy or
        /// can't do something (C25 K24); "" is qBittorrent.
        QString engine;
        /// DECISIONS C60 BZ7: the drive (its folder) under the server's default save folder,
        /// when BZ2 calls it saturated; empty otherwise. Only a timeout's words read it.
        QString busyFolder;
        /// How busy that drive is, for the dim line ("FOLDER 99 % busy").
        int busyPercent = 0;
        /// The line is read without the headline (status's problem for agents): a BZ7 line
        /// then names the drive itself (C60 BZ7 b.); under the headline it doesn't repeat it.
        bool lineAlone = false;
    };

    /// The words, as plain data.
    struct Text
    {
        QString headline;
        QString line;
        QString details;
        /// "waiting" (a timeout: there, but not answering; yellow), "unreachable" (refused, no
        /// route, can't be found; red), both retried by the engine (docs/44 D11); "down" (an
        /// add the server stopped answering in the middle of), "refused" (the sign-in),
        /// "banned" (403), "certificate", "server" (5xx), "parse", "request" (an action
        /// refused).
        QString kind;

        /// The footer's one sentence: "Field Recordings wasn't moved: qBittorrent can't
        /// create or write /proc/omaseed".
        QString sentence() const;
        /// {headline, line, details, kind, sentence} for QML.
        QVariantMap toMap() const;
    };

    /// A server's own problem (the sync failed): the headline names the server, the line says
    /// what omaseed does next.
    static Text forServer(const ApiError &error, const Subject &subject);
    /// An action that failed (a request about a torrent, an add): per request where it is
    /// known, else per kind.
    static Text forRequest(const ApiError &error, const Subject &subject);
    /// Several torrents added at once and `missing` of the `asked` not taken (#380): "TORRENT
    /// wasn't added", or "Not added: 2 of 5 torrents" when there are more or `subject` names
    /// none / "NAME refused: <its own text>. The rest are on NAME.", or "qBittorrent doesn't
    /// say why. …" when `why` is no error.
    static Text forAddedInPart(int missing, int asked, const ApiError &why, const Subject &subject);
    /// A server sheet's test that failed (docs/33 N5, docs/35 N7): a test is asked once, so
    /// nothing is retried and the line says what to check. Nothing answering at the address:
    /// "Nothing answered at ADDRESS" / "Check the address and port, and that qBittorrent's Web
    /// UI is on (Tools › Options › Web UI)."; a timeout: "NAME isn't answering" / "It took the
    /// connection but didn't reply in N s. Test again in a moment."; the rest as forServer()
    /// words them, without a retry. A refused sign-in or certificate keeps `refusedText`
    /// (credentialRefusedText, certificateRefusedText) as its line.
    static Text
    forTest(const ApiError &error, const Subject &subject, const QString &refusedText = QString());

    /// "omaseed tries again in 7 s." / "omaseed tries again now."; empty for < 0.
    static QString retryLine(int seconds);
    /// docs/44 W1: "waiting · 18 s", what a timeout shows where a countdown would be.
    static QString waitingLine(int seconds);
    /// C60 BZ7: the same, with the saturated drive: "waiting · 24 s · /data/archive 99 % busy";
    /// waitingLine(seconds) when `folder` is empty.
    static QString waitingLine(int seconds, const QString &folder, int busyPercent);
    /// The short reason a server row prints for its last failed try: "unreachable", "not
    /// found", "not answering" (docs/44 D11), "sign-in refused", "certificate refused",
    /// "redirected", "refused omaseed", "internal error", "unreadable answer", "no daemon"
    /// (C25 K10), "error".
    static QString shortReason(const ApiError &error);
    /// "network error · GET sync/maindata · Connection refused · 127.0.0.1:8091": the kind
    /// (and status), the request, the API's or Qt's own text, the address.
    static QString details(const ApiError &error, const QString &address = QString());
    /// "GET sync/maindata", the request the error names, or the RPC method on Transmission and
    /// Deluge ("torrent_add", "core.add_torrent_file"); empty when it names none.
    static QString request(const ApiError &error);
    /// The read-only guard (D23): the key it stops says so. "private is unreachable: p waits
    /// until it answers" / "private refused the sign-in: p waits until the login is fixed";
    /// `waiting` (a timeout, docs/44 D11): "private isn't answering: p waits until it
    /// answers".
    static QString
    guard(const QString &server, const QString &key, bool refused, bool waiting = false);
    /// DECISIONS C28: a server an engines build (#84) recorded with another engine, listed
    /// but never connected to. "NAME is a Transmission server" / "omaseed can't drive
    /// Transmission yet. This build drives qBittorrent." (C25 K9); an engine this build doesn't
    /// know (#179): "This omaseed doesn't know that engine. A newer omaseed may."; kind
    /// "engine" (red: it needs you, nothing retries).
    static Text forEngine(const Server &server);
    /// Its short reason, for a server row and the menu: "Transmission server"; "not
    /// qBittorrent" when the engine has no name.
    static QString engineReason(const Server &server);
    /// The read-only guard for it: "seedbox is a Transmission server: p does nothing here".
    static QString guardEngine(const Server &server, const QString &key);
    /// C25 K8: a server whose engine answered with a version omaseed refuses (the probe's
    /// Conflict, its message EngineKind's sentence). "Transmission 4.0.6 is too old: omaseed
    /// needs 4.1 or later" / what to do about it (EngineSupport::advice); kind "engine" (red:
    /// it needs you, nothing retries).
    static Text forVersion(const Server &server, const ApiError &error);
    /// Its short reason, for a server row and the menu: "too old".
    static QString versionReason();
    /// The read-only guard for it: "seedbox's Transmission is too old: p does nothing here".
    static QString guardVersion(const Server &server, const QString &key);
    /// True when the error is a refused sign-in (401, or 403 to a key or to no credential).
    static bool isRefusedSignIn(const ApiError &error, AuthMode mode);
    /// C25 K10: deluge-web answered, signed in, and has no Deluge daemon behind it
    /// (DelugeEngine's Conflict, at the probe or a poll). Read as a server that is down: "NAME's
    /// deluge-web has no daemon", retried (C12), with kind "unreachable".
    static bool isNoDaemon(const ApiError &error);

    // ---- a move made by a job (C15, board 42 §8) ---------------------------------------

    /// A torrent of the job that qBittorrent logged as not moved (it answered 200 first).
    /// `causeKey` is TorrentProblem's (noAccess, readOnly, diskFull…), `reason` libtorrent's
    /// own text, `drive` the destination's mount point when known (for "is full").
    /// `engine` names who can't write or reach ("Transmission can't write to FOLDER", board
    /// 47 §4); qBittorrent when empty.
    static Text forMoveFailure(const QString &torrent,
                               const QString &folder,
                               const QString &drive,
                               const QString &causeKey,
                               const QString &reason,
                               const QString &engine = QString());
    /// The job paused itself before a send: `torrent` would leave `drive` under the low-disk
    /// threshold.
    static Text forNearlyFull(const QString &torrent, const QString &drive, qint64 freeAfter);
    /// M14: nothing landed for too long. `moving` is how long `torrent` has been moving,
    /// `lastLanded` when the last torrent landed (invalid: none yet), `expected` the time it
    /// should have taken.
    static Text forStuck(const QString &torrent,
                         std::chrono::seconds moving,
                         const QDateTime &lastLanded,
                         std::chrono::seconds expected,
                         const QString &engine = QString());
    /// M8: `count` torrents left out because `folder` already has a file with their file's
    /// name. `there`, when given, says what that is (whatIsThere()), in brackets.
    /// `engine` names who would keep it, or with `replaces` replace it (Transmission, C25
    /// K23: "Transmission would replace that file with theirs").
    static Text forLeftOut(int count,
                           const QString &folder,
                           const QString &there = QString(),
                           const QString &engine = QString(),
                           bool replaces = false);
    /// #161 (a): what is at a left-out torrent's target, "an empty file no torrent owns", "a
    /// folder of 1.2 GB that NAME owns". `bytes` -1 is unknown, `folder` whether it is one;
    /// `ownerKnown` false says nothing of whose it is, else `owner` names it (empty: none).
    /// Empty when there is nothing to say.
    static QString whatIsThere(qint64 bytes, bool folder, bool ownerKnown, const QString &owner);
};

} // namespace omaseed::core
