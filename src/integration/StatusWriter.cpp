#include "integration/StatusWriter.hpp"

#include "core/AltPresets.hpp"
#include "core/AltSpeed.hpp"
#include "core/CategoryModel.hpp"
#include "core/FilterCounts.hpp"
#include "core/GlobalState.hpp"
#include "core/PauseHold.hpp"
#include "core/RowWords.hpp"
#include "core/ScopeSentence.hpp"
#include "core/StateFile.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentFilterModel.hpp"
#include "core/TorrentFolderScan.hpp"
#include "core/TorrentModel.hpp"
#include "core/Version.hpp"
#include "core/engines/qbt/ServerPreferences.hpp"
#include "integration/BarMenu.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QThreadPool>

#include <algorithm>
#include <cstdio>

using namespace omaseed::core;

namespace omaseed::integration {

namespace {

/// C67 WT1: each preset's limits in bytes/s, 0 for none; all 0 until the presets have read
/// the server.
QJsonObject altLimits(const omaseed::core::AltPresets *presets)
{
    const auto pair = [](qint64 dl, qint64 up) {
        return QJsonObject{{QStringLiteral("dl"), dl}, {QStringLiteral("up"), up}};
    };
    const bool known = presets && presets->isLoaded();
    return {{QStringLiteral("off"), known ? pair(presets->offDl(), presets->offUp()) : pair(0, 0)},
            {QStringLiteral("turtle"),
             known ? pair(presets->turtleDl(), presets->turtleUp()) : pair(0, 0)},
            {QStringLiteral("burst"),
             known ? pair(presets->burstDl(), presets->burstUp()) : pair(0, 0)}};
}

constexpr int kRecentLimit = 5;
constexpr int kDownloadsLimit = 5;
/// C67 WT10: the rows each group of the popup may show.
constexpr int kRowsLimit = 3;

const QString kStateSection = QStringLiteral("status");

} // namespace

StatusWriter::StatusWriter(QObject *parent)
    : QObject(parent)
    , m_path(defaultPath())
{
    m_writeTimer.setSingleShot(true);
    connect(&m_writeTimer, &QTimer::timeout, this, &StatusWriter::tick);
    // Restarted by every write: it fires only after `heartbeat` without one.
    m_heartbeatTimer.setSingleShot(true);
    connect(&m_heartbeatTimer, &QTimer::timeout, this, &StatusWriter::heartbeat);
    m_rescanTimer.setSingleShot(true);
    m_rescanTimer.setInterval(1000);
    connect(&m_rescanTimer, &QTimer::timeout, this, &StatusWriter::rescanDownloads);
}

StatusWriter::~StatusWriter() = default;

QString StatusWriter::defaultPath()
{
    // $XDG_RUNTIME_DIR itself, which is where the widget looks: Qt's RuntimeLocation refuses a
    // runtime directory that is not 0700 (an omabox's is 0755) and gives nothing at all.
    QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (runtime.isEmpty())
        runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty())
        runtime = QDir::tempPath();
    return runtime + QStringLiteral("/omaseed/status.json");
}

void StatusWriter::setPath(const QString &path)
{
    m_path = path;
}

void StatusWriter::setIntervals(int minIntervalMs, int heartbeatMs)
{
    m_minInterval = std::max(0, minIntervalMs);
    m_heartbeatInterval = std::max(1, heartbeatMs);
    if (m_heartbeatTimer.isActive())
        m_heartbeatTimer.start(m_heartbeatInterval);
}

void StatusWriter::setClock(std::function<QDateTime()> clock)
{
    m_clock = std::move(clock);
}

QDateTime StatusWriter::now() const
{
    return m_clock ? m_clock() : QDateTime::currentDateTime();
}

// --- sources ---------------------------------------------------------------------------------

