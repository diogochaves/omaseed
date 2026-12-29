// App's add flow (spec §3 Fig. 5 and Fig. 10): what was pasted, dropped, picked or handed over,
// the duplicate test, the add itself and what follows it, and a magnet's files before the add
// (docs/29). Kept out of App.cpp so it reads as one piece; the declarations are App.hpp's
// "T4.2: add flow" block.
#include "ui/app/App.hpp"

#include "core/CategoryGuess.hpp"
#include "core/Format.hpp"
#include "core/MagnetLink.hpp"
#include "core/MetadataLookup.hpp"
#include "core/PrivateTrackers.hpp"
#include "core/ProgramCheck.hpp"
#include "core/TorrentFile.hpp"
#include "core/TorrentFolderScan.hpp"
#include "core/TorrentShapes.hpp"
#include "core/engines/qbt/QbtEngine.hpp"
#include "core/engines/qbt/QbtTranslate.hpp"
#include "integration/Xdg.hpp"
#include "ui/app/AppHelpers.hpp"
#include "ui/app/DemoData.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QDebug>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <utility>

using namespace omaseed::core;

namespace omaseed::app {

// --- T4.2: add flow -----------------------------------------------------------------------------
// The add sheet's whole server-facing half (spec §3 Fig. 5 and Fig. 10). Parsing is local and
// never blocks the GUI thread for a .torrent; the add goes through the engine's addUrls / addFile;
// the duplicate test reads the model that is already in memory.

namespace {

/// The last path segment of an http(s) URL, percent-decoded: what Fig. 5's subtitle shows for
/// a URL, since nothing is parsed for one until the server has fetched it.
QString urlDisplayName(const QString &text)
{
    const QUrl url(text);
    const QString path = url.path();
    const int slash = path.lastIndexOf(QLatin1Char('/'));
    const QString last = slash >= 0 ? path.mid(slash + 1) : path;
    return last.isEmpty() ? url.host() : QUrl::fromPercentEncoding(last.toUtf8());
}

ContentLayout contentLayoutFrom(const QString &name)
{
    if (name == QLatin1String("Subfolder"))
        return ContentLayout::Subfolder;
    if (name == QLatin1String("NoSubfolder"))
        return ContentLayout::NoSubfolder;
    return ContentLayout::Original;
}

} // namespace

namespace {

/// DECISIONS C47 I15: the facts About this torrent shows that every source knows: the trackers
/// (their count, and each host once, in order) and the hash (its kind, and the one shown: v1,
/// else v2). `hasV1` says whether the torrent has v1 metadata, which a v2-only one lacks even
/// with an SHA-1 of its info bytes.
QVariantMap aboutBasics(const QStringList &trackers,
                        const QString &infoHashV1,
                        const QString &infoHashV2,
                        bool hasV1)
{
    QStringList hosts;
    for (const QString &tracker : trackers) {
        const QString host = QUrl(tracker).host();
        const QString shown = host.isEmpty() ? tracker : host;
        if (!shown.isEmpty() && !hosts.contains(shown))
            hosts.append(shown);
    }
    const bool hasV2 = !infoHashV2.isEmpty();
    const QString kind = !hasV2  ? QStringLiteral("v1")
                         : hasV1 ? QStringLiteral("hybrid")
                                 : QStringLiteral("v2");
    return QVariantMap{
        {QStringLiteral("trackers"), hosts},
        {QStringLiteral("trackerCount"), int(trackers.size())},
        {QStringLiteral("hashKind"), kind},
        {QStringLiteral("infoHash"), hasV1 || !hasV2 ? infoHashV1 : infoHashV2},
    };
}

/// The pieces row's facts: "1 624 × 8 MiB" (Format::pieceLayout, as details says it).
void addAboutPieces(QVariantMap &about, qint64 pieceCount, qint64 pieceLength)
{
    if (pieceCount <= 0 || pieceLength <= 0)
        return;
    about[QStringLiteral("pieceCount")] = pieceCount;
    about[QStringLiteral("pieceLength")] = pieceLength;
    about[QStringLiteral("piecesText")] = Format::pieceLayout(int(pieceCount), pieceLength);
}

} // namespace

QVariantMap App::parseAddable(const QString &textIn)
{
    const QString text = textIn.trimmed();

    QVariantMap map{
        {QStringLiteral("kind"), QStringLiteral("none")},
        {QStringLiteral("valid"), false},
        {QStringLiteral("pending"), false},
        {QStringLiteral("name"), QString()},
        {QStringLiteral("sizeText"), QString()},
        {QStringLiteral("infoHashV1"), QString()},
        {QStringLiteral("infoHashV2"), QString()},
        {QStringLiteral("value"), text},
        {QStringLiteral("token"), QString()},
        {QStringLiteral("error"), QString()},
    };
    if (text.isEmpty())
        return map;

    const integration::Addable addable =
        integration::Xdg::parseAddable(text, integration::Xdg::BareHash::Take);
    switch (addable.kind) {
    case integration::Addable::Kind::Magnet:
    case integration::Addable::Kind::InfoHash: {
        // #147: a bare info hash is added as the magnet it stands for, and says so.
        const bool bareHash = addable.kind == integration::Addable::Kind::InfoHash;
        const MagnetLink link =
            bareHash ? MagnetLink::fromInfoHash(addable.value) : MagnetLink::parse(addable.value);
        map[QStringLiteral("kind")] = QStringLiteral("magnet");
        map[QStringLiteral("value")] = bareHash ? link.toString() : addable.value;
        map[QStringLiteral("bareHash")] = bareHash;
        if (!link.isValid()) {
            map[QStringLiteral("error")] = tr("this magnet link carries no info hash");
            return map;
        }
        map[QStringLiteral("valid")] = true;
        map[QStringLiteral("infoHashV1")] = link.infoHashV1;
        map[QStringLiteral("infoHashV2")] = link.infoHashV2;
        // Nothing but a v2 hash names it with that hash.
        map[QStringLiteral("name")] = !link.displayName.isEmpty()  ? link.displayName
                                      : !link.infoHashV1.isEmpty() ? link.infoHashV1
                                                                   : link.infoHashV2;
        if (link.exactLength > 0) {
            map[QStringLiteral("sizeText")] = Format::size(link.exactLength);
            map[QStringLiteral("totalSize")] = link.exactLength;
        }
        map[QStringLiteral("trackers")] = link.trackers;
        map[QStringLiteral("isPrivate")] = false;
        // DECISIONS C47 I15: a magnet's About is its link's trackers and hash until the list
        // arrives; whether it is private is not known yet, so that row is left out.
        map[QStringLiteral("about")] = aboutBasics(
            link.trackers, link.infoHashV1, link.infoHashV2, !link.infoHashV1.isEmpty());
        return map;
    }
    case integration::Addable::Kind::HttpUrl:
        map[QStringLiteral("kind")] = QStringLiteral("url");
        map[QStringLiteral("valid")] = true;
        map[QStringLiteral("value")] = addable.value;
        map[QStringLiteral("name")] = urlDisplayName(addable.value);
        return map;
    case integration::Addable::Kind::TorrentFile: {
        const QString token =
            QStringLiteral("file-%1").arg(++m_nextAddableToken, 4, 10, QLatin1Char('0'));
        map[QStringLiteral("kind")] = QStringLiteral("file");
        map[QStringLiteral("value")] = addable.value;
        map[QStringLiteral("token")] = token;
        map[QStringLiteral("pending")] = true;
        map[QStringLiteral("name")] = QFileInfo(addable.value).fileName();
        // Read and parsed off the GUI thread; a file that cannot be read comes back through
        // addableParsed with its error, like one that does not parse.
        parseTorrentInBackground(
            token, QFileInfo(addable.value).fileName(), addable.value, addable.value, QByteArray());
        return map;
    }
    case integration::Addable::Kind::None:
        break;
    }

    map[QStringLiteral("error")] = tr("not a magnet link, a URL or a .torrent file");
    return map;
}

QVariantMap App::torrentFileMap(const QString &token,
                                const QString &fileName,
                                const QString &value,
                                const TorrentFile &parsed,
                                const QString &error)
{
    QVariantMap map{
        {QStringLiteral("kind"), QStringLiteral("file")},
        {QStringLiteral("valid"), false},
        {QStringLiteral("pending"), false},
        {QStringLiteral("name"), fileName},
        {QStringLiteral("sizeText"), QString()},
        {QStringLiteral("infoHashV1"), QString()},
        {QStringLiteral("infoHashV2"), QString()},
        {QStringLiteral("value"), value},
        {QStringLiteral("token"), token},
        {QStringLiteral("error"), QString()},
        {QStringLiteral("fileCount"), 0},
    };

    if (!parsed.isValid()) {
        map[QStringLiteral("error")] = error.isEmpty() ? tr("this file is not a .torrent") : error;
        return map;
    }
    map[QStringLiteral("valid")] = true;
    map[QStringLiteral("name")] = parsed.name;
    map[QStringLiteral("sizeText")] = Format::size(parsed.totalSize);
    map[QStringLiteral("totalSize")] = parsed.totalSize;
    map[QStringLiteral("trackers")] = parsed.trackers();
    map[QStringLiteral("isPrivate")] = parsed.isPrivate;
    map[QStringLiteral("infoHashV1")] = parsed.infoHashV1;
    map[QStringLiteral("infoHashV2")] = parsed.infoHashV2;
    // Its v1 hash above is only the info's SHA-1, which finds nothing.
    map[QStringLiteral("v2Only")] = parsed.isV2Only();
    map[QStringLiteral("padsRepeat")] = TorrentShapes::of(parsed).padsRepeat;
    map[QStringLiteral("fileCount")] = int(parsed.files.size());
    // DECISIONS C57 AX11: a batch row marks "a program inside" when AX2 would speak, every
    // file ticked as the add window opens them (AX4).
    map[QStringLiteral("programInside")] =
        ProgramCheck::check(
            parsed.files, FileKinds::classify(parsed.files), QList<bool>(parsed.files.size(), true))
            .speaks;

    // DECISIONS C47 I15: everything a .torrent says about itself. A fact it leaves out has no
    // key (its row is left out); the comment is always there, empty for "none".
    QVariantMap about =
        aboutBasics(parsed.trackers(), parsed.infoHashV1, parsed.infoHashV2, parsed.hasV1());
    about[QStringLiteral("isPrivate")] = parsed.isPrivate;
    if (!parsed.createdBy.isEmpty())
        about[QStringLiteral("createdBy")] = parsed.createdBy;
    if (parsed.creationDate > 0) {
        about[QStringLiteral("creationDate")] = parsed.creationDate;
        about[QStringLiteral("createdOn")] =
            Format::relativeTime(QDateTime::fromSecsSinceEpoch(parsed.creationDate));
    }
    about[QStringLiteral("comment")] = parsed.comment;
    addAboutPieces(about, parsed.pieceCount, parsed.pieceLength);
    map[QStringLiteral("about")] = about;
    return map;
}

namespace {

/// Bigger than any real .torrent (qBittorrent itself refuses past 100 MiB); a guard against
/// reading a huge file someone named `.torrent` into memory.
constexpr qint64 kMaxTorrentFileBytes = 100 * 1024 * 1024;

/// How many parsed .torrent files are kept once no sheet holds them.
constexpr int kMaxPendingTorrentFiles = 64;

std::atomic<QThread *> s_lastTorrentParseThread{nullptr};

} // namespace

void App::rememberTorrentFile(const QString &token, const PendingTorrentFile &file)
{
    m_pendingTorrentFiles.insert(token, file);
    m_pendingTorrentOrder.removeAll(token);
    m_pendingTorrentOrder.append(token);
    trimTorrentFiles();
}

void App::holdTorrentFiles(AddFilesModel *files, const QStringList &tokens)
{
    const qsizetype held = m_heldTorrentFiles.value(files).size();
    m_heldTorrentFiles.insert(files, QSet<QString>(tokens.cbegin(), tokens.cend()));
    if (tokens.size() < held)
        trimTorrentFiles();
}

void App::trimTorrentFiles()
{
    // Every parse (typed, dropped, picked, then abandoned) used to stay for the life of the
    // process. Only the most recent ones do, and what an open sheet holds: a batch of several
    // hundred lost its first ones (#390).
    qsizetype loose = 0;
    for (qsizetype i = m_pendingTorrentOrder.size() - 1; i >= 0; --i) {
        const QString token = m_pendingTorrentOrder.at(i);
        const bool held =
            std::any_of(m_heldTorrentFiles.cbegin(),
                        m_heldTorrentFiles.cend(),
                        [&token](const QSet<QString> &of) { return of.contains(token); });
        if (!held && ++loose > kMaxPendingTorrentFiles) {
            m_pendingTorrentFiles.remove(token);
            m_pendingTorrentOrder.removeAt(i);
        }
    }
}

void App::forgetTorrentFile(const QString &token)
{
    m_pendingTorrentFiles.remove(token);
    m_pendingTorrentOrder.removeAll(token);
}

int App::pendingTorrentFileCount() const
{
    return m_pendingTorrentFiles.size();
}

QThread *App::lastTorrentParseThread()
{
    return s_lastTorrentParseThread.load();
}

void App::parseTorrentInBackground(const QString &token,
                                   const QString &fileName,
                                   const QString &value,
                                   const QString &path,
                                   const QByteArray &bytesIn)
{
    // Reading, bencode and the SHA-1/SHA-256 of the info dict all run on the pool (plan §4
    // T4.2). QThreadPool rather than QtConcurrent so omaseed-app keeps its current link line.
    // The worker touches nothing of App's: it hops back through the application object,
    // which outlives every App, and only there is the QPointer to App read.
    QPointer<App> self(this);
    QThreadPool::globalInstance()->start([self, token, fileName, value, path, bytesIn]() {
        QByteArray bytes = bytesIn;
        QString error;
        TorrentFile parsed;
        if (!path.isEmpty()) {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly))
                error = tr("cannot read %1").arg(path);
            else if (file.size() > kMaxTorrentFileBytes)
                error = tr("%1 is too large to be a .torrent").arg(path);
            else
                bytes = file.readAll();
        }
        if (error.isEmpty())
            parsed = TorrentFile::parse(bytes, &error);
        s_lastTorrentParseThread.store(QThread::currentThread());

        QCoreApplication *application = QCoreApplication::instance();
        if (!application)
            return;
        QMetaObject::invokeMethod(
            application,
            [self, token, fileName, value, bytes, parsed, error]() {
                if (self.isNull())
                    return;
                const QVariantMap map = torrentFileMap(token, fileName, value, parsed, error);
                if (parsed.isValid())
                    self->rememberTorrentFile(token,
                                              PendingTorrentFile{fileName,
                                                                 bytes,
                                                                 parsed.files,
                                                                 parsed.torrentId(),
                                                                 parsed.name,
                                                                 parsed.multiFile,
                                                                 parsed.pieceLength,
                                                                 parsed.numbers});
                Q_EMIT self->addableParsed(map);
            },
            Qt::QueuedConnection);
    });
}