void StatusWriter::setEngine(SyncEngine *engine)
{
    if (m_engine)
        disconnect(m_engine, nullptr, this, nullptr);
    m_engine = engine;
    m_milestonesFed = false;
    m_partsValid = false;
    if (!engine)
        return;

    connect(engine, &SyncEngine::synced, this, &StatusWriter::onSynced);
    connect(engine->torrents(), &TorrentModel::updated, this, &StatusWriter::markDirty);
    connect(engine->torrents(), &TorrentModel::countChanged, this, &StatusWriter::markDirty);
    connect(engine->counts(), &FilterCounts::changed, this, &StatusWriter::markDirty);
    connect(engine->categories(), &CategoryModel::countChanged, this, &StatusWriter::markDirty);
    connect(engine->categories(), &CategoryModel::dataChanged, this, &StatusWriter::markDirty);
    // A problem or a failure the log found moves a torrent to needs you (C24 H2).
    connect(engine->torrents(), &TorrentModel::problemsChanged, this, [this]() {
        ++m_troubleRevision;
        markDirty();
    });
    const GlobalState *state = engine->globalState();
    for (const auto signal : {&GlobalState::dlInfoSpeedChanged,
                              &GlobalState::upInfoSpeedChanged,
                              &GlobalState::useAltSpeedLimitsChanged,
                              &GlobalState::dlRateLimitChanged,
                              &GlobalState::upRateLimitChanged,
                              &GlobalState::freeSpaceOnDiskChanged,
                              &GlobalState::connectionStatusChanged,
                              &GlobalState::connectedChanged,
                              &GlobalState::serverVersionChanged,
                              &GlobalState::retryInSecondsChanged}) {
        connect(state, signal, this, &StatusWriter::markDirty);
    }
}

void StatusWriter::setPreferences(ServerPreferences *preferences)
{
    if (m_preferences)
        disconnect(m_preferences, nullptr, this, nullptr);
    m_preferences = preferences;
    if (preferences)
        connect(preferences, &ServerPreferences::valuesChanged, this, &StatusWriter::markDirty);
}

void StatusWriter::setAltSpeed(const omaseed::core::AltSpeed *alt)
{
    if (m_alt)
        disconnect(m_alt, nullptr, this, nullptr);
    m_alt = alt;
    if (alt)
        connect(alt, &omaseed::core::AltSpeed::changed, this, &StatusWriter::markDirty);
    markDirty();
}

void StatusWriter::setAltPresets(const omaseed::core::AltPresets *presets)
{
    if (m_altPresets)
        disconnect(m_altPresets, nullptr, this, nullptr);
    m_altPresets = presets;
    if (presets)
        connect(presets, &omaseed::core::AltPresets::changed, this, &StatusWriter::markDirty);
    markDirty();
}

void StatusWriter::setFilterModel(const TorrentFilterModel *filtered)
{
    m_filtered = filtered;
    m_partsValid = false;
    markDirty();
}

void StatusWriter::setJobs(const QJsonArray &jobs)
{
    if (m_jobs == jobs)
        return;
    m_jobs = jobs;
    markDirty();
}

void StatusWriter::setAsk(bool open, const QString &words, qint64 since)
{
    if (m_askOpen == open && m_askWords == words && m_askSince == since)
        return;
    m_askOpen = open;
    m_askWords = words;
    m_askSince = since;
    markDirty();
}

void StatusWriter::setSkin(const QString &name, const QJsonObject &resolved)
{
    const QByteArray json =
        resolved.isEmpty() ? QByteArray() : QJsonDocument(resolved).toJson(QJsonDocument::Indented);
    if (m_skinName == name && m_skinJson == json)
        return;
    m_skinName = name;
    m_skinJson = json;
    markDirty();
}

QString StatusWriter::skinPath() const
{
    return QFileInfo(m_path).absolutePath() + QStringLiteral("/skin.json");
}

void StatusWriter::writeSkinFile()
{
    if (m_skinJson.isEmpty() || m_skinJson == m_skinWritten)
        return;
    if (writeAtomic(skinPath(), m_skinJson))
        m_skinWritten = m_skinJson;
}

void StatusWriter::setMenu(const BarMenu *menu)
{
    if (m_menu)
        disconnect(m_menu, nullptr, this, nullptr);
    m_menu = menu;
    if (menu)
        connect(menu, &BarMenu::changed, this, &StatusWriter::markDirty);
    markDirty();
}

void StatusWriter::setPauseHold(const omaseed::core::PauseHold *hold)
{
    if (m_pauseHold)
        disconnect(m_pauseHold, nullptr, this, nullptr);
    m_pauseHold = hold;
    if (hold)
        connect(hold, &omaseed::core::PauseHold::changed, this, &StatusWriter::markDirty);
    markDirty();
}

void StatusWriter::setServer(const QString &id, const QString &name, const QUrl &url)
{
    QString hostPort;
    if (url.isValid() && !url.host().isEmpty()) {
        hostPort =
            url.port() > 0 ? QStringLiteral("%1:%2").arg(url.host()).arg(url.port()) : url.host();
    }
    const bool switched = id != m_serverId || hostPort != m_serverHostPort;
    if (switched && m_started)
        saveServerState();
    m_serverId = id;
    m_serverName = name;
    m_serverHostPort = hostPort;
    if (switched) {
        m_milestones.clear();
        m_milestonesFed = false;
        loadServerState();
    }
    markDirty();
}

void StatusWriter::setServerEngine(const QString &engine)
{
    if (m_serverEngine == engine)
        return;
    m_serverEngine = engine;
    markDirty();
}

void StatusWriter::setServerError(const QString &error)
{
    if (m_serverError == error)
        return;
    m_serverError = error;
    markDirty();
}

void StatusWriter::setWindowShown(bool shown)
{
    if (m_windowShown == shown)
        return;
    m_windowShown = shown;
    markDirty();
}

void StatusWriter::setPathMapper(std::function<QString(const QString &)> mapper)
{
    m_pathMapper = std::move(mapper);
}

void StatusWriter::setLibraryCheck(std::function<bool(const QString &, const QString &)> check)
{
    m_libraryCheck = std::move(check);
}

void StatusWriter::setDownloadsFolder(const QString &folder)
{
    if (m_downloadsFolder == folder)
        return;
    m_downloadsFolder = folder;
    if (m_watcher) {
        delete m_watcher;
        m_watcher = nullptr;
    }
    if (!folder.isEmpty()) {
        m_watcher = new QFileSystemWatcher(this);
        if (QFileInfo(folder).isDir())
            m_watcher->addPath(folder);
        connect(m_watcher,
                &QFileSystemWatcher::directoryChanged,
                &m_rescanTimer,
                qOverload<>(&QTimer::start));
    }
    if (m_started)
        rescanDownloads();
}

void StatusWriter::addCompletion(const QString &hash,
                                 const QString &name,
                                 qint64 size,
                                 const QString &category,
                                 const QString &contentPath)
{
    pushRecent(QJsonObject{
        {QStringLiteral("kind"), QStringLiteral("completed")},
        {QStringLiteral("hash"), hash},
        {QStringLiteral("name"), name},
        {QStringLiteral("at"), now().toSecsSinceEpoch()},
        {QStringLiteral("size"), size},
        {QStringLiteral("category"), category},
        {QStringLiteral("path"), m_pathMapper ? m_pathMapper(contentPath) : contentPath},
    });
}

void StatusWriter::pushRecent(const QJsonObject &entry)
{
    m_recent = StatusDigest::pushRecent(m_recent, entry, kRecentLimit);
    saveServerState();
    markDirty();
}

// --- lifecycle -------------------------------------------------------------------------------

void StatusWriter::start()
{
    if (m_started)
        return;
    m_started = true;
    reloadAddCategory();
    m_heartbeatTimer.start(m_heartbeatInterval);
    rescanDownloads();
    markDirty();
}

void StatusWriter::removeFile()
{
    m_writeTimer.stop();
    m_heartbeatTimer.stop();
    m_rescanTimer.stop();
    // A writer that never started owns no file: the one there may be another omaseed's.
    if (!m_started)
        return;
    saveServerState();
    m_started = false;
    QFile::remove(m_path);
    QFile::remove(m_path + QStringLiteral(".tmp"));
    if (!m_skinWritten.isEmpty()) {
        QFile::remove(skinPath());
        QFile::remove(skinPath() + QStringLiteral(".tmp"));
        m_skinWritten.clear();
    }
}

void StatusWriter::markDirty()
{
    if (!m_started || m_writeTimer.isActive())
        return;
    const qint64 since = m_sinceWrite.isValid() ? m_sinceWrite.elapsed() : m_minInterval;
    m_writeTimer.start(int(std::max<qint64>(0, m_minInterval - since)));
}