void App::pickTorrentFile()
{
    // The portal's chooser, not a widget window of ours: main() selects Qt's
    // xdgdesktopportal platform theme, which serves QFileDialog's static pickers.
    QFileDialog::getOpenFileContent(
        tr("Torrent files (*.torrent);;All files (*)"),
        [this](const QString &fileName, const QByteArray &bytes) {
            if (fileName.isEmpty())
                return; // cancelled
            const QString token =
                QStringLiteral("file-%1").arg(++m_nextAddableToken, 4, 10, QLatin1Char('0'));
            parseTorrentInBackground(token, fileName, fileName, QString(), bytes);
        });
}

QStringList App::pickTorrentFiles()
{
    QFileDialog dialog(
        nullptr, tr("Choose torrents"), QString(), tr("Torrent files (*.torrent);;All files (*)"));
    dialog.setFileMode(QFileDialog::ExistingFiles);
    return runPicker(dialog, m_dialogParent);
}

QStringList App::splitAddables(const QString &text) const
{
    // A magnet glued to the one before it ("…&dn=a" + "magnet:?xt=…") starts a new one.
    static const QRegularExpression glued(QStringLiteral("(?<=\\S)(?=magnet:\\?)"),
                                          QRegularExpression::CaseInsensitiveOption);
    QString spaced = text;
    spaced.replace(glued, QStringLiteral(" "));
    QStringList sources;
    for (const integration::Addable &addable :
         integration::Xdg::parseAddableList(spaced, integration::Xdg::BareHash::Take))
        sources.append(addable.value);
    return sources;
}

QVariantMap App::findDuplicate(const QString &hashV1, const QString &hashV2) const
{
    const auto lower = [](const QString &hash) { return hash.trimmed().toLower(); };
    const QString v1 = lower(hashV1);
    const QString v2 = lower(hashV2);
    if (v1.isEmpty() && v2.isEmpty())
        return QVariantMap();

    TorrentModel *model = torrents();
    for (const QString &candidate : {v1, v2}) {
        if (!candidate.isEmpty() && model->indexOfHash(candidate) >= 0)
            return torrentRow(candidate);
    }
    // A torrent with a v2 hash is keyed by that hash cut to 40 characters, not by its v1 hash,
    // so anything the key misses is looked up in the rows' own infohash fields.
    const QString id = TorrentFile::torrentIdFor(v1, v2);
    if (model->indexOfHash(id) >= 0)
        return torrentRow(id);
    // Read from the rows themselves: a batch asks this for every torrent it holds each time one
    // of them is read, and a role at a time held the window for seconds (#390).
    const auto is = [](const QString &a, const QString &b) {
        return !b.isEmpty() && a.size() == b.size() && a.compare(b, Qt::CaseInsensitive) == 0;
    };
    for (int row = 0; row < model->count(); ++row) {
        const Torrent &torrent = model->torrentAt(row);
        if (is(torrent.infohashV1, v1) || is(torrent.infohashV2, v1) ||
            is(torrent.infohashV1, v2) || is(torrent.infohashV2, v2))
            return torrentRow(torrent.hash);
    }
    return QVariantMap();
}