void StatusWriter::reloadAddCategory()
{
    const QString category = StateFile::readSection(QStringLiteral("widgetAdd"))
                                 .value(QStringLiteral("category"))
                                 .toString();
    if (category == m_addCategory)
        return;
    m_addCategory = category;
    markDirty();
}

void StatusWriter::tick()
{
    write(false);
}

void StatusWriter::write(bool force)
{
    if (!m_started)
        return;
    const QJsonObject next = content();
    if (next == m_lastContent && !force && m_sinceWrite.isValid())
        return;

    // The skin file first, so the status never names a file that isn't there yet.
    writeSkinFile();
    QJsonObject document = next;
    document.insert(QStringLiteral("t"), now().toSecsSinceEpoch());
    if (!writeFile(QJsonDocument(document).toJson(QJsonDocument::Compact)))
        return;
    m_lastContent = next;
    m_sinceWrite.start();
    m_heartbeatTimer.start(m_heartbeatInterval);
    ++m_writeCount;
    Q_EMIT written();
}

void StatusWriter::heartbeat()
{
    if (!m_started)
        return;
    reloadAddCategory();
    // A new day: today's downloads are another list, and landed today starts empty.
    if (m_scanDate != now().date())
        rescanDownloads();
    m_writeTimer.stop();
    write(true);
}

void StatusWriter::onSynced()
{
    if (!m_engine)
        return;

    // #36: only the torrents this poll touched, once the whole list has been seen.
    const TorrentModel *model = m_engine->torrents();
    QList<StatusDigest::RatioMilestones::Crossing> crossings;
    if (m_milestonesFed && model->lastChangeFollows(m_milestonesRevision)) {
        const TorrentModel::Change &change = model->lastChange();
        QList<Torrent> changed;
        changed.reserve(change.changed.size());
        for (const QString &hash : change.changed)
            changed.append(model->torrent(hash));
        crossings = m_milestones.observeChanges(changed, change.removed);
    } else {
        crossings = m_milestones.observe(StatusDigest::torrentsOf(*model));
    }
    m_milestonesFed = true;
    m_milestonesRevision = model->revision();
    for (const auto &crossing : crossings) {
        const Torrent &torrent = m_engine->torrents()->torrent(crossing.hash);
        Q_EMIT milestone(crossing.hash, torrent.name, crossing.ratio);
        pushRecent(QJsonObject{
            {QStringLiteral("kind"), QStringLiteral("milestone")},
            {QStringLiteral("hash"), crossing.hash},
            {QStringLiteral("name"), torrent.name},
            {QStringLiteral("at"), now().toSecsSinceEpoch()},
            {QStringLiteral("ratio"), crossing.ratio},
            {QStringLiteral("path"),
             m_pathMapper ? m_pathMapper(torrent.contentPath) : torrent.contentPath},
        });
    }
    markDirty();
}

// --- downloads -------------------------------------------------------------------------------

void StatusWriter::rescanDownloads()
{
    const int generation = ++m_scanGeneration;
    const QString folder = m_downloadsFolder;
    const QDate today = now().date();
    m_scanDate = today;
    if (folder.isEmpty()) {
        applyDownloads(QJsonArray());
        return;
    }
    // A folder made after the watch was set up: watch it now.
    if (m_watcher && m_watcher->directories().isEmpty() && QFileInfo(folder).isDir())
        m_watcher->addPath(folder);

    // TorrentFolderScan reads and hashes files: never on the GUI thread. Same hop back as
    // App::scanDownloads.
    QPointer<StatusWriter> self(this);
    QThreadPool::globalInstance()->start([self, generation, folder, today]() {
        const QList<FolderTorrent> found = TorrentFolderScan::scan(folder, kDownloadsLimit);
        QJsonArray rows;
        for (const FolderTorrent &torrent : found) {
            if (torrent.modified.date() != today)
                continue;
            rows.append(QJsonObject{
                {QStringLiteral("path"), torrent.path},
                {QStringLiteral("name"), torrent.name},
                {QStringLiteral("size"), torrent.size},
                {QStringLiteral("at"), torrent.modified.toSecsSinceEpoch()},
                {QStringLiteral("infoHashV1"), torrent.infoHashV1},
                {QStringLiteral("infoHashV2"), torrent.infoHashV2},
            });
        }
        QCoreApplication *application = QCoreApplication::instance();
        if (!application)
            return;
        QMetaObject::invokeMethod(
            application,
            [self, generation, rows]() {
                if (self.isNull() || generation != self->m_scanGeneration)
                    return;
                self->applyDownloads(rows);
            },
            Qt::QueuedConnection);
    });
}