AddOptions App::addOptionsFrom(const QVariantMap &request) const
{
    AddOptions options;

    const QString category = request.value(QStringLiteral("category")).toString();
    if (!category.isEmpty())
        options.category = category;

    const QStringList tags = request.value(QStringLiteral("tags")).toStringList();
    if (!tags.isEmpty())
        options.tags = tags;

    const QString savePath = request.value(QStringLiteral("savePath")).toString();
    if (!savePath.isEmpty())
        options.savePath = savePath;

    if (request.contains(QStringLiteral("autoTMM")))
        options.autoManagement = request.value(QStringLiteral("autoTMM")).toBool();

    if (request.value(QStringLiteral("stopped")).toBool())
        options.stopped = true;
    if (request.value(QStringLiteral("skipChecking")).toBool())
        options.skipChecking = true; // the engine spells it for its version (seedMode, 2.16)
    if (request.value(QStringLiteral("sequentialDownload")).toBool())
        options.sequentialDownload = true;

    const QString layout = request.value(QStringLiteral("contentLayout")).toString();
    if (!layout.isEmpty())
        options.contentLayout = contentLayoutFrom(layout);

    const qint64 upLimitKb = request.value(QStringLiteral("upLimitKb")).toLongLong();
    if (upLimitKb > 0)
        options.upLimit = upLimitKb * 1024;
    const qint64 dlLimitKb = request.value(QStringLiteral("dlLimitKb")).toLongLong();
    if (dlLimitKb > 0)
        options.dlLimit = dlLimitKb * 1024;

    const QString rename = request.value(QStringLiteral("rename")).toString().trimmed();
    if (!rename.isEmpty() && rename != request.value(QStringLiteral("name")).toString())
        options.rename = rename;

    if (request.value(QStringLiteral("firstLastPiecePrio")).toBool())
        options.firstLastPiece = true;

    // DECISIONS C26 SR9: a search result's link to a .torrent is fetched through its plugin.
    const QString downloader = request.value(QStringLiteral("downloader")).toString();
    if (!downloader.isEmpty() &&
        request.value(QStringLiteral("kind")).toString() == QLatin1String("url"))
        options.downloader = downloader;

    // DECISIONS C47 I9: past the server's temp folder, or (Deluge) through it to Save to.
    applyTempFolder(options, request);
    return options;
}

namespace {

/// `request` with what goes on after its add in the engine's own numbers (#386, DECISIONS C73):
/// its file choices and the file its renames start from. The sheet leaves the padding out.
QVariantMap inEngineNumbers(QVariantMap request, const FileNumbers &numbers)
{
    if (!numbers.padded())
        return request;
    const QString choices = QStringLiteral("filePriorities");
    if (request.contains(choices))
        request[choices] = numbers.toListed(request.value(choices).toList());
    QVariantMap anchor = request.value(QStringLiteral("renameAnchor")).toMap();
    if (!anchor.isEmpty()) {
        const QString index = QStringLiteral("index");
        anchor[index] = numbers.toListed(anchor.value(index).toInt());
        request[QStringLiteral("renameAnchor")] = anchor;
    }
    return request;
}

} // namespace

void App::addTorrent(const QVariantMap &request)
{
    if (request.contains(QStringLiteral("items"))) {
        addBatch(request);
        return;
    }
    // #146 (C27 CR9): the site's copy replaces the torrent made here, which goes first, its
    // files kept.
    const QString replaceHash = request.value(QStringLiteral("replaceHash")).toString();
    if (!replaceHash.isEmpty() && !m_demoMode && m_hasServer) {
        QVariantMap next = request;
        next.remove(QStringLiteral("replaceHash"));
        m_client->remove({replaceHash}, false)
            ->then(this, [this, next](const Result<Done> &result) {
                if (result.isError()) {
                    failAdd(result.error(), next);
                    return;
                }
                addTorrent(next);
            });
        return;
    }
    const QString kind = request.value(QStringLiteral("kind")).toString();
    const QString value = request.value(QStringLiteral("value")).toString();
    const QString token = request.value(QStringLiteral("token")).toString();
    // The key the new row will have in maindata, which is what the cursor and QML look for.
    const QString hash =
        TorrentFile::torrentIdFor(request.value(QStringLiteral("infoHashV1")).toString(),
                                  request.value(QStringLiteral("infoHashV2")).toString());

    if (kind != QLatin1String("magnet") && kind != QLatin1String("url") &&
        kind != QLatin1String("file")) {
        finishAdd(request, false, tr("nothing to add"), QString());
        return;
    }

    // A parsed .torrent, or a magnet or link whose metadata the lookup brought (docs/29 F2):
    // the sheet then has a file list, its choices and its renames.
    const bool isFile = kind == QLatin1String("file");
    const bool hasList = !token.isEmpty();

    // #67: the sheet refused such a name when it was typed, but Save to may have changed
    // since. qBittorrent would replace the file without a word (#64).
    if (hasList) {
        const QString taken = addRenameTaken(request);
        if (!taken.isEmpty()) {
            finishAdd(request, false, tr("%1 already exists on disk").arg(taken), QString());
            return;
        }
    }

    if (m_demoMode) {
        qInfo().noquote() << QStringLiteral("demo: would add %1 (%2)").arg(value, kind);
        finishAdd(request, true, QString(), hash);
        noticeAdds(request, {hash});
        return;
    }
    if (!m_hasServer) {
        finishAdd(request, false, tr("no server is configured"), QString());
        return;
    }

    if (!isFile && !hasList && holdAddForLookup(request))
        return;

    AddOptions options = addOptionsFrom(request);

    const QVariantList filePriorities =
        hasList ? request.value(QStringLiteral("filePriorities")).toList() : QVariantList();
    const bool customised = !AddFilesModel::priorityGroups(filePriorities).isEmpty();
    // M18: the Web API's add takes no per-file names; they go on afterwards, stopped.
    const QVariantList renames =
        hasList ? request.value(QStringLiteral("fileRenames")).toList() : QVariantList();
    // What the steps after the add need: their file numbers are the engine's.
    const QVariantMap after = inEngineNumbers(
        request,
        m_features.countsPadding ? m_pendingTorrentFiles.value(token).numbers : FileNumbers());
    const QVariantMap renameAnchor = after.value(QStringLiteral("renameAnchor")).toMap();
    const bool withRenames = !renames.isEmpty();
    const bool keepStopped = request.value(QStringLiteral("stopped")).toBool();
    // docs/11 D1: a file upload takes no file priorities ("Cannot specify filePriorities
    // when uploading torrent files", 5.2), so the choices go on afterwards, while the
    // torrent is still stopped and has not asked for a single piece. A magnet or link takes
    // them with the add itself, in the session that fetched its metadata (docs/29 §2).
    const bool withPriorities = isFile && customised;
    if (!isFile && customised) {
        for (const QVariant &priority : filePriorities)
            options.filePriorities.append(FilePriority(priority.toInt()));
    }
    if (withPriorities || withRenames)
        options.stopped = true;
    // D5 a: "add stopped" before its list is in stops it as soon as the list arrives, so the
    // files can be chosen in the Files tab before anything downloads. A plain stopped magnet
    // never connects, so it would never get there (T3).
    if (!isFile && !hasList && keepStopped &&
        request.value(QStringLiteral("untilMetadata")).toBool()) {
        options.stopped = false;
        options.stopCondition = StopCondition::MetadataReceived;
    }

    // #385 (DECISIONS C70): what follows the add, tries again included, is this server's.
    const ServerSession session = m_sessions.current();
    Reply<AddResult> *reply = nullptr;
    QString torrentId = hash;
    if (isFile) {
        const PendingTorrentFile file = m_pendingTorrentFiles.value(token);
        if (torrentId.isEmpty())
            torrentId = file.torrentId;
        if (file.bytes.isEmpty()) {
            finishAdd(request, false, tr("the .torrent was not read; pick it again"), QString());
            return;
        }
        reply = m_client->addFile(file.fileName, file.bytes, options);
    } else {
        if (torrentId.isEmpty() && hasList)
            torrentId = m_pendingTorrentFiles.value(token).torrentId;
        reply = m_client->addUrls(QStringList{value}, options);
    }

    reply->then(this, [=, this](const Result<AddResult> &result) {
        if (result.isError()) {
            // #44: 400 to the priorities is a session that is not the one that fetched the
            // metadata any more.
            if (!isFile && customised && result.error().httpStatus() == 400) {
                qInfo().noquote() << QStringLiteral("add: the file choices were refused (%1); "
                                                    "asking for the metadata again")
                                         .arg(result.error().toString());
                retryUrlAdd(after, options, torrentId, session);
                return;
            }
            qWarning().noquote() << QStringLiteral("add failed: %1").arg(result.error().toString());
            failAdd(result.error(), request);
            return;
        }
        // qBittorrent 4.x refuses the payload outright with a 200; 5.x answers 409 Conflict
        // instead, which arrives above as an error.
        if (result.value().refused) {
            finishAdd(request, false, tr("the server refused this torrent"), QString());
            return;
        }
        if (!isFile) {
            afterUrlAdd(result.value(), after, torrentId, {}, session);
            return;
        }
        // #146 (C27 CR7): the site's copy is in: the made-here record has done its work.
        if (request.value(QStringLiteral("forgetMade")).toBool())
            forgetMadeHere(m_pendingTorrentFiles.value(token).bytes);
        if (!token.isEmpty())
            forgetTorrentFile(token);
        watchForAddedHash(torrentId);
        // 5.x answers with the ids it added; an older server does not, and the metainfo's own
        // id stands in.
        const QStringList &added = result.value().addedIds;
        const QString id = added.isEmpty() ? torrentId : added.first();
        // DECISIONS C20 (#124): qBittorrent took it, so the sheet closes now; the names, file
        // choices and start below go on without it, and say in the footer if one fails.
        finishAdd(request, true, QString(), id);
        noticeAdds(request, {id});
        sayAddUnset(result.value(), request);
        if (!withPriorities && !withRenames)
            return;
        m_addsInFollowUp.insert(id, request.value(QStringLiteral("name")).toString());
        const QVariantList choices = after.value(QStringLiteral("filePriorities")).toList();
        if (withRenames)
            applyAddRenames(id, renames, renameAnchor, choices, keepStopped, session);
        else
            applyAddFilePriorities(id, choices, keepStopped, session);
    });
}

void App::addBatch(const QVariantMap &request)
{
    const QVariantList items = request.value(QStringLiteral("items")).toList();
    QList<AddFile> files;
    QStringList urls;
    QStringList tokens;
    QStringList ids;
    for (const QVariant &value : items) {
        const QVariantMap item = value.toMap();
        const QString kind = item.value(QStringLiteral("kind")).toString();
        QString id = TorrentFile::torrentIdFor(item.value(QStringLiteral("infoHashV1")).toString(),
                                               item.value(QStringLiteral("infoHashV2")).toString());
        if (kind == QLatin1String("file")) {
            const QString token = item.value(QStringLiteral("token")).toString();
            const PendingTorrentFile file = m_pendingTorrentFiles.value(token);
            if (file.bytes.isEmpty()) {
                finishAdd(request,
                          false,
                          tr("%1 was not read; pick it again")
                              .arg(item.value(QStringLiteral("name")).toString()),
                          QString());
                return;
            }
            files.append(AddFile{file.fileName, file.bytes});
            tokens.append(token);
            if (id.isEmpty())
                id = file.torrentId;
        } else if (kind == QLatin1String("magnet") || kind == QLatin1String("url")) {
            urls.append(item.value(QStringLiteral("value")).toString());
        } else {
            continue;
        }
        if (!id.isEmpty())
            ids.append(id);
    }
    if (files.isEmpty() && urls.isEmpty()) {
        finishAdd(request, false, tr("nothing to add"), QString());
        return;
    }
    const QString first = ids.value(0);
    if (m_demoMode) {
        qInfo().noquote() << QStringLiteral("demo: would add %1 torrents at once")
                                 .arg(files.size() + urls.size());
        finishAdd(request, true, QString(), first);
        noticeAdds(request, ids);
        return;
    }
    if (!m_hasServer) {
        finishAdd(request, false, tr("no server is configured"), QString());
        return;
    }

    AddOptions options = addOptionsFrom(request);
    options.rename.reset(); // one name cannot fit several torrents
    m_client->addMany(files, urls, options)->then(this, [=, this](const Result<AddResult> &result) {
        if (result.isError()) {
            qWarning().noquote()
                << QStringLiteral("batch add failed: %1").arg(result.error().toString());
            failAdd(result.error(), request);
            return;
        }
        if (result.value().refused) {
            finishAdd(request, false, tr("the server refused these torrents"), QString());
            return;
        }
        // #380: some in, some not. The sheet stays with everything it read: what went in is in
        // the library by the next poll, and its list leaves that out by itself.
        if (result.value().missing > 0) {
            failAddInPart(result.value(), request);
            noticeAdds(request, result.value().addedIds);
            sayAddUnset(result.value(), request);
            return;
        }
        for (const QString &token : tokens)
            forgetTorrentFile(token);
        if (!first.isEmpty())
            watchForAddedHash(first);
        finishAdd(request, true, QString(), first);
        // 5.x names every torrent it took, a link's too; an older server says "Ok." and the
        // metainfo's own ids stand in.
        const QStringList &taken = result.value().addedIds;
        noticeAdds(request, taken.isEmpty() ? ids : taken);
        sayAddUnset(result.value(), request);
    });
}

void App::finishAdd(const QVariantMap &request,
                    bool ok,
                    const QString &message,
                    const QString &hash)
{
    Q_EMIT addFinished(ok, message, hash, request.value(QStringLiteral("ask")).toInt());
}

void App::noticeAdds(const QVariantMap &request, const QStringList &ids)
{
    // Board 54 W5 (DECISIONS C35): only the add window asks; the main window's adds are seen
    // where they land.
    if (!request.value(QStringLiteral("notifyAdded")).toBool())
        return;
    for (const QString &id : ids)
        notifyAdded(id);
}

void App::applyAddRenames(const QString &id,
                          const QVariantList &renames,
                          const QVariantMap &anchor,
                          const QVariantList &priorities,
                          bool keepStopped,
                          const ServerSession &session,
                          int attempt)
{
    if (session.over()) {
        failAfterAdd(id, AddStep::Names, tr("the server was switched"));
        return;
    }
    if (id.isEmpty()) {
        failAfterAdd(id, AddStep::Names, tr("The server did not say which torrent it added."));
        return;
    }
    const auto retry = [=, this]() {
        QTimer::singleShot(250, this, [=, this]() {
            applyAddRenames(id, renames, anchor, priorities, keepStopped, session, attempt + 1);
        });
    };
    m_client->files(id)->then(this, [=, this](const Result<QList<ContentFile>> &result) {
        if (result.isError()) {
            const ApiError::Kind kind = result.error().kind();
            if ((kind == ApiError::Kind::NotFound || kind == ApiError::Kind::Conflict) &&
                attempt < 20) {
                retry();
                return;
            }
            failAfterAdd(id, AddStep::Names, QString(), result.error());
            return;
        }
        // No files yet: the server has not loaded the metadata. Same wait as a 409.
        if (result.value().isEmpty() && attempt < 20) {
            retry();
            return;
        }
        // The server's paths are the metainfo's with the torrent's root folder in front (or
        // none, with "no subfolder"): the anchor file tells which.
        const int index = anchor.value(QStringLiteral("index")).toInt();
        const QString path = anchor.value(QStringLiteral("path")).toString();
        QString served;
        for (const ContentFile &file : result.value()) {
            if (file.index == index) {
                served = file.path;
                break;
            }
        }
        const QString root = served.left(served.size() - path.size());
        if (path.isEmpty() || !served.endsWith(path) ||
            !(root.isEmpty() || root.endsWith(QLatin1Char('/')))) {
            qWarning().noquote()
                << QStringLiteral("add: renames: file %1 is %2 on the server").arg(path, served);
            failAfterAdd(
                id, AddStep::Names, tr("The server's file list did not match the .torrent."));
            return;
        }
        sendAddRename(id, renames, 0, root, priorities, keepStopped, session);
    });
}

void App::sendAddRename(const QString &id,
                        const QVariantList &renames,
                        int at,
                        const QString &root,
                        const QVariantList &priorities,
                        bool keepStopped,
                        const ServerSession &session,
                        int waited)
{
    if (session.over()) {
        failAfterAdd(id, AddStep::Names, tr("the server was switched"));
        return;
    }
    if (at >= renames.size()) {
        applyAddFilePriorities(id, priorities, keepStopped, session);
        return;
    }
    const QVariantMap rename = renames.at(at).toMap();
    const QString from = root + rename.value(QStringLiteral("from")).toString();
    const QString to = root + rename.value(QStringLiteral("to")).toString();
    Reply<Done> *reply = rename.value(QStringLiteral("kind")).toString() == QLatin1String("folder")
                             ? m_client->renameFolder(id, from, to)
                             : m_client->renameFile(id, from, to);
    reply->then(this, [=, this](const Result<Done> &result) {
        if (result.isError()) {
            QList<std::pair<QString, QString>> moves;
            for (const QVariant &value : renames) {
                const QVariantMap move = value.toMap();
                moves.append({root + move.value(QStringLiteral("from")).toString(),
                              root + move.value(QStringLiteral("to")).toString()});
            }
            const auto again = [=, this](int waitedNow) {
                sendAddRename(id, renames, at, root, priorities, keepStopped, session, waitedNow);
            };
            if (waitForRunsName(result.error(), moves, at, waited, again))
                return;
            qWarning().noquote() << QStringLiteral("add: rename %1 -> %2 failed: %3")
                                        .arg(from, to, result.error().toString());
            failAfterAdd(id, AddStep::Names, QString(), result.error());
            return;
        }
        sendAddRename(id, renames, at + 1, root, priorities, keepStopped, session);
    });
}