void StatusWriter::applyDownloads(const QJsonArray &found)
{
    m_downloads = found;
    markDirty();
}

// --- state.json ------------------------------------------------------------------------------

QString StatusWriter::serverKey() const
{
    if (!m_serverId.isEmpty())
        return m_serverId;
    return m_serverHostPort.isEmpty() ? QStringLiteral("none") : m_serverHostPort;
}

void StatusWriter::loadServerState()
{
    const QJsonObject section = StateFile::readSection(kStateSection);
    m_recent = section.value(QStringLiteral("recent")).toObject().value(serverKey()).toArray();
}

void StatusWriter::saveServerState()
{
    // The section's other keys (a v2 app's "week") are kept as they are.
    QJsonObject section = StateFile::readSection(kStateSection);
    QJsonObject recent = section.value(QStringLiteral("recent")).toObject();
    recent.insert(serverKey(), m_recent);
    section.insert(QStringLiteral("recent"), recent);
    StateFile::writeSection(kStateSection, section);
}

// --- the document ----------------------------------------------------------------------------

bool StatusWriter::writeFile(const QByteArray &bytes)
{
    return writeAtomic(m_path, bytes);
}

bool StatusWriter::writeAtomic(const QString &path, const QByteArray &bytes)
{
    const QFileInfo info(path);
    const QString dir = info.absolutePath();
    if (!QDir().mkpath(dir))
        return false;
    QFile::setPermissions(dir,
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);

    const QString temporary = path + QStringLiteral(".tmp");
    QFile file(temporary);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate,
                   QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        return false;
    }
    // An older .tmp keeps its mode through open(): make sure it is ours alone.
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    const bool wrote = file.write(bytes) == bytes.size() && file.flush();
    file.close();
    if (!wrote) {
        QFile::remove(temporary);
        return false;
    }
    // rename(2) replaces the old file in one step; QFile::rename would refuse to overwrite.
    return std::rename(QFile::encodeName(temporary).constData(),
                       QFile::encodeName(path).constData()) == 0;
}

QJsonObject StatusWriter::snapshot() const
{
    QJsonObject document = content();
    document.insert(QStringLiteral("t"), now().toSecsSinceEpoch());
    return document;
}