void App::applyAddFilePriorities(const QString &id,
                                 const QVariantList &priorities,
                                 bool keepStopped,
                                 const ServerSession &session,
                                 int attempt)
{
    if (session.over()) {
        failAfterAdd(id, AddStep::Choices, tr("the server was switched"));
        return;
    }
    if (id.isEmpty()) {
        failAfterAdd(id, AddStep::Choices, tr("The server did not say which torrent it added."));
        return;
    }

    const QMap<int, QList<int>> groups = AddFilesModel::priorityGroups(priorities);
    if (groups.isEmpty()) {
        // Every choice is on the server: start it, unless the user asked for it stopped.
        if (keepStopped) {
            m_addsInFollowUp.remove(id);
            return;
        }
        m_client->start(QStringList{id})->then(this, [this, id](const Result<Done> &started) {
            if (started.isError()) {
                failAfterAdd(id, AddStep::Start, QString(), started.error());
                return;
            }
            m_addsInFollowUp.remove(id);
        });
        return;
    }

    // One `torrents/filePrio` per priority, one after the other: each success marks its ids
    // "normal" (done) and goes round again with what is left.
    const int priority = groups.firstKey();
    const QList<int> ids = groups.first();
    m_client->setFilePriority(id, ids, FilePriority(priority))
        ->then(this, [=, this](const Result<Done> &result) {
            if (!result.isError()) {
                QVariantList rest = priorities;
                for (int at : ids)
                    rest[at] = int(FilePriority::Normal);
                applyAddFilePriorities(id, rest, keepStopped, session, attempt);
                return;
            }
            const ApiError::Kind kind = result.error().kind();
            // Not there yet (404) or its metadata not loaded yet (409): an older server adds
            // asynchronously. Try again after a short wait, for about five seconds.
            if ((kind == ApiError::Kind::NotFound || kind == ApiError::Kind::Conflict) &&
                attempt < 20) {
                QTimer::singleShot(250, this, [=, this]() {
                    applyAddFilePriorities(id, priorities, keepStopped, session, attempt + 1);
                });
                return;
            }
            qWarning().noquote()
                << QStringLiteral("add: file priorities failed: %1").arg(result.error().toString());
            failAfterAdd(id, AddStep::Choices, QString(), result.error());
        });
}

void App::failAfterAdd(const QString &id, AddStep step, const QString &line, const ApiError &error)
{
    // The torrent's name as the sheet had it, else as the library has it by now.
    QString name = m_addsInFollowUp.take(id);
    if (name.isEmpty() && !id.isEmpty() && torrents()->indexOfHash(id) >= 0)
        name = torrents()->torrent(id).name;
    if (name.isEmpty())
        name = tr("The torrent");
    ErrorWords::Text words;
    if (error.isError()) {
        ErrorWords::Subject subject = errorSubject();
        subject.torrent = name;
        words = ErrorWords::forRequest(error, subject);
    }
    switch (step) {
    case AddStep::Names:
        words.headline = tr("%1 was added stopped, but the new names were not applied").arg(name);
        break;
    case AddStep::Choices:
        words.headline =
            tr("%1 was added stopped, but the file choices were not applied").arg(name);
        break;
    case AddStep::Start:
        words.headline = tr("%1 was added with your file choices, but did not start").arg(name);
        break;
    }
    if (!line.isEmpty())
        words.line = line;
    else if (error.kind() == ApiError::Kind::Cancelled)
        words.line = tr("the server was switched");
    if (words.kind.isEmpty())
        words.kind = QStringLiteral("request");
    m_actionFailure = words.toMap();
    Q_EMIT actionFailureChanged();
    Q_EMIT actionFailed(QString(), words.sentence());
}

void App::loadAddFiles(const QString &token, AddFilesModel *files)
{
    if (files == nullptr)
        files = m_addFiles;
    const auto it = m_pendingTorrentFiles.constFind(token);
    if (token.isEmpty() || it == m_pendingTorrentFiles.constEnd()) {
        files->clear();
        return;
    }
    files->load(it->files);
}

std::pair<RenameDisk, QString> App::addRenameDisk(const QVariantMap &where) const
{
    const auto it =
        m_pendingTorrentFiles.constFind(where.value(QStringLiteral("token")).toString());
    if (it == m_pendingTorrentFiles.constEnd() || it->files.isEmpty())
        return {};

    // The torrent's folder in the save path, as qBittorrent lays the files out: a multi-file
    // torrent's own folder, one named after a single file (less its extension) with
    // "Subfolder", none with "No subfolder".
    const QString layout = where.value(QStringLiteral("contentLayout")).toString();
    QString root;
    if (layout != QLatin1String("NoSubfolder")) {
        if (it->multiFile) {
            root = it->name;
        } else if (layout == QLatin1String("Subfolder")) {
            const qsizetype dot = it->name.lastIndexOf(QLatin1Char('.'));
            root = dot > 0 ? it->name.left(dot) : it->name;
        }
    }
    QStringList own;
    own.reserve(it->files.size());
    for (const TorrentFileEntry &file : it->files)
        own.append(root.isEmpty() ? file.path : root + QLatin1Char('/') + file.path);

    if (m_demoMode)
        return {m_demoDiskFolder.isEmpty() ? RenameDisk() : RenameDisk(m_demoDiskFolder, own),
                root};
    // Where the add saves to: the category's folder under automatic management, else Save
    // to, else the server's default.
    QString server = where.value(QStringLiteral("autoTMM")).toBool()
                         ? autoManagedFolder(where.value(QStringLiteral("category")).toString())
                         : where.value(QStringLiteral("savePath")).toString();
    if (server.isEmpty())
        server = autoManagedFolder(QString());
    const QString local = server.isEmpty() ? QString() : m_freeSpace.localPathFor(server);
    return {local.isEmpty() ? RenameDisk() : RenameDisk(local, own), root};
}

void App::setAddFilesWhere(const QVariantMap &where, AddFilesModel *files)
{
    if (files == nullptr)
        files = m_addFiles;
    const auto [disk, root] = addRenameDisk(where);
    files->setRenameDisk(disk, root);
}

void App::setFilesView(const QString &scope, bool flat)
{
    // DECISIONS C47 I6: the model keeps it, and its flatChanged writes state.json on a real
    // run (start() for the add, TorrentDetails' rememberViewState for details).
    if (scope == QLatin1String("add")) {
        m_windowAddFiles->tree()->setFlat(flat);
        m_addFiles->tree()->setFlat(flat);
    } else if (scope == QLatin1String("details")) {
        m_details->files()->setFlat(flat);
    }
}

QString App::addRenameTaken(const QVariantMap &request) const
{
    const QVariantList renames = request.value(QStringLiteral("fileRenames")).toList();
    if (renames.isEmpty())
        return {};
    const auto [disk, root] = addRenameDisk(request);
    if (!disk.sees())
        return {};
    for (const QVariant &value : renames) {
        const QVariantMap rename = value.toMap();
        const QString to = rename.value(QStringLiteral("to")).toString();
        const QString onDisk = root.isEmpty() ? to : root + QLatin1Char('/') + to;
        const bool folder =
            rename.value(QStringLiteral("kind")).toString() == QLatin1String("folder");
        if (folder ? disk.folderTaken(onDisk) : disk.fileTaken(onDisk))
            return to.section(QLatin1Char('/'), -1);
    }
    return {};
}

void App::watchForAddedHash(const QString &hash)
{
    if (hash.isEmpty())
        return;

    QObject::disconnect(m_addWatch);
    m_awaitedAddHash = hash;

    if (!m_addWatchTimer) {
        m_addWatchTimer = new QTimer(this);
        m_addWatchTimer->setSingleShot(true);
        m_addWatchTimer->setInterval(10000);
        connect(m_addWatchTimer, &QTimer::timeout, this, [this]() {
            m_awaitedAddHash.clear();
            QObject::disconnect(m_addWatch);
        });
    }

    m_addWatch = connect(torrents(), &TorrentModel::updated, this, [this]() {
        if (m_awaitedAddHash.isEmpty() || torrents()->indexOfHash(m_awaitedAddHash) < 0)
            return;
        const QString found = m_awaitedAddHash;
        m_awaitedAddHash.clear();
        m_addWatchTimer->stop();
        QObject::disconnect(m_addWatch);
        Q_EMIT addLanded(found);
    });
    m_addWatchTimer->start();
}

// --- #44: a magnet's files before the add (docs/29) ---------------------------------------

namespace {

/// The demo .torrent's metadata as torrents/fetchMetadata answers it: paths under the
/// torrent's folder, as qBittorrent sends them.
QJsonObject demoMetadataBody(const TorrentFile &torrent)
{
    QJsonArray files;
    for (const TorrentFileEntry &file : torrent.files) {
        files.append(QJsonObject{
            {QStringLiteral("length"), file.size},
            {QStringLiteral("path"),
             torrent.multiFile ? torrent.name + QLatin1Char('/') + file.path : file.path},
        });
    }
    return QJsonObject{
        {QStringLiteral("hash"), torrent.torrentId()},
        {QStringLiteral("infohash_v1"), torrent.infoHashV1},
        {QStringLiteral("infohash_v2"), torrent.infoHashV2},
        {QStringLiteral("info"),
         QJsonObject{{QStringLiteral("name"), torrent.name},
                     {QStringLiteral("length"), torrent.totalSize},
                     {QStringLiteral("piece_length"), torrent.pieceLength},
                     {QStringLiteral("private"), torrent.isPrivate},
                     {QStringLiteral("files"), files}}},
        {QStringLiteral("trackers"), QJsonArray()},
    };
}

} // namespace

void App::setUpMetadataLookup()
{
    m_addLookup = new MetadataLookup(this);
    m_addLookup->setFetch([this](const QString &source) -> Reply<FetchedMetadata> * {
        if (!m_demoMode)
            return m_client->fetchMetadata(source, m_lookupDownloader);
        // Demo: the demo .torrent's magnet answers with its files, anything else looks for
        // ever, as a dead magnet does. Nothing leaves the process.
        auto *reply = new Reply<FetchedMetadata>(this);
        FetchedMetadata answer;
        const TorrentFile demo = TorrentFile::parse(DemoData::demoTorrentBytes());
        if (demo.isValid() && source.contains(demo.infoHashV1, Qt::CaseInsensitive)) {
            answer.ready = true;
            answer.metadata = QbtTranslate::metadata(demoMetadataBody(demo));
        }
        QTimer::singleShot(0, reply, [reply, answer]() { reply->complete(answer); });
        return reply;
    });
    // magnet-walk's test-only clock: F3 and F4 in seconds instead of a minute.
    const double scale = env("OMASEED_LOOKUP_CLOCK_SCALE").toDouble();
    if (scale > 0)
        m_addLookup->setClockScale(scale);
    connect(m_addLookup, &MetadataLookup::fetched, this, &App::takeFetchedMetadata);
    connect(m_addLookup, &MetadataLookup::changed, this, &App::releaseHeldAdds);
    connect(this, &App::serverLeft, this, &App::endHeldAdds);
    connect(
        m_engine->globalState(), &GlobalState::connectedChanged, this, &App::updateLookupServer);
    connect(
        m_engine->globalState(), &GlobalState::apiVersionChanged, this, &App::updateLookupServer);
    connect(m_engine, &SyncEngine::firstSyncFinished, this, &App::updateLookupServer);
}

void App::updateLookupServer()
{
    if (m_demoMode) {
        m_addLookup->setServer(true, true);
        return;
    }
    // F7: the version (D11), a signed-in session and the library first: a magnet handed over
    // before the first sync waits for all three, and is checked against the library's private
    // trackers (D7) only once that is known.
    const GlobalState *state = m_engine->globalState();
    // Deluge has no API version of its own (K26): its version is the one known.
    const bool versionKnown =
        !state->apiVersion().isEmpty() || (m_client != m_qbt && !state->serverVersion().isEmpty());
    const bool ready = m_hasServer && state->connected() && versionKnown && m_engine->rid() > 0;
    if (ready && m_addLookup->phase() == MetadataLookup::Phase::Waiting &&
        m_addLookup->kind() == QLatin1String("magnet")) {
        const QString host =
            privateTrackerOf(m_lookupAddable.value(QStringLiteral("trackers")).toStringList());
        if (!host.isEmpty()) {
            m_addLookup->startPrivate(m_addLookup->key(), m_addLookup->source(), host);
            return;
        }
    }
    m_addLookup->setServer(ready, m_features.fetchMetadata);
}

PrivateTrackers App::libraryPrivateTrackers() const
{
    PrivateTrackers library;
    TorrentModel *model = m_engine->torrents();
    for (int row = 0; row < model->count(); ++row) {
        const QString hash = model->data(model->index(row), TorrentModel::HashRole).toString();
        const Torrent &torrent = model->torrent(hash);
        if (torrent.isPrivate)
            library.addTorrent(true, {torrent.tracker});
    }
    // Every announce URL of every private torrent, not only the one it uses right now.
    const TrackerModel *groups = m_engine->trackers();
    for (int row = 0; row < groups->rowCount(); ++row) {
        const QModelIndex index = groups->index(row);
        const QStringList hashes = groups->data(index, TrackerModel::HashesRole).toStringList();
        const bool anyPrivate =
            std::any_of(hashes.cbegin(), hashes.cend(), [model](const QString &hash) {
                return model->indexOfHash(hash) >= 0 && model->torrent(hash).isPrivate;
            });
        if (anyPrivate)
            library.addTorrent(true, groups->data(index, TrackerModel::UrlsRole).toStringList());
    }
    return library;
}

QVariantMap App::guessCategory(const QStringList &trackers, const QString &hash) const
{
    // AX8: only the one-per-torrent group is guessed (qBittorrent's category, Deluge's label).
    if (!m_features.categories)
        return {};
    const QStringList hosts = CategoryGuess::hostsOf(trackers);
    if (hosts.isEmpty())
        return {}; // AX6: a bare hash has no trackers and no guess
    const QSet<QString> wanted(hosts.cbegin(), hosts.cend());

    // The library's rows the way TrackerModel groups them: one per host the source shares.
    TorrentModel *model = m_engine->torrents();
    const TrackerModel *groups = m_engine->trackers();
    QList<CategoryGuess::Row> rows;
    for (int row = 0; row < groups->rowCount(); ++row) {
        const QModelIndex index = groups->index(row);
        const QString host = groups->data(index, TrackerModel::HostRole).toString();
        if (!wanted.contains(host))
            continue;
        const QStringList hashes = groups->data(index, TrackerModel::HashesRole).toStringList();
        for (const QString &member : hashes) {
            if (model->indexOfHash(member) < 0)
                continue;
            rows.append({member, {host}, model->torrent(member).category});
        }
    }

    const CategoryGuess::Result guess = CategoryGuess::guess(hosts, hash, rows);
    if (!guess.isValid() || !m_engine->categories()->names().contains(guess.category))
        return {};
    const bool labelled = m_features.categoriesAreLabels;
    const QString text = labelled ? tr("guessed: %1 of your %2 torrents from %3 are labelled %4")
                                        .arg(guess.matching)
                                        .arg(guess.total)
                                        .arg(guess.host, guess.category)
                                  : tr("guessed: %1 of your %2 torrents from %3 are in %4")
                                        .arg(guess.matching)
                                        .arg(guess.total)
                                        .arg(guess.host, guess.category);
    return {{QStringLiteral("category"), guess.category},
            {QStringLiteral("matching"), guess.matching},
            {QStringLiteral("total"), guess.total},
            {QStringLiteral("host"), guess.host},
            {QStringLiteral("labelled"), labelled},
            {QStringLiteral("text"), text}};
}

QString App::privateTrackerOf(const QStringList &trackers) const
{
    if (trackers.isEmpty())
        return {};
    return libraryPrivateTrackers().match(trackers);
}

void App::lookUpMetadata(const QVariantMap &addable)
{
    const QString kind = addable.value(QStringLiteral("kind")).toString();
    const bool lookable = addable.value(QStringLiteral("valid")).toBool() &&
                          !addable.value(QStringLiteral("pending")).toBool() &&
                          (kind == QLatin1String("magnet") || kind == QLatin1String("url"));
    if (!lookable) {
        stopMetadataLookup();
        return;
    }
    // Its list is in already: nothing to ask.
    if (!addable.value(QStringLiteral("token")).toString().isEmpty())
        return;
    const QString value = addable.value(QStringLiteral("value")).toString();
    const QString key = lookupKeyOf(addable);
    if (key != lookupKeyOf(m_lookupAddable))
        m_lookupToken.clear();
    m_lookupAddable = addable;
    // #408: an add waits on the lookup of another magnet: this one's turn comes when it is out.
    // Asked without a list, it has none to keep (its field was typed in again).
    if (!m_addsAfterLookup.isEmpty() && key != m_addLookup->key()) {
        m_lookupToken.clear();
        return;
    }
    // The same magnet, its list already in (the field was read again, say, after a keystroke
    // past the hash): the same files under the same token, so the choices made stay.
    if (key == m_addLookup->key() && m_addLookup->phase() == MetadataLookup::Phase::Done) {
        QMetaObject::invokeMethod(this, &App::takeFetchedMetadata, Qt::QueuedConnection);
        return;
    }
    if (key != m_addLookup->key()) {
        m_lookupToken.clear();
        noteLookupLetGo();
    }
    // C26 SR9: a search result's link goes through its plugin.
    m_lookupDownloader = kind == QLatin1String("url")
                             ? addable.value(QStringLiteral("downloader")).toString()
                             : QString();
    if (kind == QLatin1String("magnet")) {
        const QString host =
            privateTrackerOf(addable.value(QStringLiteral("trackers")).toStringList());
        if (!host.isEmpty()) {
            m_addLookup->startPrivate(key, value, host);
            return;
        }
    }
    m_addLookup->start(key, value, kind);
    updateLookupServer();
}

void App::stopMetadataLookup(const QVariantMap &addable)
{
    // #408: the two add sheets share the lookup, and it is the other one's now.
    if (!addable.isEmpty() && lookupKeyOf(addable) != lookupKeyOf(m_lookupAddable))
        return;
    m_lookupToken.clear();
    m_lookupAddable.clear();
    // #193: an add pressed before the list waits on this lookup, and goes on after a close
    // as an add already out does (DECISIONS C20): the polls go on until it can go.
    if (!m_addsAfterLookup.isEmpty())
        return;
    noteLookupLetGo();
    m_addLookup->stop();
}

namespace {

/// The phases in which qBittorrent is looking the magnet up for us: asked, and not yet at
/// F4's "may never come".
bool lookupAsking(MetadataLookup::Phase phase)
{
    return phase == MetadataLookup::Phase::Quiet || phase == MetadataLookup::Phase::Fetching ||
           phase == MetadataLookup::Phase::Slow;
}

} // namespace