const StatusWriter::TorrentParts &StatusWriter::torrentParts(const QDateTime &now) const
{
    const TorrentModel *model = m_engine ? m_engine->torrents() : nullptr;
    const quint64 revision = model ? model->revision() : 0;
    const QDate today = now.date();
    const bool holds = m_partsValid && m_partsModel == model && m_partsRevision == revision &&
                       m_partsDay == today && m_partsTrouble == m_troubleRevision;
    if (holds)
        return m_parts;

    const TorrentFilterModel *filtered = m_filtered.data();
    const qint64 dayStart = QDateTime(today, QTime(0, 0)).toMSecsSinceEpoch();
    ScopeFacts facts;
    QList<const Torrent *> needsYou;
    QList<const Torrent *> arriving;
    QList<const Torrent *> landed;
    for (int row = 0, count = model ? model->rowCount() : 0; row < count; ++row) {
        const Torrent &t = model->torrentAt(row);
        if (t.hash.isEmpty())
            continue;
        const int question =
            TorrentFilterModel::questionOf(t, model->hasLoggedTrouble(t.hash), dayStart);
        facts.add(t, question);
        if (question == TorrentFilterModel::NeedsYou)
            needsYou.append(&t);
        else if (question == TorrentFilterModel::Arriving)
            arriving.append(&t);
        else if (question == TorrentFilterModel::LandedToday)
            landed.append(&t);
    }

    // The row's own words (C24 H6), the window's: what the rows display says of it.
    const auto wordsOf = [filtered](const Torrent &t) {
        return filtered ? filtered->wordsOfHash(t.hash) : RowWords();
    };
    const auto row = [](const Torrent &t, const RowWords &words) {
        return QJsonObject{
            {QStringLiteral("hash"), t.hash},
            {QStringLiteral("name"), t.name},
            {QStringLiteral("meta"), words.meta},
            {QStringLiteral("fact"), words.fact},
            {QStringLiteral("caption"), words.caption},
            {QStringLiteral("sentence"), words.sentence},
        };
    };
    const auto byName = [](const Torrent *a, const Torrent *b) {
        const int compared = a->name.compare(b->name, Qt::CaseInsensitive);
        return compared != 0 ? compared < 0 : a->hash < b->hash;
    };

    m_parts = TorrentParts();
    m_parts.sentence = ScopeSentence::library(facts);

    std::sort(needsYou.begin(), needsYou.end(), byName);
    QJsonArray needsRows;
    for (qsizetype i = 0; i < std::min<qsizetype>(kRowsLimit, needsYou.size()); ++i) {
        const Torrent &t = *needsYou.at(i);
        const RowWords words = wordsOf(t);
        QJsonObject out = row(t, words);
        out.insert(QStringLiteral("fix"), words.fixAction);
        out.insert(QStringLiteral("fixWords"), words.fix);
        needsRows.append(out);
    }
    m_parts.needsYou = QJsonObject{{QStringLiteral("count"), int(needsYou.size())},
                                   {QStringLiteral("rows"), needsRows}};

    // The fastest first; a tie by name, so the list doesn't jump between equal speeds.
    std::sort(arriving.begin(), arriving.end(), [&byName](const Torrent *a, const Torrent *b) {
        return a->dlspeed != b->dlspeed ? a->dlspeed > b->dlspeed : byName(a, b);
    });
    for (qsizetype i = 0; i < std::min<qsizetype>(kRowsLimit, arriving.size()); ++i) {
        const Torrent &t = *arriving.at(i);
        QJsonObject out = row(t, wordsOf(t));
        out.insert(QStringLiteral("kind"), QStringLiteral("download"));
        out.insert(QStringLiteral("progress"), t.progress);
        m_parts.downloads.append(out);
    }

    // Newest first.
    std::sort(landed.begin(), landed.end(), [&byName](const Torrent *a, const Torrent *b) {
        return a->completionOn != b->completionOn ? a->completionOn > b->completionOn
                                                  : byName(a, b);
    });
    for (qsizetype i = 0; i < std::min<qsizetype>(kRowsLimit, landed.size()); ++i) {
        const Torrent &t = *landed.at(i);
        const RowWords words = wordsOf(t);
        m_parts.landed.append(QJsonObject{
            {QStringLiteral("hash"), t.hash},
            {QStringLiteral("name"), t.name},
            {QStringLiteral("meta"), words.meta},
            {QStringLiteral("at"), t.completionOn.toSecsSinceEpoch()},
            {QStringLiteral("path"), m_pathMapper ? m_pathMapper(t.contentPath) : t.contentPath},
        });
    }

    m_partsValid = true;
    m_partsModel = model;
    m_partsRevision = revision;
    m_partsDay = today;
    m_partsTrouble = m_troubleRevision;
    ++m_partsBuilds;
    return m_parts;
}