QString App::lookupKeyOf(const QVariantMap &addable)
{
    if (addable.value(QStringLiteral("kind")).toString() != QLatin1String("magnet"))
        return addable.value(QStringLiteral("value")).toString();
    return TorrentFile::torrentIdFor(addable.value(QStringLiteral("infoHashV1")).toString(),
                                     addable.value(QStringLiteral("infoHashV2")).toString());
}

void App::noteLookupLetGo()
{
    // F4's minute: past it a lookup is one of a magnet nobody seeds, which never answers.
    if (m_addLookup->kind() == QLatin1String("magnet") && lookupAsking(m_addLookup->phase()))
        m_lookupsLetGo.insert(m_addLookup->key(), QDeadlineTimer(std::chrono::minutes(1)));
}

void App::lookUpForHeldAdd(const QVariantMap &request)
{
    noteLookupLetGo();
    m_lookupDownloader.clear();
    m_addLookup->start(lookupKeyOf(request),
                       request.value(QStringLiteral("value")).toString(),
                       QStringLiteral("magnet"));
}

bool App::holdAddForLookup(const QVariantMap &request)
{
    if (request.value(QStringLiteral("kind")).toString() != QLatin1String("magnet"))
        return false;
    const QString key = lookupKeyOf(request);
    if (key.isEmpty())
        return false;
    const bool onShow = key == m_addLookup->key();
    if (onShow ? !lookupAsking(m_addLookup->phase())
               : m_lookupsLetGo.value(key, QDeadlineTimer(0)).hasExpired())
        return false;
    qInfo().noquote() << QStringLiteral("add: %1 waits for its file list first (#193)").arg(key);
    m_addsAfterLookup.append(request);
    Q_EMIT addWaitsForListChanged();
    if (m_addsAfterLookup.size() == 1 && !onShow)
        lookUpForHeldAdd(request);
    return true;
}

void App::releaseHeldAdds()
{
    const QString lookedUp = m_addLookup->key();
    const MetadataLookup::Phase phase = m_addLookup->phase();
    if (phase == MetadataLookup::Phase::Done)
        m_lookupsLetGo.remove(lookedUp);
    if (m_addsAfterLookup.isEmpty())
        return;
    const QString key = lookupKeyOf(m_addsAfterLookup.constFirst());
    const bool sameMagnet = key == lookedUp;
    if (sameMagnet && lookupAsking(phase))
        return;
    m_lookupsLetGo.remove(key); // no add of it waits twice
    QList<QVariantMap> requests;
    QList<QVariantMap> others;
    for (const QVariantMap &request : std::as_const(m_addsAfterLookup))
        (lookupKeyOf(request) == key ? requests : others).append(request);
    m_addsAfterLookup = others;
    Q_EMIT addWaitsForListChanged();
    qInfo().noquote() << QStringLiteral("add: %1 goes now, its lookup %2")
                             .arg(key,
                                  sameMagnet ? m_addLookup->phaseName()
                                             : QStringLiteral("let go of it"));
    for (QVariantMap &request : requests) {
        // D5's stop condition is for a list that is not in yet. It is in now: "add stopped" is a
        // plain stopped add.
        if (sameMagnet && phase == MetadataLookup::Phase::Done)
            request[QStringLiteral("untilMetadata")] = false;
        addTorrent(request);
    }
    // The next one that waits, then the magnet a sheet shows without its list; with neither,
    // nothing wants it.
    if (!m_addsAfterLookup.isEmpty())
        lookUpForHeldAdd(m_addsAfterLookup.constFirst());
    else if (!sameMagnet)
        return;
    else if (m_lookupAddable.isEmpty())
        m_addLookup->stop();
    else if (lookupKeyOf(m_lookupAddable) != key && m_lookupToken.isEmpty())
        lookUpMetadata(QVariantMap(m_lookupAddable));
}

void App::endHeldAdds()
{
    m_lookupsLetGo.clear();
    if (m_addsAfterLookup.isEmpty())
        return;
    const QList<QVariantMap> requests = std::exchange(m_addsAfterLookup, {});
    Q_EMIT addWaitsForListChanged();
    // The sheet closed meanwhile: nothing else wants the lookup. An open one follows the switch
    // (docs/33 D14), and so does its lookup.
    if (m_lookupAddable.isEmpty()) {
        m_addLookup->stop();
    } else if (lookupKeyOf(m_lookupAddable) != m_addLookup->key()) {
        m_addLookup->stop();
        // Once the next server is in place.
        QMetaObject::invokeMethod(
            this,
            [this]() {
                if (!m_lookupAddable.isEmpty() && m_lookupToken.isEmpty())
                    lookUpMetadata(QVariantMap(m_lookupAddable));
            },
            Qt::QueuedConnection);
    }
    for (const QVariantMap &request : requests)
        failAddLeft(request);
}

void App::setLookupTestClock(double ms)
{
    m_lookupTestNow = ms;
    if (ms < 0) {
        m_addLookup->setManualClock({});
        return;
    }
    m_addLookup->setManualClock([this]() { return qint64(m_lookupTestNow); });
    m_addLookup->wake();
}

QString App::demoMagnet() const
{
    if (!m_demoMode)
        return {};
    const TorrentFile demo = TorrentFile::parse(DemoData::demoTorrentBytes());
    if (!demo.isValid())
        return {};
    // No trackers: the demo library's private ones would turn it into F5.
    return QStringLiteral("magnet:?xt=urn:btih:%1&dn=%2")
        .arg(demo.infoHashV1, QString::fromLatin1(QUrl::toPercentEncoding(demo.name)));
}

void App::takeFetchedMetadata()
{
    if (m_addLookup->phase() != MetadataLookup::Phase::Done || m_lookupAddable.isEmpty() ||
        lookupKeyOf(m_lookupAddable) != m_addLookup->key()) // a held add's (#408)
        return;
    const MetadataLookup::Metadata &metadata = m_addLookup->metadata();
    if (m_lookupToken.isEmpty() || !m_pendingTorrentFiles.contains(m_lookupToken)) {
        m_lookupToken =
            QStringLiteral("meta-%1").arg(++m_nextAddableToken, 4, 10, QLatin1Char('0'));
        PendingTorrentFile file;
        file.fileName = metadata.name;
        file.files = metadata.files;
        file.torrentId = metadata.torrentId;
        file.name = metadata.name;
        file.multiFile = metadata.multiFile;
        file.pieceLength = metadata.pieceLength;
        file.numbers = metadata.numbers;
        rememberTorrentFile(m_lookupToken, file);
    }
    QVariantMap map = m_lookupAddable;
    map[QStringLiteral("token")] = m_lookupToken;
    map[QStringLiteral("valid")] = true;
    map[QStringLiteral("pending")] = false;
    map[QStringLiteral("name")] = metadata.name;
    map[QStringLiteral("fileCount")] = int(metadata.files.size());
    map[QStringLiteral("totalSize")] = metadata.totalSize;
    map[QStringLiteral("sizeText")] = Format::size(metadata.totalSize);
    map[QStringLiteral("isPrivate")] = metadata.isPrivate;
    if (!metadata.infoHashV1.isEmpty())
        map[QStringLiteral("infoHashV1")] = metadata.infoHashV1;
    if (!metadata.infoHashV2.isEmpty())
        map[QStringLiteral("infoHashV2")] = metadata.infoHashV2;
    // A link names no tracker until its .torrent is read; a magnet keeps its own `tr=`.
    if (map.value(QStringLiteral("trackers")).toStringList().isEmpty())
        map[QStringLiteral("trackers")] = metadata.trackers;
    // DECISIONS C47 I15: About again, from the metadata. The info dict says whether it is
    // private and its pieces; who made it, when and the comment sit outside it, so they stay
    // left out.
    const QString aboutV1 = map.value(QStringLiteral("infoHashV1")).toString();
    QVariantMap about = aboutBasics(map.value(QStringLiteral("trackers")).toStringList(),
                                    aboutV1,
                                    map.value(QStringLiteral("infoHashV2")).toString(),
                                    !aboutV1.isEmpty());
    about[QStringLiteral("isPrivate")] = metadata.isPrivate;
    if (metadata.pieceLength > 0)
        addAboutPieces(about,
                       (metadata.totalSize + metadata.pieceLength - 1) / metadata.pieceLength,
                       metadata.pieceLength);
    map[QStringLiteral("about")] = about;
    // #194: a search result's link has no hash until now; its row learns it, so one you
    // already have says "in your library" rather than "likely on disk".
    if (map.value(QStringLiteral("kind")).toString() == QLatin1String("url") && m_searchModel)
        m_searchModel->learnLinkHash(map.value(QStringLiteral("value")).toString(),
                                     metadata.infoHashV1,
                                     metadata.infoHashV2);
    Q_EMIT metadataFetched(map);
}

void App::afterUrlAdd(const AddResult &added,
                      const QVariantMap &request,
                      const QString &torrentId,
                      const QVariantList &laterPriorities,
                      const ServerSession &session)
{
    const QString token = request.value(QStringLiteral("token")).toString();
    if (!token.isEmpty())
        forgetTorrentFile(token);
    if (token == m_lookupToken)
        m_lookupToken.clear();
    watchForAddedHash(torrentId);
    const QString id = added.addedIds.isEmpty() ? torrentId : added.addedIds.first();
    const bool keepStopped = request.value(QStringLiteral("stopped")).toBool();
    const QVariantList renames =
        token.isEmpty() ? QVariantList() : request.value(QStringLiteral("fileRenames")).toList();
    // DECISIONS C20 (#124): taken, so the sheet closes; what follows says in the footer if it
    // fails.
    finishAdd(request, true, QString(), id);
    noticeAdds(request, {id});
    sayAddUnset(added, request);
    if (!renames.isEmpty() || !AddFilesModel::priorityGroups(laterPriorities).isEmpty())
        m_addsInFollowUp.insert(id, request.value(QStringLiteral("name")).toString());
    if (!renames.isEmpty()) {
        applyAddRenames(id,
                        renames,
                        request.value(QStringLiteral("renameAnchor")).toMap(),
                        laterPriorities,
                        keepStopped,
                        session);
        return;
    }
    if (!AddFilesModel::priorityGroups(laterPriorities).isEmpty())
        applyAddFilePriorities(id, laterPriorities, keepStopped, session);
}

void App::retryUrlAdd(const QVariantMap &request,
                      const AddOptions &options,
                      const QString &torrentId,
                      const ServerSession &session,
                      int attempt)
{
    // A fetch the switch dropped ends here too: it was no answer to fall back from.
    const auto left = [=, this]() {
        if (session.over())
            failAddLeft(request);
        return session.over();
    };
    if (left())
        return;
    const QString value = request.value(QStringLiteral("value")).toString();
    // The last way: added to stop once its metadata is in, the priorities set then.
    const auto fallback = [=, this]() {
        AddOptions untilMetadata = options;
        untilMetadata.filePriorities.clear();
        untilMetadata.stopped = false;
        untilMetadata.stopCondition = StopCondition::MetadataReceived;
        m_client->addUrls(QStringList{value}, untilMetadata)
            ->then(this, [=, this](const Result<AddResult> &result) {
                if (result.isError()) {
                    failAdd(result.error(), request);
                    return;
                }
                afterUrlAdd(result.value(),
                            request,
                            torrentId,
                            request.value(QStringLiteral("filePriorities")).toList(),
                            session);
            });
    };
    m_client->fetchMetadata(value, options.downloader.value_or(QString()))
        ->then(this, [=, this](const Result<FetchedMetadata> &fetched) {
            if (left())
                return;
            if (fetched.isError()) {
                fallback();
                return;
            }
            if (!fetched.value().ready) {
                // The swarm is known by now: a few seconds at most.
                if (attempt < 20) {
                    QTimer::singleShot(250, this, [=, this]() {
                        retryUrlAdd(request, options, torrentId, session, attempt + 1);
                    });
                } else {
                    fallback();
                }
                return;
            }
            m_client->addUrls(QStringList{value}, options)
                ->then(this, [=, this](const Result<AddResult> &result) {
                    if (result.isError()) {
                        // Dropped by a switch, it may be on the server all the same (C70 SS5).
                        if (session.over())
                            failAdd(result.error(), request);
                        else
                            fallback();
                        return;
                    }
                    afterUrlAdd(result.value(), request, torrentId, {}, session);
                });
        });
}

QString App::demoAddText() const
{
    if (!m_demoMode)
        return QString();
    const QString text = env("OMASEED_DEMO_ADD");
    // `torrent`: a real `.torrent` with a folder tree, so the file picker can be shown.
    if (text == QLatin1String("torrent"))
        return demoTorrentPath();
    // `magnet`: the same torrent as a magnet, which the demo lookup answers (docs/29 F2).
    if (text == QLatin1String("magnet"))
        return demoMagnet();
    return text;
}

QString App::demoTorrentPath() const
{
    if (!m_demoMode)
        return QString();
    // Written once, into a private directory of this process: a fixed name in the shared
    // /tmp could be a symlink another user planted, and the write would follow it.
    if (!m_demoTorrentPath.isEmpty() && QFile::exists(m_demoTorrentPath))
        return m_demoTorrentPath;
    if (!m_demoTempDir)
        m_demoTempDir = std::make_unique<QTemporaryDir>();
    if (!m_demoTempDir->isValid())
        return QString();
    const QString path = m_demoTempDir->filePath(QStringLiteral("Blender Open Movies.torrent"));
    QFile file(path);
    if (!file.open(QIODevice::NewOnly))
        return QString();
    file.write(DemoData::demoTorrentBytes());
    m_demoTorrentPath = path;
    return path;
}

QString App::downloadsFolder() const
{
    if (!m_downloadsFolder.isEmpty() || m_demoMode)
        return m_downloadsFolder;
    return QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
}

void App::setDownloadsFolder(const QString &folder)
{
    if (folder == m_downloadsFolder)
        return;
    m_downloadsFolder = folder;
    Q_EMIT downloadsFolderChanged();
}

void App::scanDownloads()
{
    const int scan = ++m_downloadsScan;
    const QString folder = downloadsFolder();
    // Same arrangement as parseTorrentInBackground: the worker touches nothing of App's and
    // hops back through the application object.
    QPointer<App> self(this);
    QThreadPool::globalInstance()->start([self, scan, folder]() {
        const QList<FolderTorrent> found = TorrentFolderScan::scan(folder);
        QCoreApplication *application = QCoreApplication::instance();
        if (!application)
            return;
        QMetaObject::invokeMethod(
            application,
            [self, scan, found]() {
                if (self.isNull() || scan != self->m_downloadsScan)
                    return;
                QVariantList list;
                list.reserve(found.size());
                for (const FolderTorrent &torrent : found) {
                    const bool inLibrary =
                        !self->findDuplicate(torrent.infoHashV1, torrent.infoHashV2).isEmpty();
                    list.append(QVariantMap{
                        {QStringLiteral("path"), torrent.path},
                        {QStringLiteral("name"), torrent.name},
                        {QStringLiteral("sizeText"), Format::size(torrent.size)},
                        {QStringLiteral("ageText"), Format::relativeTime(torrent.modified)},
                        {QStringLiteral("infoHashV1"), torrent.infoHashV1},
                        {QStringLiteral("infoHashV2"), torrent.infoHashV2},
                        {QStringLiteral("inLibrary"), inLibrary},
                    });
                }
                self->m_downloadsTorrents = list;
                Q_EMIT self->downloadsTorrentsChanged();
            },
            Qt::QueuedConnection);
    });
}

void App::refreshDownloadsInLibrary()
{
    if (m_downloadsTorrents.isEmpty())
        return;
    bool moved = false;
    for (QVariant &value : m_downloadsTorrents) {
        QVariantMap entry = value.toMap();
        const bool inLibrary = !findDuplicate(entry.value(QStringLiteral("infoHashV1")).toString(),
                                              entry.value(QStringLiteral("infoHashV2")).toString())
                                    .isEmpty();
        if (entry.value(QStringLiteral("inLibrary")).toBool() == inLibrary)
            continue;
        entry.insert(QStringLiteral("inLibrary"), inLibrary);
        value = entry;
        moved = true;
    }
    if (moved)
        Q_EMIT downloadsTorrentsChanged();
}

namespace {

/// A file manager hands over file:// URIs (%U), percent-encoded; the sheet's field shows the
/// path as a person reads it, and the parse takes either.
QStringList readableUris(const QStringList &uris)
{
    QStringList readable;
    readable.reserve(uris.size());
    for (const QString &uri : uris) {
        const QUrl url(uri);
        readable.append(url.isLocalFile() ? url.toLocalFile() : uri);
    }
    return readable;
}

} // namespace

void App::openUris(const QStringList &uris)
{
    if (uris.isEmpty())
        return;
    Q_EMIT addUrisRequested(readableUris(uris));
}

qint64 App::addClockNow() const
{
    if (m_addClock)
        return m_addClock();
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void App::setMainWindowActive(bool active)
{
    m_mainFocused = active;
    updateMainActive();
}

void App::updateMainActive()
{
    const bool active = m_mainShown && m_mainFocused;
    if (m_mainActive && !active)
        m_mainInactiveSinceMs = addClockNow();
    m_mainActive = active;
}

void App::requestAdd(const QStringList &uris, AddSource source)
{
    const qint64 since = m_mainInactiveSinceMs < 0 ? -1 : addClockNow() - m_mainInactiveSinceMs;
    // C35 W6: first run is the test MainView latches its first-run page on.
    const bool firstRun = !m_hasServer && !m_demoMode;
    const AddRouting routing = routeAdd(source, firstRun, m_mainActive, since);
    const bool toMain = routing.route == AddRoute::Main;
    qInfo().noquote() << QStringLiteral("add from %1 (%2 source(s)): %3%4")
                             .arg(addSourceName(source))
                             .arg(uris.size())
                             .arg(toMain ? QStringLiteral("main window")
                                         : QStringLiteral("add window"),
                                  routing.raise ? QStringLiteral(", raised") : QString());
    if (routing.raise)
        Q_EMIT raiseRequested();
    if (!toMain)
        Q_EMIT addWindowRequested(readableUris(uris));
    else if (uris.isEmpty())
        Q_EMIT addRequested();
    else
        openUris(uris);
}
// --- end T4.2 -----------------------------------------------------------------------------------

} // namespace omaseed::app