QJsonObject StatusWriter::content() const
{
    using StatusDigest::roundSignificant;

    const QDateTime current = now();
    const SyncEngine *engine = m_engine.data();
    const GlobalState *state = engine ? engine->globalState() : nullptr;
    const FilterCounts *counts = engine ? engine->counts() : nullptr;
    const TorrentParts &parts = torrentParts(current);
    const bool reachable = state && state->connected();

    QJsonObject document;
    document.insert(QStringLiteral("v"), schemaVersion);
    document.insert(QStringLiteral("pid"), QCoreApplication::applicationPid());
    document.insert(QStringLiteral("app"),
                    QJsonObject{
                        {QStringLiteral("version"), omaseed::core::version()},
                        {QStringLiteral("window"),
                         m_windowShown ? QStringLiteral("shown") : QStringLiteral("hidden")},
                    });

    // qBittorrent says "v5.2.3"; the schema (and every place the app prints it) says "5.2.3".
    QString serverVersion = state ? state->serverVersion() : QString();
    if (serverVersion.startsWith(QLatin1Char('v')))
        serverVersion.remove(0, 1);
    QString error = m_serverError;
    if (!reachable && error.isEmpty() && m_serverHostPort.isEmpty())
        error = QStringLiteral("no server set up");
    document.insert(
        QStringLiteral("server"),
        QJsonObject{
            {QStringLiteral("name"), m_serverName},
            {QStringLiteral("url"), m_serverHostPort},
            {QStringLiteral("version"), serverVersion},
            {QStringLiteral("engine"), m_serverEngine},
            {QStringLiteral("reachable"), reachable},
            {QStringLiteral("error"), reachable ? QString() : error},
            {QStringLiteral("retryIn"), !reachable && state ? state->retryInSeconds() : 0},
        });
    QString connection = state ? state->connectionStatus() : QStringLiteral("disconnected");
    if (!reachable)
        connection = QStringLiteral("disconnected");
    else if (connection.isEmpty())
        connection = QStringLiteral("connected"); // an engine that reports none (Transmission)
    document.insert(QStringLiteral("reachable"), connection);

    const qint64 dl = reachable ? roundSignificant(state->dlInfoSpeed()) : 0;
    const qint64 up = reachable ? roundSignificant(state->upInfoSpeed()) : 0;
    document.insert(QStringLiteral("speed"),
                    QJsonObject{{QStringLiteral("dl"), dl}, {QStringLiteral("up"), up}});
    const bool altOn = state && state->useAltSpeedLimits();
    document.insert(QStringLiteral("alt"),
                    QJsonObject{
                        {QStringLiteral("on"), altOn},
                        {QStringLiteral("dlLimit"), altOn ? state->dlRateLimit() : 0},
                        {QStringLiteral("upLimit"), altOn ? state->upRateLimit() : 0},
                        // docs/31 D12: added within v2; an older widget ignores them.
                        {QStringLiteral("kind"), m_alt ? m_alt->kind() : QStringLiteral("alt")},
                        {QStringLiteral("until"), m_alt ? m_alt->stateUntilText() : QString()},
                        {QStringLiteral("byHand"), m_alt && m_alt->isByHand()},
                        // DECISIONS C36 M8, added within v2: the preset in force, which
                        // Omarchy's Speeds › ticks; `kind` above stays the set's comparison.
                        {QStringLiteral("pick"),
                         m_altPresets ? m_altPresets->current()
                         : altOn      ? QStringLiteral("turtle")
                                      : QStringLiteral("off")},
                        // DECISIONS C67 WT1, WT2 (added within v2): what the widget's three
                        // segments draw, the server's burst length and what a burst hands
                        // back to.
                        {QStringLiteral("limits"), altLimits(m_altPresets)},
                        {QStringLiteral("burstMinutes"),
                         m_altPresets ? m_altPresets->burstMinutes()
                                      : omaseed::core::AltPresets::kDefaultBurstMinutes},
                        {QStringLiteral("then"),
                         m_altPresets ? m_altPresets->burstThen() : QStringLiteral("normal")},
                    });
    document.insert(QStringLiteral("counts"),
                    QJsonObject{
                        {QStringLiteral("all"), counts ? counts->total() : 0},
                        {QStringLiteral("downloading"), counts ? counts->downloading() : 0},
                        {QStringLiteral("seeding"), counts ? counts->seeding() : 0},
                        {QStringLiteral("completed"), counts ? counts->completed() : 0},
                        {QStringLiteral("stopped"), counts ? counts->stopped() : 0},
                        {QStringLiteral("stalled"), counts ? counts->stalled() : 0},
                        {QStringLiteral("checking"), counts ? counts->checking() : 0},
                        {QStringLiteral("errored"), counts ? counts->errored() : 0},
                    });
    document.insert(
        QStringLiteral("disk"),
        QJsonObject{{QStringLiteral("free"),
                     // #357: null while the server can't tell.
                     state && state->freeSpaceOnDisk() >= 0 ? QJsonValue(state->freeSpaceOnDisk())
                                                            : QJsonValue()}});

    // DECISIONS C67 WT10 (v3): what is below the widget's rows, in the app's own words. The
    // share, the hour of upload, the week, keeping alive, top seeders, `active` and `recent`
    // are gone from the file; the figures behind them stay in the app.
    document.insert(QStringLiteral("sentence"), parts.sentence);
    document.insert(QStringLiteral("needsYou"), parts.needsYou);
    QJsonArray arriving = parts.downloads;
    for (const QJsonValue &job : m_jobs)
        arriving.append(job);
    document.insert(QStringLiteral("arriving"), arriving);
    document.insert(QStringLiteral("landed"), parts.landed);
    document.insert(QStringLiteral("ask"),
                    QJsonObject{
                        {QStringLiteral("open"), m_askOpen},
                        {QStringLiteral("words"), m_askOpen ? m_askWords : QString()},
                        {QStringLiteral("since"), m_askOpen ? m_askSince : 0},
                    });
    document.insert(QStringLiteral("skin"),
                    QJsonObject{
                        {QStringLiteral("name"), m_skinName},
                        {QStringLiteral("path"), m_skinJson.isEmpty() ? QString() : skinPath()},
                    });

    // Add: the categories with the folder a torrent lands in, and the server's defaults.
    const QString defaultSavePath =
        m_preferences ? m_preferences->value(QStringLiteral("save_path")).toString() : QString();
    QJsonArray categories;
    if (engine) {
        const CategoryModel *model = engine->categories();
        for (const QString &name : model->names()) {
            QString savePath = model->savePathOf(name);
            // qBittorrent's own rule: a category without a path saves into a folder of its
            // name under the default save path.
            if (savePath.isEmpty() && !defaultSavePath.isEmpty())
                savePath = QDir(defaultSavePath).filePath(name);
            categories.append(QJsonObject{
                {QStringLiteral("name"), name},
                {QStringLiteral("savePath"),
                 m_pathMapper && !savePath.isEmpty() ? m_pathMapper(savePath) : savePath},
            });
        }
    }
    document.insert(QStringLiteral("categories"), categories);
    document.insert(
        QStringLiteral("add"),
        QJsonObject{
            {QStringLiteral("savePath"),
             m_pathMapper && !defaultSavePath.isEmpty() ? m_pathMapper(defaultSavePath)
                                                        : defaultSavePath},
            {QStringLiteral("autoTmm"),
             m_preferences ? m_preferences->value(QStringLiteral("auto_tmm_enabled")).toBool()
                           : false},
            {QStringLiteral("category"), m_addCategory},
        });

    QJsonArray downloads;
    for (const QJsonValue &value : m_downloads) {
        const QJsonObject file = value.toObject();
        const bool inLibrary =
            m_libraryCheck && m_libraryCheck(file.value(QStringLiteral("infoHashV1")).toString(),
                                             file.value(QStringLiteral("infoHashV2")).toString());
        downloads.append(QJsonObject{
            {QStringLiteral("path"), file.value(QStringLiteral("path"))},
            {QStringLiteral("name"), file.value(QStringLiteral("name"))},
            {QStringLiteral("size"), file.value(QStringLiteral("size"))},
            {QStringLiteral("at"), file.value(QStringLiteral("at"))},
            {QStringLiteral("inLibrary"), inLibrary},
        });
    }
    document.insert(QStringLiteral("downloads"), downloads);

    // docs/33 §11 (D24): the servers and the shared menu, added within v2 (board 31 D12's
    // rule): a widget that does not know them shows its popup as before.
    document.insert(QStringLiteral("servers"), m_menu ? m_menu->serversJson() : QJsonArray());
    document.insert(QStringLiteral("menu"), m_menu ? m_menu->menuJson() : QJsonArray());
    // DECISIONS C36 M10: the torrents Pause Torrents holds on the current server, 0 when none,
    // added within v2 so Omarchy's menu can show Resume Torrents only while a pause is held
    // (`jq '.paused.count > 0'`).
    document.insert(QStringLiteral("paused"),
                    QJsonObject{{QStringLiteral("count"), m_pauseHold ? m_pauseHold->count() : 0}});
    return document;
}

} // namespace omaseed::integration
