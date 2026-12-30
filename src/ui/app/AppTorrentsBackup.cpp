// App's #33 block (docs/24 §4, §5, §7): a qBittorrent's torrents exported to a file and
// imported back, from Settings › qBittorrent › Backup. Kept out of App.cpp so it reads as one
// piece; the declarations sit at the end of App.hpp.
//
// #88 (docs/57 §3, §4; docs/DECISIONS.md C40 X1, X3): a Transmission's torrents are exported
// from Settings › Transmission › Backup by its own exporter, which reads the .torrent files
// from the daemon's disk; App asks beforehand whether this machine can, and remembers the
// folder a person gives for them.
//
// #88 (docs/57 §5, §6; C40 X4–X8): a file is imported into a Transmission by its own importer,
// from the same sheet; the result repeats what it can't keep, names the torrents it couldn't
// put where the file says, and the links it added are finished from the journal once their
// details arrive (finishImportedLinks).
//
// #88 (docs/57 §3–§6): a Deluge does both the same way, by its own exporter and importer. It
// may not tell where its .torrent files are (the row then offers their folder at once), it
// keeps one label per torrent, made first when the daemon lacks it, and with its Label plugin
// off no label is set: the sheet says so before and the result after.
#include "ui/app/App.hpp"

#include "core/CheckedStart.hpp"
#include "core/Format.hpp"
#include "core/LibraryCrossing.hpp"
#include "core/OmaseedBackup.hpp"
#include "core/RemovedKeep.hpp"
#include "core/TorrentShapes.hpp"
#include "core/Version.hpp"
#include "core/engines/deluge/DelugeEngine.hpp"
#include "core/engines/deluge/DelugeTorrentsExport.hpp"
#include "core/engines/deluge/DelugeTorrentsImport.hpp"
#include "core/engines/qbt/QbtEngine.hpp"
#include "core/engines/transmission/TransmissionEngine.hpp"
#include "core/engines/transmission/TransmissionTorrentsExport.hpp"
#include "core/engines/transmission/TransmissionTorrentsImport.hpp"

#include <QCoreApplication>
#include <QDate>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QWindow>

#include <algorithm>
#include <memory>

namespace omaseed::app {

using namespace omaseed::core;

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("App", text);
}

QString count(int n, const char *one, const char *many)
{
    return n == 1 ? tr(one) : tr(many).arg(n);
}

/// An engine a file or a server names, one this build doesn't know read as qBittorrent
/// (docs/DECISIONS.md C40 X1).
EngineKind knownEngine(EngineKind kind)
{
    return kind == EngineKind::Unknown ? EngineKind::Qbittorrent : kind;
}

/// The saved server a torrents file was exported from (its manifest's address), when it is
/// one omaseed knows other than `self`.
std::optional<Server>
savedSource(const QList<Server> &servers, const QString &self, const TorrentsManifest &manifest)
{
    const QString key = OmaseedBackup::addressKey(QUrl(manifest.serverUrl));
    for (const Server &server : servers) {
        if (server.id != self && OmaseedBackup::addressKey(server.url) == key)
            return server;
    }
    return std::nullopt;
}

/// "category", "tag" or "label".
QString nameKindText(LibraryCrossing::NameKind kind)
{
    switch (kind) {
    case LibraryCrossing::NameKind::Category:
        return tr("category");
    case LibraryCrossing::NameKind::Tag:
        return tr("tag");
    case LibraryCrossing::NameKind::Label:
        break;
    }
    return tr("label");
}

/// The names block of a crossing import (docs/57 §5, C40 X4): one row per thing a source
/// name becomes on `to`, `{name, kind, to, left}`.
QVariantList crossingNames(EngineKind from, EngineKind to, const QList<TorrentRecord> &records)
{
    QVariantList out;
    for (const LibraryCrossing::Name &name : LibraryCrossing::names(from, to, records)) {
        for (const LibraryCrossing::Outcome &outcome : name.outcomes) {
            QString target = outcome.name;
            // As TorrentsImport::groupingHere sends it: qBittorrent takes no comma in a tag.
            if (to == EngineKind::Qbittorrent && outcome.kind == LibraryCrossing::NameKind::Tag)
                target = target.replace(QLatin1Char(','), QLatin1Char(' ')).simplified();
            out.append(QVariantMap{
                {QStringLiteral("name"), name.name},
                {QStringLiteral("kind"), nameKindText(name.kind)},
                {QStringLiteral("to"),
                 outcome.kept ? QStringLiteral("%1 %2").arg(nameKindText(outcome.kind), target)
                              : tr("left behind")},
                {QStringLiteral("left"), !outcome.kept}});
        }
    }
    return out;
}

/// The "can't be kept" lines of a crossing import (C40 X5; C62 XC1–XC4): one counted line per
/// thing `to` has no counterpart for, the same before the import (the sheet) and after it
/// (the result), each `{text, mark}`: "red" for torrents that can't be added (they stay on
/// the source only), "yellow" for the rest. Empty when it keeps everything.
QVariantList lossLines(EngineKind from, EngineKind to, const QList<LibraryCrossing::Loss> &losses)
{
    const QString engine = engineDisplayName(to);
    const QString source = engineDisplayName(from);
    // `one` names the engine as %1; `many` the count as %1 and the engine as %2.
    const auto line = [&engine](int n, const char *one, const char *many) {
        return n == 1 ? tr(one).arg(engine) : tr(many).arg(n).arg(engine);
    };
    QVariantList out;
    const auto add = [&out](const QString &text, bool red = false) {
        out.append(QVariantMap{
            {QStringLiteral("text"), text},
            {QStringLiteral("mark"), red ? QStringLiteral("red") : QStringLiteral("yellow")}});
    };
    for (const LibraryCrossing::Loss &loss : losses) {
        const int n = loss.torrents;
        switch (loss.kind) {
        case LibraryCrossing::LossKind::CantAdd:
            // C62 XC1: never sent, so red: they stay on the source only.
            add(QCoreApplication::translate(
                    "App",
                    "%n can't be added: %1 reads no v2-only torrent, nor a hybrid whose "
                    "padding repeats a name",
                    nullptr,
                    n)
                    .arg(engine),
                true);
            break;
        case LibraryCrossing::LossKind::HybridPadded:
            // C62 XC2 b: said before the import, with what is written.
            add(QCoreApplication::translate(
                    "App",
                    "%n have padding between their files: %1 counts it, and %2 never writes it. "
                    "omaseed writes it beside their files (zeros, %3, sparse) so their check "
                    "passes",
                    nullptr,
                    n)
                    .arg(engine, source, Format::size(loss.bytes)));
            break;
        case LibraryCrossing::LossKind::HybridShort:
            add(QCoreApplication::translate(
                    "App",
                    "%n have padding between their files: %1 counts it, and %2 never writes it. "
                    "They stay stopped short of 100 %; started, they fetch it from peers",
                    nullptr,
                    n)
                    .arg(engine, source));
            break;
        case LibraryCrossing::LossKind::NoTopFolder:
            // C62 XC4.
            add(QCoreApplication::translate(
                    "App",
                    "%n are saved without their top folder: %1 keeps one, so they stay stopped",
                    nullptr,
                    n)
                    .arg(engine));
            break;
        case LibraryCrossing::LossKind::PartialNames:
            // DECISIONS C64: with the switch at its end on, the run holds the setting off.
            add(QCoreApplication::translate(
                    "App",
                    "%n will stay short of 100 %: Transmission names their unfinished files "
                    ".part, and %1 would then no longer find them",
                    nullptr,
                    n)
                    .arg(source));
            {
                QVariantMap withSwitch = out.last().toMap();
                withSwitch.insert(QStringLiteral("toggle"), QStringLiteral("keepNames"));
                out.last() = withSwitch;
            }
            break;
        case LibraryCrossing::LossKind::GroupingNames:
            add(line(n,
                     "1 has tags or labels %1 can't keep: it keeps one label",
                     "%1 have tags or labels %2 can't keep: it keeps one label"));
            break;
        case LibraryCrossing::LossKind::SeedingTimeLimit:
            add(line(n,
                     "1 has a seeding-time limit: %1 has none",
                     "%1 have a seeding-time limit: %2 has none"));
            break;
        case LibraryCrossing::LossKind::IdleLimit:
            add(line(n, "1 has an idle limit: %1 has none", "%1 have an idle limit: %2 has none"));
            break;
        case LibraryCrossing::LossKind::ShareLimitAction:
            add(to == EngineKind::Deluge
                    ? line(n,
                           "1 does something other than stop at its limit: %1 stops or "
                           "removes",
                           "%1 do something other than stop at their limit: %2 stops or "
                           "removes")
                    : line(n,
                           "1 does something other than stop at its limit: %1 only stops",
                           "%1 do something other than stop at their limit: %2 only "
                           "stops"));
            break;
        case LibraryCrossing::LossKind::AutoManagement:
            add(count(n,
                      "1 is managed automatically by its category's folder: it keeps the "
                      "folder it is in",
                      "%1 are managed automatically by their category's folder: they keep "
                      "the folder they are in"));
            break;
        case LibraryCrossing::LossKind::IncompleteFolder:
            add(line(n,
                     "1 has an incomplete folder of its own: %1 has none",
                     "%1 have an incomplete folder of their own: %2 has none"));
            break;
        }
    }
    return out;
}

/// Up to three of `names`, then "and N more".
QString firstNames(const QStringList &names)
{
    const QString shown = names.mid(0, 3).join(QStringLiteral(", "));
    return names.size() > 3 ? tr("%1, and %2 more").arg(shown).arg(names.size() - 3) : shown;
}

/// `path` with the home folder written as `~`.
QString tilde(const QString &path)
{
    const QString home = QDir::homePath();
    return path.startsWith(home + QLatin1Char('/')) ? QStringLiteral("~") + path.mid(home.size())
                                                    : path;
}

/// A server's name as part of a file name: "home", "seedbox-2".
QString stem(const QString &name)
{
    QString out = name.toLower();
    out.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    out.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    return out.isEmpty() ? QStringLiteral("server") : out;
}

/// "torrents-public-2026-10-16.omaseed-torrents": what the export proposes for `server`.
QString exportName(const QString &server)
{
    return QStringLiteral("torrents-") + stem(server) + QLatin1Char('-') +
           QDate::currentDate().toString(Qt::ISODate) + TorrentsBackup::kSuffix;
}

/// Whether an engine's .torrent files are read from here, whichever engine answered: its
/// exporter's Reach (C40 X3).
struct FilesReach
{
    bool valid = false;
    bool readable = false;
    QString daemonFolder;
};

/// Asks `Exporter::reach` and hands `then` the answer in the one shape.
template<typename Exporter, typename Engine>
void askReach(Engine *engine,
              const QString &folder,
              QObject *context,
              std::function<void(const FilesReach &)> then)
{
    Exporter::reach(engine, folder, context)
        ->then(context, [then = std::move(then)](const Result<typename Exporter::Reach> &reach) {
            then(reach.isValid()
                     ? FilesReach{true, reach.value().readable, reach.value().daemonFolder}
                     : FilesReach());
        });
}

/// The portal's chooser, as a dialog of our window (AppHelpers.hpp's runPicker, see there).
QStringList pick(QFileDialog &dialog, QWindow *window)
{
    if (window) {
        dialog.winId();
        dialog.windowHandle()->setTransientParent(window);
    }
    return dialog.exec() == QDialog::Accepted ? dialog.selectedFiles() : QStringList();
}

} // namespace

void App::setTorrentsRunning(const QString &what, const QString &progress)
{
    m_torrentsRunning = what;
    m_torrentsProgress = progress;
    Q_EMIT torrentsBackupChanged();
}

TransmissionEngine *App::transmissionEngine() const
{
    return m_transmission != nullptr && m_client == m_transmission ? m_transmission : nullptr;
}

DelugeEngine *App::delugeEngine() const
{
    return m_deluge != nullptr && m_client == m_deluge ? m_deluge : nullptr;
}

QString App::torrentsExportSummary() const
{
    TorrentModel *model = m_engine->torrents();
    const int n = model->count();
    if (n == 0)
        return tr("No torrents to export yet.");
    // docs/57 §3: Transmission's words; where its .torrent files are read from follows in
    // the row, by what torrentFilesReach says (C40 X3).
    if (transmissionEngine() != nullptr)
        return tr("%n torrents with their folders, labels, limits and renames, in one private "
                  "file.",
                  nullptr,
                  n);
    // A Deluge keeps one label per torrent (C40 X4).
    if (delugeEngine() != nullptr)
        return tr("%n torrents with their folders, label, limits and renames, in one private "
                  "file.",
                  nullptr,
                  n);
    qint64 bytes = 0;
    int magnets = 0;
    for (int row = 0; row < n; ++row) {
        const Torrent &t = model->torrentAt(row);
        bytes += std::max<qint64>(0, t.size);
        if (t.totalSize < 0)
            ++magnets;
    }
    QString text =
        tr("%n torrents with their save paths, categories, tags and limits.", nullptr, n);
    text += QLatin1Char(' ') + tr("The %1 of files stay where they are.").arg(Format::size(bytes));
    if (magnets > 0)
        text += QLatin1Char(' ') + count(magnets,
                                         "1 magnet without metadata goes in as a link.",
                                         "%1 magnets without metadata go in as links.");
    // docs/34 D2 a: the file it would be, with the server in its name.
    text += QLatin1Char(' ') + tr("Saved as %1.").arg(exportName(m_server.name));
    return text;
}

QString App::pickTorrentsExportPath() const
{
    const QString suggested = QDir::homePath() + QLatin1Char('/') + exportName(m_server.name);
    QFileDialog dialog(nullptr,
                       // The engine's name: "Export qBittorrent's torrents", "Export
                       // Transmission's torrents", "Export Deluge's torrents" (C40 X1).
                       tr("Export %1's torrents")
                           .arg(transmissionEngine() != nullptr || delugeEngine() != nullptr
                                    ? serverEngineName()
                                    : QStringLiteral("qBittorrent")),
                       suggested,
                       tr("omaseed torrents (*.omaseed-torrents)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    QString path = pick(dialog, m_dialogParent).value(0);
    if (!path.isEmpty() && !path.endsWith(TorrentsBackup::kSuffix))
        path += TorrentsBackup::kSuffix;
    return path;
}

// --- #88: where a Transmission's or a Deluge's .torrent files are (C40 X3) --------------------

QString App::torrentFilesFolder() const
{
    return tilde(m_torrentFilesFrom.isEmpty() ? m_torrentFilesDaemonFolder : m_torrentFilesFrom);
}

void App::setTorrentFilesReach(const QString &reach, const QString &note)
{
    m_torrentFilesReach = reach;
    m_torrentFilesNote = note;
    Q_EMIT torrentFilesChanged();
}

void App::rememberTorrentsFolder(const QString &folder)
{
    m_server.torrentsFolder = folder;
    // A server from the environment is in no file: the folder then lasts the run.
    std::optional<Server> saved = m_servers->byId(m_server.id);
    if (saved && saved->torrentsFolder != folder) {
        saved->torrentsFolder = folder;
        if (!m_servers->update(*saved))
            sayServersNotSaved();
    }
}

void App::askTorrentFilesReach(const QString &folder,
                               std::function<void(bool, bool, const QString &)> then)
{
    const auto answer = [then = std::move(then)](const FilesReach &reach) {
        then(reach.valid, reach.readable, reach.daemonFolder);
    };
    if (TransmissionEngine *transmission = transmissionEngine())
        askReach<TransmissionTorrentsExport>(transmission, folder, this, answer);
    else if (DelugeEngine *deluge = delugeEngine())
        askReach<DelugeTorrentsExport>(deluge, folder, this, answer);
    else
        answer(FilesReach());
}

void App::refreshTorrentFilesReach()
{
    refreshTorrentsPartial();
    const int ask = ++m_torrentFilesAsk;
    const bool keepsFiles = transmissionEngine() != nullptr || delugeEngine() != nullptr;
    if (!keepsFiles || m_demoMode || !m_hasServer || !m_engine->globalState()->connected()) {
        m_torrentFilesFrom.clear();
        m_torrentFilesDaemonFolder.clear();
        setTorrentFilesReach(QString());
        return;
    }
    const QString remembered = m_server.torrentsFolder;
    setTorrentFilesReach(QStringLiteral("asking"), m_torrentFilesNote);
    // A Deluge that doesn't tell its folder answers not readable with none: the row offers
    // "their folder…" and "export links…" straight away.
    const auto settle =
        [this, ask](bool valid, bool readable, const QString &daemonFolder, const QString &from) {
            if (ask != m_torrentFilesAsk)
                return;
            if (valid)
                m_torrentFilesDaemonFolder = daemonFolder;
            m_torrentFilesFrom = readable ? from : QString();
            setTorrentFilesReach(readable ? QStringLiteral("readable")
                                          : QStringLiteral("unreadable"),
                                 m_torrentFilesNote);
        };
    askTorrentFilesReach(
        remembered,
        [this, ask, remembered, settle](bool valid, bool readable, const QString &daemonFolder) {
            if (ask != m_torrentFilesAsk)
                return;
            const bool still = transmissionEngine() != nullptr || delugeEngine() != nullptr;
            if (remembered.isEmpty() || !still || (valid && readable)) {
                settle(valid, readable, daemonFolder, remembered);
                return;
            }
            // The folder given no longer holds them: where the daemon says, before the row
            // goes back to offering (C40 X3).
            askTorrentFilesReach(
                QString(), [settle](bool directValid, bool directReadable, const QString &folder) {
                    settle(directValid, directReadable, folder, QString());
                });
        });
}

void App::refreshTorrentsPartial()
{
    const int ask = ++m_torrentsPartialAsk;
    const auto set = [this](int count, bool disksSeen, bool setting) {
        if (count == m_torrentsPartialCount && disksSeen == m_torrentsPartialDisksSeen &&
            setting == m_torrentsPartialSetting)
            return;
        m_torrentsPartialCount = count;
        m_torrentsPartialDisksSeen = disksSeen;
        m_torrentsPartialSetting = setting;
        Q_EMIT torrentsPartialChanged();
    };
    TransmissionEngine *transmission = transmissionEngine();
    if (transmission == nullptr || m_demoMode || !m_hasServer ||
        !m_engine->globalState()->connected()) {
        set(0, false, false);
        return;
    }
    // DECISIONS C66 PB1: where this machine sees the daemon's folders (the path map), the
    // count is of torrents with a .part file. One session_get and one torrent_get.
    TransmissionTorrentsExport::partialFiles(
        transmission,
        [this](const QString &serverPath) { return m_freeSpace.localPathFor(serverPath); },
        this)
        ->then(this,
               [this, ask, transmission, set](
                   const Result<TransmissionTorrentsExport::PartialFiles> &r) {
                   if (ask != m_torrentsPartialAsk || transmissionEngine() != transmission)
                       return;
                   // Not answered: nothing is offered rather than a count that may be wrong.
                   if (r.isError()) {
                       set(0, false, false);
                       return;
                   }
                   set(r.value().count(), r.value().disksSeen, r.value().renamePartialFiles);
               });
}

void App::pickTorrentFilesFolder()
{
    if (transmissionEngine() == nullptr && delugeEngine() == nullptr)
        return;
    QFileDialog dialog(nullptr,
                       tr("The folder of %1's .torrent files").arg(m_server.name),
                       m_server.torrentsFolder.isEmpty() ? QDir::homePath()
                                                         : m_server.torrentsFolder);
    dialog.setFileMode(QFileDialog::Directory);
    dialog.setOption(QFileDialog::ShowDirsOnly);
    useTorrentFilesFolder(pick(dialog, m_dialogParent).value(0));
}

void App::useTorrentFilesFolder(const QString &folder)
{
    const bool keepsFiles = transmissionEngine() != nullptr || delugeEngine() != nullptr;
    if (folder.isEmpty() || !keepsFiles || !m_engine->globalState()->connected())
        return;
    const int ask = ++m_torrentFilesAsk;
    const QString before = m_torrentFilesReach == QLatin1String("readable")
                               ? m_torrentFilesReach
                               : QStringLiteral("unreadable");
    setTorrentFilesReach(QStringLiteral("asking"));
    askTorrentFilesReach(folder,
                         [this, ask, folder, before, name = m_server.name](
                             bool valid, bool readable, const QString &daemonFolder) {
                             if (ask != m_torrentFilesAsk)
                                 return;
                             if (valid)
                                 m_torrentFilesDaemonFolder = daemonFolder;
                             if (!valid || !readable) {
                                 // Nothing is kept, and the row keeps offering.
                                 setTorrentFilesReach(
                                     before,
                                     tr("That folder doesn't hold %1's .torrent files.").arg(name));
                                 return;
                             }
                             rememberTorrentsFolder(folder);
                             m_torrentFilesFrom = folder;
                             setTorrentFilesReach(QStringLiteral("readable"));
                         });
}

QString App::torrentsExportNames(const TorrentsExport::Outcome &o, bool nameBack, int partial) const
{
    using PartialNames = TorrentsImportPlan::PartialNames;
    // C66 PB2 off by the switch: the pane's line said so; the result says it again.
    if (!nameBack) {
        if (partial <= 0 || !o.ok)
            return {};
        return QCoreApplication::translate(
            "App",
            "%n may have unfinished files named .part: qBittorrent or Deluge would not find them.",
            nullptr,
            partial);
    }
    // C66 PB4, in C64 PN3's words: what became of "Add .part to unfinished files".
    const int named = o.namedBack;
    switch (o.partialNames) {
    case PartialNames::Untouched:
        // The setting was already off: the checks alone named the files back.
        if (named > 0 && o.ok)
            return QCoreApplication::translate(
                "App",
                "%n torrents have their unfinished files' names back from .part; Add .part to "
                "unfinished files was already off.",
                nullptr,
                named);
        return {};
    case PartialNames::OffAndBack:
        if (!o.ok)
            return tr("Add .part to unfinished files is on again.");
        if (named > 0)
            return QCoreApplication::translate(
                "App",
                "%n torrents have their unfinished files' names back from .part: Add .part to "
                "unfinished files was off while they were checked and is on again. A recheck "
                "while it is on names them .part again (Settings › Transmission › Downloads and "
                "files).",
                nullptr,
                named);
        return {};
    case PartialNames::StillOff:
        return tr("Add .part to unfinished files is still off: files were being checked. "
                  "omaseed turns it back on once they are done; it is in Settings › "
                  "Transmission › Downloads and files.");
    case PartialNames::ChangedMeanwhile:
        if (named > 0)
            return QCoreApplication::translate(
                "App",
                "Add .part to unfinished files was turned on again during the checks, not by "
                "omaseed: %n may still have files named .part.",
                nullptr,
                named);
        return {};
    case PartialNames::NotTurnedOff:
        if (named > 0)
            return QCoreApplication::translate(
                       "App",
                       "Add .part to unfinished files couldn't be turned off (%1): %n may still "
                       "have files named .part.",
                       nullptr,
                       named)
                .arg(o.partialNamesWhy);
        return {};
    }
    return {};
}

void App::exportTorrents(const QString &path, bool nameBack)
{
    if (path.isEmpty())
        return;
    if (!m_torrentsRunning.isEmpty()) {
        Q_EMIT torrentsExportFinished(tr("Not exported: another export or import is running."),
                                      false);
        return;
    }
    if (m_demoMode || !m_hasServer || !m_engine->globalState()->connected()) {
        Q_EMIT torrentsExportFinished(tr("Not exported: %1 is not connected.").arg(m_server.name),
                                      false);
        return;
    }
    // The engine's own exporter (docs/DECISIONS.md C40 X1): qBittorrent's reads the Web API,
    // Transmission's and Deluge's the daemon's disk for the .torrent files.
    TransmissionEngine *transmission = transmissionEngine();
    DelugeEngine *deluge = delugeEngine();
    if (!m_features.torrentsExport ||
        (qbtEngine() == nullptr && transmission == nullptr && deluge == nullptr)) {
        Q_EMIT torrentsExportFinished(
            tr("Not exported: %1 cannot export its torrents.").arg(m_server.name), false);
        return;
    }
    // Magnets that never got their metadata are links on any engine; past them, a link is a
    // .torrent this machine couldn't read (C40 X3).
    int bare = 0;
    for (int row = 0; row < m_engine->torrents()->count(); ++row)
        bare += m_engine->torrents()->torrentAt(row).totalSize < 0 ? 1 : 0;
    const auto progressed = [this](int done, int total) {
        setTorrentsRunning(QStringLiteral("export"),
                           tr("exporting %1 of %2…").arg(done).arg(total));
    };
    // C66 PB2: the switch acts on a Transmission alone; the count the pane showed, for the
    // result's words when it was off.
    nameBack = nameBack && transmission != nullptr;
    const int partial = transmission != nullptr ? m_torrentsPartialCount : 0;
    const ServerSession session = m_sessions.current();
    const auto finished = [this, session, was = m_server.name, bare, nameBack, partial](
                              QObject *exporter, const TorrentsExport::Outcome &outcome) {
        exporter->deleteLater();
        const QString name = nameNow(session, was);
        setTorrentsRunning(QString());
        const QString names = torrentsExportNames(outcome, nameBack, partial);
        const auto withNames = [&names](const QString &text) {
            return names.isEmpty() ? text : text + QLatin1Char(' ') + names;
        };
        // The checks named files back: the pane counts again.
        if (nameBack)
            refreshTorrentsPartial();
        if (outcome.cancelled) {
            Q_EMIT torrentsExportFinished(withNames(tr("Export stopped; no file was written.")),
                                          false);
            return;
        }
        if (!outcome.ok) {
            Q_EMIT torrentsExportFinished(withNames(tr("Not exported: %1").arg(outcome.error)),
                                          false);
            return;
        }
        // docs/34 D2 a: the result names the server.
        QString text = outcome.torrents == 1
                           ? tr("Exported %1's 1 torrent to %2.").arg(name, tilde(outcome.path))
                           : tr("Exported %1's %2 torrents to %3.")
                                 .arg(name)
                                 .arg(outcome.torrents)
                                 .arg(tilde(outcome.path));
        const int links = outcome.magnets - int(outcome.damagedLinks.size());
        if (links > bare)
            text += QLatin1Char(' ') +
                    count(links,
                          "1 went in as a link: omaseed couldn't read its .torrent file.",
                          "%1 went in as links: omaseed couldn't read their .torrent files.");
        else if (links > 0)
            text += QLatin1Char(' ') +
                    count(links, "1 magnet went in as a link.", "%1 magnets went in as links.");
        if (outcome.gone > 0)
            text += QLatin1Char(' ') + count(outcome.gone,
                                             "1 torrent deleted meanwhile was left out.",
                                             "%1 torrents deleted meanwhile were left out.");
        // C85 RC6: a .torrent that came damaged, by name: out of the file, or its link in it.
        const QStringList &damaged = outcome.damaged;
        if (damaged.size() == 1)
            text += QLatin1Char(' ') +
                    tr("%1 was left out: its .torrent came damaged.").arg(damaged.constFirst());
        else if (!damaged.isEmpty())
            text +=
                QLatin1Char(' ') + tr("%1 torrents were left out, their .torrent files "
                                      "damaged: %2.")
                                       .arg(QString::number(damaged.size()), firstNames(damaged));
        const QStringList &linked = outcome.damagedLinks;
        if (linked.size() == 1)
            text += QLatin1Char(' ') +
                    tr("%1 went in as a link: its .torrent is damaged.").arg(linked.constFirst());
        else if (!linked.isEmpty())
            text += QLatin1Char(' ') + tr("%1 went in as links, their .torrent files damaged: %2.")
                                           .arg(QString::number(linked.size()), firstNames(linked));
        text = withNames(text);
        qInfo().noquote() << QStringLiteral("torrents: %1").arg(text);
        Q_EMIT torrentsExportFinished(text, true);
    };
    setTorrentsRunning(QStringLiteral("export"), tr("exporting…"));
    // One exporter, whichever engine's: they share start, progress and finished.
    const auto run = [this, path, progressed, finished](auto *exporter) {
        using Exporter = std::remove_pointer_t<decltype(exporter)>;
        connect(exporter, &Exporter::progress, this, progressed);
        connect(exporter,
                &Exporter::finished,
                this,
                [exporter, finished](const TorrentsExport::Outcome &outcome) {
                    finished(exporter, outcome);
                });
        endWithServer(exporter);
        exporter->start(path, m_server.name, m_server.url.toString(), omaseed::core::version());
    };
    // The folder given for this server, while the last look found the files under it;
    // otherwise where the daemon says, and a file that isn't there goes in as a link.
    const QString folder = m_torrentFilesReach == QLatin1String("readable")
                               ? m_torrentFilesFrom
                               : m_server.torrentsFolder;
    if (transmission != nullptr) {
        auto *exporter = new TransmissionTorrentsExport(transmission, this);
        m_transmissionExport = exporter;
        exporter->setTorrentsFolder(folder);
        exporter->setLocalPathFor(
            [this](const QString &serverPath) { return m_freeSpace.localPathFor(serverPath); });
        if (nameBack) {
            // C66 PB2: the setting held off is said in the import's journal, which is one
            // run's at a time: a look at its links gives way, as for an import.
            if (m_linksFinisher)
                m_linksFinisher->cancel();
            exporter->setNameBack(true);
            if (m_exportPollMs > 0)
                exporter->setPollMs(m_exportPollMs);
            exporter->setJournalPath(TorrentsImport::Journal::pathFor(m_server.id));
            connect(
                exporter, &TransmissionTorrentsExport::checking, this, [this](int done, int total) {
                    setTorrentsRunning(
                        QStringLiteral("export"),
                        tr("checking unfinished torrents: %1 of %2 done…").arg(done).arg(total));
                });
        }
        run(exporter);
    } else if (deluge != nullptr) {
        auto *exporter = new DelugeTorrentsExport(deluge, this);
        m_delugeExport = exporter;
        exporter->setTorrentsFolder(folder);
        run(exporter);
    } else {
        auto *exporter = new TorrentsExport(qbtEngine(), this);
        m_torrentsExport = exporter;
        run(exporter);
    }
}

QString App::pickTorrentsImportFile() const
{
    QFileDialog dialog(nullptr,
                       // A file from any engine goes into a Transmission or a Deluge (C40 X1).
                       transmissionEngine() != nullptr || delugeEngine() != nullptr
                           ? tr("Import torrents into %1").arg(m_server.name)
                           : tr("Import qBittorrent's torrents"),
                       QDir::homePath(),
                       tr("omaseed torrents (*.omaseed-torrents);;All files (*)"));
    dialog.setFileMode(QFileDialog::ExistingFile);
    return pick(dialog, m_dialogParent).value(0);
}

QString App::readTorrentsImport(const QString &path)
{
    m_torrentsFile.reset();
    if (path.isEmpty())
        return tr("No file was chosen.");
    if (!m_torrentsRunning.isEmpty())
        return tr("Another export or import is running.");
    if (m_demoMode || !m_hasServer || !m_engine->globalState()->connected())
        return tr("%1 is not connected.").arg(m_server.name);
    QString error;
    std::optional<TorrentsBackup::Contents> contents = TorrentsBackup::read(path, &error);
    if (!contents)
        return tr("Not imported: %1.").arg(error);
    m_torrentsFile = std::move(contents);
    m_torrentsShapes.clear();

    // C62 XC1, XC2, XC4 (#257): into a Transmission from another engine's file, each
    // .torrent's shape (v2-only, padding) is read too, off the UI thread, beside the server's
    // read; the sheet opens once both are in.
    struct Pending
    {
        int waiting = 1;
        TorrentsImport::Here here;
        QString failure;
        LibraryCrossing::Shapes shapes;
    };
    auto pending = std::make_shared<Pending>();
    const bool shapes = transmissionEngine() != nullptr &&
                        knownEngine(m_torrentsFile->manifest.engine) != EngineKind::Transmission;
    if (shapes)
        ++pending->waiting;
    const int which = ++m_torrentsRead;
    const auto settle =
        [this, which, pending, name = m_server.name, session = m_sessions.current()] {
            if (--pending->waiting > 0 || which != m_torrentsRead || !m_torrentsFile)
                return;
            if (session.over()) // the shapes may be in last
                pending->failure = tr("the server was switched");
            setTorrentsRunning(QString());
            if (!pending->failure.isEmpty()) {
                m_torrentsFile.reset();
                Q_EMIT torrentsImportRead({{QStringLiteral("ok"), false},
                                           {QStringLiteral("error"),
                                            tr("Could not read %1's torrents: %2")
                                                .arg(nameNow(session, name), pending->failure)}});
                return;
            }
            m_torrentsShapes = std::move(pending->shapes);
            m_torrentsPlan = torrentsPlanHere(*m_torrentsFile, pending->here);
            Q_EMIT torrentsImportRead(torrentsImportInfo());
        };
    setTorrentsRunning(QStringLiteral("read"), tr("reading %1…").arg(m_server.name));
    readServerHere([pending, settle](const TorrentsImport::Here &here, const QString &failure) {
        pending->here = here;
        pending->failure = failure;
        settle();
    });
    if (shapes) {
        // The pool, as the add's .torrent parse (AppAdd.cpp): the worker touches nothing of
        // App's and hops back through the application object.
        QPointer<App> self(this);
        QThreadPool::globalInstance()->start([self, file = *m_torrentsFile, pending, settle]() {
            QString error;
            LibraryCrossing::Shapes read = TorrentShapes::read(file, &error);
            if (!error.isEmpty())
                qWarning("torrents: shapes not read: %s", qPrintable(error));
            QCoreApplication *application = QCoreApplication::instance();
            if (!application)
                return;
            QMetaObject::invokeMethod(application,
                                      [self, pending, settle, read = std::move(read)]() mutable {
                                          if (self.isNull())
                                              return;
                                          pending->shapes = std::move(read);
                                          settle();
                                      });
        });
    }
    return QString();
}

void App::readServerHere(
    const std::function<void(const TorrentsImport::Here &, const QString &)> &done)
{
    const ServerSession session = m_sessions.current();
    // What the server has now: every hash a torrent there can be known by, its categories
    // and tags. Read afresh, not from the last poll, so the plan is the server's own.
    struct Read
    {
        TorrentsImport::Here here;
        int waiting = 3;
        QString error;
    };
    auto read = std::make_shared<Read>();
    // DECISIONS C64: a Transmission's "Add .part to unfinished files", a fourth read. A
    // journal of ours holding it off counts as on; an unread setting too (the run reads it
    // again before it turns anything off).
    TransmissionEngine *transmission = transmissionEngine();
    m_torrentsPartialNames = false;
    if (transmission != nullptr) {
        ++read->waiting;
        m_torrentsPartialNames = TransmissionTorrentsImport::holdsPartialNames(
            TorrentsImport::Journal::pathFor(m_server.id));
    }
    const auto settle = [read, done, session] {
        if (--read->waiting > 0)
            return;
        // #385: a switch cancels what is still to come, and what came is the last server's.
        done(read->here, session.over() ? tr("the server was switched") : read->error);
    };
    m_client->torrents()->then(this, [read, settle](const Result<QList<TorrentPatch>> &r) {
        if (r.isError())
            read->error = r.error().toString();
        for (const TorrentPatch &t : r.value()) {
            for (const QString &id : {t.hash, t.values.infohashV1, t.values.infohashV2}) {
                if (!id.isEmpty())
                    read->here.ids.insert(id.toLower());
            }
        }
        settle();
    });
    m_client->categories()->then(this, [read, settle](const Result<QList<CategoryPatch>> &r) {
        if (r.isError())
            read->error = r.error().toString();
        for (const CategoryPatch &category : r.value())
            read->here.categories.append(category.name);
        settle();
    });
    m_client->tags()->then(this, [read, settle](const Result<QStringList> &r) {
        if (r.isError())
            read->error = r.error().toString();
        read->here.tags.append(r.value());
        settle();
    });
    if (transmission != nullptr) {
        transmission->sessionPreferences()->then(
            this, [this, settle](const Result<QVariantMap> &r) {
                if (r.isError() || r.value().value(QStringLiteral("rename_partial_files")).toBool())
                    m_torrentsPartialNames = true;
                settle();
            });
    }
}

TorrentsImport::Plan App::torrentsPlanHere(const TorrentsBackup::Contents &contents,
                                           const TorrentsImport::Here &here) const
{
    // The engine's own plan (C40 X1): a Transmission has nothing to create first, a
    // Deluge the labels it lacks (`here.categories` are its labels).
    const TorrentsImport::Journal journal =
        TorrentsImport::Journal::load(TorrentsImport::Journal::pathFor(m_server.id));
    if (transmissionEngine() != nullptr)
        return TransmissionTorrentsImport::plan(contents, here, journal, m_torrentsShapes);
    if (delugeEngine() != nullptr)
        return DelugeTorrentsImport::plan(contents, here, journal);
    return TorrentsImport::plan(contents, here, journal);
}

QVariantMap App::torrentsImportInfo()
{
    const TorrentsBackup::Contents &file = *m_torrentsFile;
    const TorrentsImport::Plan &plan = m_torrentsPlan;
    const QString name = m_server.name.isEmpty() ? tr("this server") : m_server.name;

    QVariantList rows;
    const auto row = [&rows](const QString &key,
                             const QString &label,
                             const QString &verb,
                             int n,
                             const QString &size,
                             bool dim) {
        rows.append(QVariantMap{{QStringLiteral("key"), key},
                                {QStringLiteral("label"), label},
                                {QStringLiteral("verb"), verb},
                                {QStringLiteral("count"), n},
                                {QStringLiteral("sizeText"), n > 0 ? size : QStringLiteral("—")},
                                {QStringLiteral("dim"), dim}});
    };
    row(QStringLiteral("new"),
        tr("new to %1").arg(name),
        tr("added"),
        int(plan.add.size()),
        Format::size(plan.addBytes),
        false);
    row(QStringLiteral("present"),
        tr("already in %1 (same hash)").arg(name),
        tr("skipped"),
        int(plan.skipped.size()),
        Format::size(plan.skippedBytes),
        true);
    // Another engine's file also holds as links the torrents whose .torrent files its export
    // couldn't read (C40 X3).
    row(QStringLiteral("magnets"),
        knownEngine(file.manifest.engine) == EngineKind::Qbittorrent
            ? tr("magnets without metadata")
            : tr("links, without their .torrent files"),
        tr("added as links"),
        int(plan.magnets.size()),
        QStringLiteral("—"),
        plan.magnets.isEmpty());
    // C62 XC1: what Transmission can't add is left out of the add; its red line says why.
    if (!plan.cantAdd.isEmpty()) {
        qint64 bytes = 0;
        for (const int i : plan.cantAdd)
            bytes += file.records.at(i).size;
        row(QStringLiteral("cantAdd"),
            tr("left out, see below"),
            tr("not sent"),
            int(plan.cantAdd.size()),
            Format::size(bytes),
            true);
    }
    if (!plan.finish.isEmpty()) {
        qint64 bytes = 0;
        for (const int i : plan.finish)
            bytes += file.records.at(i).size;
        row(QStringLiteral("finish"),
            tr("added last time, not finished"),
            tr("finished"),
            int(plan.finish.size()),
            Format::size(bytes),
            false);
    }

    // D7 a: the rows start from the path maps omaseed has (DECISIONS C9).
    std::optional<PathMap> source;
    QString sourceName;
    if (const auto saved = savedSource(m_servers->servers(), m_server.id, file.manifest)) {
        PathMap map;
        for (const PathMapping &m : saved->pathMap)
            map.addMapping(m.remote, m.local);
        source = map;
        sourceName = saved->name;
    }
    const PathMap target = pathMapEnabled() ? serverPathMap() : PathMap();
    QVariantList paths;
    for (const TorrentsImport::PathRow &r :
         TorrentsImport::prefill(file, source, sourceName, target, name))
        paths.append(QVariantMap{{QStringLiteral("from"), r.from},
                                 {QStringLiteral("to"), r.to},
                                 {QStringLiteral("source"), r.source}});
    if (paths.isEmpty()) // C62 XC5: the default only when some torrent is under it
        paths.append(QVariantMap{{QStringLiteral("from"), TorrentsImportPlan::firstRowFrom(file)},
                                 {QStringLiteral("to"), QString()},
                                 {QStringLiteral("source"), QString()}});

    // A Deluge sets a label only with its Label plugin on (C40 X6): off, none is made or set,
    // and the sheet says so when the torrents it sends have one.
    const DelugeEngine *deluge = delugeEngine();
    const bool labelsOff = deluge != nullptr && !deluge->labelPlugin();
    bool labelled = false;
    if (labelsOff) {
        for (const QList<int> &sent : {plan.add, plan.magnets, plan.finish}) {
            for (const int i : sent)
                labelled =
                    labelled ||
                    !DelugeTorrentsImport::labelHere(file.manifest, file.records.at(i)).isEmpty();
        }
    }
    QString created;
    if (deluge != nullptr) {
        // Deluge makes a label before a torrent can have it (label.add).
        if (!labelsOff && !plan.categories.isEmpty())
            created = count(int(plan.categories.size()),
                            "1 label they use is made first",
                            "%1 labels they use are made first");
    } else if (!plan.categories.isEmpty() && !plan.tags.isEmpty())
        created = tr("%1 and %2 they use are created first")
                      .arg(count(int(plan.categories.size()), "1 category", "%1 categories"),
                           count(int(plan.tags.size()), "1 tag", "%1 tags"));
    else if (!plan.categories.isEmpty())
        created = count(int(plan.categories.size()),
                        "1 category they use is created first",
                        "%1 categories they use are created first");
    else if (!plan.tags.isEmpty())
        created = count(int(plan.tags.size()),
                        "1 tag they use is created first",
                        "%1 tags they use are created first");

    QString version = file.manifest.version.isEmpty() ? QStringLiteral("?") : file.manifest.version;
    if (version.startsWith(QLatin1Char('v')))
        version.remove(0, 1);
    const int n = int(file.records.size());
    // docs/34 D2 a: whose torrents these are, from the file's manifest, and when.
    const QString fileName = QFileInfo(file.path).fileName();
    const QString from = file.manifest.serverName;
    // docs/57 §5 (DECISIONS C40 X4, X5): a file another engine wrote says so after its name,
    // and the sheet gains what its names become here and what this server can't keep.
    const EngineKind fileEngine = knownEngine(file.manifest.engine);
    const EngineKind hereEngine = knownEngine(m_server.engine);
    const bool crossing = fileEngine != hereEngine;
    const QString engineName = engineDisplayName(fileEngine);
    const QString when = QLocale::c().toString(file.manifest.created.toLocalTime(),
                                               QStringLiteral("d MMM yyyy HH:mm"));
    const bool plain = from.isEmpty() || !file.manifest.created.isValid();
    QString fromText;
    if (crossing) {
        const QString engineText = file.manifest.version.isEmpty()
                                       ? engineName
                                       : QStringLiteral("%1 %2").arg(engineName, version);
        fromText =
            plain ? tr("From %1 · %2").arg(fileName, engineText)
                  : tr("From %1's export of %2, %3 · %4").arg(from, when, fileName, engineText);
    } else {
        fromText = plain ? tr("From %1 (%2 %3).").arg(fileName, engineName, version)
                         : tr("From %1's export of %2 (%3 %4), %5.")
                               .arg(from, when, engineName, version, fileName);
    }
    QVariantList names;
    QVariantList losses;
    if (crossing) {
        names = crossingNames(fileEngine, hereEngine, file.records);
        losses = torrentsImportLosses(paths).toList();
    }
    const QString hereName = engineDisplayName(hereEngine);
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("engine"), engineName},
            {QStringLiteral("crossing"), crossing},
            {QStringLiteral("namesTitle"),
             hereEngine == EngineKind::Qbittorrent ? tr("categories and tags") : tr("labels")},
            {QStringLiteral("names"), names},
            {QStringLiteral("namesWarning"),
             labelled ? tr("Deluge's Label plugin is off: no label will be set.") : QString()},
            {QStringLiteral("lostTitle"), tr("can't be kept on %1").arg(hereName)},
            {QStringLiteral("losses"), losses},
            {QStringLiteral("kept"),
             crossing && losses.isEmpty()
                 ? tr("Everything in the file has a place on %1.").arg(hereName)
                 : QString()},
            {QStringLiteral("title"), tr("Import %n torrents into %1", nullptr, n).arg(name)},
            {QStringLiteral("sub"), fromText},
            {QStringLiteral("plan"), rows},
            // #422: the damaged ones the export couldn't put in the file.
            {QStringLiteral("leftOut"),
             file.manifest.leftOut > 0
                 ? QCoreApplication::translate("App",
                                               "%n torrents aren't in this file: their .torrent "
                                               "files were damaged when it was made",
                                               nullptr,
                                               file.manifest.leftOut)
                 : QString()},
            {QStringLiteral("paths"), paths},
            {QStringLiteral("created"), created},
            {QStringLiteral("importCount"), plan.count()},
            {QStringLiteral("check"), true}};
}

QVariant App::torrentsImportLosses(const QVariantList &rows) const
{
    if (!m_torrentsFile)
        return QVariant();
    const TorrentsBackup::Contents &file = *m_torrentsFile;
    const EngineKind fileEngine = knownEngine(file.manifest.engine);
    const EngineKind hereEngine = knownEngine(m_server.engine);
    if (fileEngine == hereEngine)
        return QVariantList();
    return lossLines(fileEngine, hereEngine, torrentsCrossingLosses(rows));
}

QList<LibraryCrossing::Loss> App::torrentsCrossingLosses(const QVariantList &rows) const
{
    if (!m_torrentsFile)
        return {};
    const TorrentsBackup::Contents &file = *m_torrentsFile;
    const EngineKind fileEngine = knownEngine(file.manifest.engine);
    const EngineKind hereEngine = knownEngine(m_server.engine);
    // C62 XC2 b: a hybrid's padding is written where this machine sees its folder, through
    // the rows as the run maps it and the path map as the run reads it, so the sheet and
    // the run agree (#349: recounted as the rows change).
    const QList<TorrentsImport::PathRow> list = torrentsRows(rows);
    const LibraryCrossing::Sees sees = [this, list](const TorrentRecord &record) {
        return !m_freeSpace.localPathFor(TorrentsImportPlan::mapPath(record.savePath, list))
                    .isEmpty();
    };
    // DECISIONS C64: those it would name .part, counted only while the setting is on.
    return LibraryCrossing::losses(
        fileEngine, hereEngine, file.records, m_torrentsShapes, sees, m_torrentsPartialNames);
}

QList<TorrentsImport::PathRow> App::torrentsRows(const QVariantList &rows) const
{
    QList<TorrentsImport::PathRow> out;
    for (const QVariant &v : rows) {
        const QVariantMap m = v.toMap();
        out.append({m.value(QStringLiteral("from")).toString().trimmed(),
                    m.value(QStringLiteral("to")).toString().trimmed(),
                    m.value(QStringLiteral("source")).toString()});
    }
    return out;
}

QString App::torrentsImportPathsNote(const QVariantList &rows) const
{
    if (!m_torrentsFile)
        return QString();
    const QList<TorrentsImport::PathRow> list = torrentsRows(rows);
    QStringList froms;
    for (const TorrentsImport::PathRow &r : list) {
        if (!r.from.isEmpty() && !r.to.isEmpty())
            froms.append(r.from);
    }
    if (froms.isEmpty())
        return tr("save paths are kept as they are in the file");
    const int n = TorrentsImport::uncovered(*m_torrentsFile, m_torrentsPlan, list);
    QStringList said;
    if (n > 0 && froms.size() == 1)
        said.append(tr("%n save paths don't start with %1 and are kept as they are", nullptr, n)
                        .arg(froms.constFirst()));
    else if (n > 0)
        said.append(count(n,
                          "1 save path no row covers is kept as it is",
                          "%1 save paths no row covers are kept as they are"));
    // Only a qBittorrent has an incomplete folder per torrent; the others' line says none is kept.
    const int left =
        qbtEngine() == nullptr
            ? 0
            : TorrentsImportPlan::incompleteFoldersLeftOut(*m_torrentsFile, m_torrentsPlan, list);
    if (left > 0)
        said.append(count(left,
                          "1 incomplete folder no row covers is left out",
                          "%1 incomplete folders no row covers are left out"));
    return said.join(QStringLiteral(" · "));
}

QString App::torrentsImportResult(const TorrentsImport::Outcome &o,
                                  const QString &name,
                                  EngineKind engine,
                                  int total,
                                  const QString &source) const
{
    QStringList parts;
    const int torrents = o.added + o.finished;
    if (torrents > 0)
        parts.append(count(torrents, "1 torrent", "%1 torrents"));
    if (o.magnets > 0)
        parts.append(count(o.magnets, "1 link", "%1 links"));
    QString text = parts.isEmpty()
                       ? tr("Nothing was imported into %1.").arg(name)
                       : tr("Imported into %1: %2.").arg(name, parts.join(QStringLiteral(", ")));
    const auto say = [&text](const QString &sentence) { text += QLatin1Char(' ') + sentence; };
    if (o.started > 0 || o.leftStopped > 0) {
        QStringList state;
        if (o.started > 0)
            state.append(tr("%1 started").arg(o.started));
        if (o.leftStopped > 0)
            state.append(tr("%1 left stopped").arg(o.leftStopped));
        say(tr("After the check: %1.").arg(state.join(QStringLiteral(", "))));
    }
    // C62 XC1, XC2 b, XC4: what the sheet's lines said, by name, never as Not done.
    QSet<QString> noTop;
    qint64 padBytes = 0;
    if (m_torrentsFile) {
        const QSet<QString> padded(o.padded.cbegin(), o.padded.cend());
        for (const TorrentRecord &r : m_torrentsFile->records) {
            const auto shape = m_torrentsShapes.constFind(r.id);
            if (shape == m_torrentsShapes.constEnd())
                continue;
            if (shape->multiFile && r.layout == QLatin1String("NoSubfolder"))
                noTop.insert(r.name);
            if (padded.contains(r.name))
                padBytes += shape->padBytes;
        }
    }
    if (!o.cantAdd.isEmpty())
        say(QCoreApplication::translate(
                "App",
                "%n weren't sent: Transmission can't add them (v2-only or a hybrid whose padding "
                "repeats a name): %1.",
                nullptr,
                int(o.cantAdd.size()))
                .arg(firstNames(o.cantAdd)));
    if (!o.padded.isEmpty())
        say(QCoreApplication::translate(
                "App",
                "%n torrents got their padding written (zeros, %1, sparse): %2.",
                nullptr,
                int(o.padded.size()))
                .arg(Format::size(padBytes), firstNames(o.padded)));
    if (!o.shortHybrids.isEmpty())
        say(QCoreApplication::translate(
                "App",
                "%n torrents stay stopped short of 100 %: their padding isn't on disk. Start them "
                "to fetch it from peers: %1.",
                nullptr,
                int(o.shortHybrids.size()))
                .arg(firstNames(o.shortHybrids)));
    if (!o.refused.isEmpty())
        say(tr("Kept stopped, its files not renamed: the rename would replace a file "
               "already on disk (%1).")
                .arg(o.refused.join(QStringLiteral(", "))));
    // The target can't name their files as the file does (a Transmission keeps a torrent's
    // top folder): added, never started, and named so they can be put right by hand. Those
    // saved without their top folder have their own sentence (C62 XC4).
    QStringList flat;
    QStringList misplaced;
    for (const QString &torrent : o.misplaced)
        (noTop.contains(torrent) ? flat : misplaced).append(torrent);
    if (!flat.isEmpty())
        say(QCoreApplication::translate(
                "App",
                "%n are saved without their top folder: Transmission keeps one, so they stay "
                "stopped: %1.",
                nullptr,
                int(flat.size()))
                .arg(firstNames(flat)));
    if (misplaced.size() == 1)
        say(tr("1 is not where the file says and stays stopped: %1.").arg(misplaced.constFirst()));
    else if (!misplaced.isEmpty())
        say(tr("%1 are not where the file says and stay stopped: %2.")
                .arg(misplaced.size())
                .arg(firstNames(misplaced)));
    // DECISIONS C64: what became of Transmission's "Add .part to unfinished files".
    const int named = o.shortNamed;
    switch (o.partialNames) {
    case TorrentsImportPlan::PartialNames::Untouched:
        break;
    case TorrentsImportPlan::PartialNames::OffAndBack:
        if (named > 0)
            say(QCoreApplication::translate(
                "App",
                "Add .part to unfinished files was off during the import and is on again: %n "
                "short of 100 % keep their files' names. A recheck while it is on names them "
                ".part again (Settings › Transmission › Downloads and files).",
                nullptr,
                named));
        break;
    case TorrentsImportPlan::PartialNames::StillOff:
        say(tr("Add .part to unfinished files is still off: the import stopped while files "
               "were being checked. omaseed turns it back on once they are done; it is in "
               "Settings › Transmission › Downloads and files."));
        break;
    case TorrentsImportPlan::PartialNames::ChangedMeanwhile:
        if (named > 0)
            say(QCoreApplication::translate(
                "App",
                "Add .part to unfinished files was turned on again during the import, not by "
                "omaseed: %n short of 100 % may have files named .part.",
                nullptr,
                named));
        break;
    case TorrentsImportPlan::PartialNames::NotTurnedOff:
        if (named > 0)
            say(QCoreApplication::translate(
                    "App",
                    "Add .part to unfinished files couldn't be turned off (%1): %n short of "
                    "100 % may have files named .part.",
                    nullptr,
                    named)
                    .arg(o.partialNamesWhy));
        break;
    }
    if (o.keptManual > 0)
        say(count(o.keptManual,
                  "1 torrent kept its folder by hand: automatic management "
                  "would move it here.",
                  "%1 torrents kept their folders by hand: automatic "
                  "management would move them here."));
    // C40 X7: finishImportedLinks does it, now or at a later start.
    if (o.linksWaiting > 0)
        say(count(o.linksWaiting,
                  "1 came as a link: it is checked once its details arrive.",
                  "%1 came as links: they are checked once their details arrive."));
    if (o.cancelled || !o.complete) {
        const int done = o.added + o.magnets + o.finished;
        say((o.cancelled ? tr("Stopped after %1 of %2.") : tr("It stopped after %1 of %2."))
                .arg(done)
                .arg(total));
        say(tr("Import the same file again to finish: what is here is kept."));
    }
    if (!o.errors.isEmpty())
        say(o.errors.size() == 1 ? tr("Not done: %1.").arg(o.errors.constFirst())
                                 : tr("Not done: %1, and %2 more.")
                                       .arg(o.errors.constFirst())
                                       .arg(o.errors.size() - 1));
    // C40 X6: the sheet said so beforehand; where to turn it on.
    if (o.labelsNotSet > 0)
        say(count(o.labelsNotSet,
                  "1 kept no label: Deluge's Label plugin is off (Settings › Deluge › Plugins).",
                  "%1 kept no label: Deluge's Label plugin is off (Settings › Deluge › "
                  "Plugins)."));
    // C40 X5: what the sheet said can't be kept, again, in the same sentences.
    // The shapes' kinds are named above; the run counts only the others.
    const EngineKind fileEngine =
        m_torrentsFile ? knownEngine(m_torrentsFile->manifest.engine) : EngineKind::Qbittorrent;
    for (const QVariant &line : lossLines(fileEngine, knownEngine(engine), o.losses))
        say(line.toMap().value(QStringLiteral("text")).toString() + QLatin1Char('.'));
    // C40 X8: the import never talks to the server the file came from; the result only says
    // the torrents are still there.
    if (!source.isEmpty() && !parts.isEmpty())
        say(tr("They are still on %1. Unfinished ones stay stopped here until you stop or "
               "remove them there.")
                .arg(source));
    return text;
}

void App::applyTorrentsImport(const QVariantMap &choice)
{
    if (!m_torrentsFile) {
        Q_EMIT torrentsImportFinished(tr("Choose a file to import first."), false);
        return;
    }
    if (!m_torrentsRunning.isEmpty()) {
        Q_EMIT torrentsImportFinished(tr("Another export or import is running."), false);
        return;
    }
    // The engine's own importer (docs/DECISIONS.md C40 X1), in the one shape.
    TransmissionEngine *transmission = transmissionEngine();
    DelugeEngine *deluge = delugeEngine();
    // The journal is one run's at a time: a look at its links (C40 X7) gives way.
    if (m_linksFinisher)
        m_linksFinisher->cancel();
    if (m_delugeLinksFinisher)
        m_delugeLinksFinisher->cancel();
    if (m_qbtLinksFinisher)
        m_qbtLinksFinisher->cancel();
    TorrentsImport::Options options;
    options.rows = torrentsRows(choice.value(QStringLiteral("rows")).toList());
    options.check = choice.value(QStringLiteral("check"), true).toBool();
    // DECISIONS C64: the switch on the sheet's .part line, on unless turned off; without
    // that line (nothing would be renamed) the setting is left alone.
    if (transmission != nullptr && choice.value(QStringLiteral("keepNames"), true).toBool()) {
        const QList<LibraryCrossing::Loss> losses =
            torrentsCrossingLosses(choice.value(QStringLiteral("rows")).toList());
        options.keepNames = std::any_of(losses.cbegin(), losses.cend(), [](const auto &loss) {
            return loss.kind == LibraryCrossing::LossKind::PartialNames;
        });
    }
    options.journalPath = TorrentsImport::Journal::pathFor(m_server.id);
    // #64, #67: the rename guard reads the server's folders where this machine sees them.
    options.localPathFor = [this](const QString &serverPath) {
        return m_freeSpace.localPathFor(serverPath);
    };
    const QString name = m_server.name;
    const int total = m_torrentsPlan.count();
    // docs/DECISIONS.md C40 X8: the server the file came from, when omaseed has it saved.
    const auto saved = savedSource(m_servers->servers(), m_server.id, m_torrentsFile->manifest);
    const QString old = saved ? saved->name : QString();
    setTorrentsRunning(QStringLiteral("import"), tr("importing into %1…").arg(name));
    const auto progressed = [this](const QString &phase, int done, int of) {
        setTorrentsRunning(QStringLiteral("import"),
                           phase == QLatin1String("checking")
                               ? tr("checking files: %1 of %2…").arg(done).arg(of)
                               : tr("adding %1 of %2…").arg(done).arg(of));
    };
    const ServerSession session = m_sessions.current();
    const auto finished = [this, session, was = name, engine = m_server.engine, total, old](
                              QObject *import, const TorrentsImport::Outcome &o) {
        import->deleteLater();
        setTorrentsRunning(QString());
        const QString name = nameNow(session, was);
        if (o.cancelled && session.over())
            sayCutOff(tr("The import into %1 stopped").arg(name),
                      tr("the server was switched after %1 of %2 · import the same file there "
                         "again to finish")
                          .arg(o.added + o.magnets + o.finished)
                          .arg(total));
        const QString text = torrentsImportResult(o, name, engine, total, old);
        qInfo().noquote() << QStringLiteral("torrents: %1").arg(text);
        m_torrentsFile.reset();
        // Its links wait a full interval from here: their details can't be there yet.
        m_linksAsked.start();
        if (!session.over())
            awaitLinkDetails(TorrentsImport::Journal::pathFor(m_server.id));
        Q_EMIT torrentsImportFinished(text,
                                      o.complete && o.errors.isEmpty() && o.refused.isEmpty() &&
                                          o.misplaced.isEmpty() && o.shortHybrids.isEmpty());
    };
    // One importer, whichever engine's: they share start, progress and finished.
    const auto run = [this, options, progressed, finished](auto *import) {
        using Importer = std::remove_pointer_t<decltype(import)>;
        connect(import, &Importer::progress, this, progressed);
        connect(import,
                &Importer::finished,
                this,
                [import, finished](const TorrentsImport::Outcome &o) { finished(import, o); });
        endWithServer(import);
        import->start(*m_torrentsFile, m_torrentsPlan, options);
    };
    if (transmission != nullptr) {
        auto *import = new TransmissionTorrentsImport(transmission, this);
        m_transmissionImport = import;
        run(import);
    } else if (deluge != nullptr) {
        auto *import = new DelugeTorrentsImport(deluge, this);
        m_delugeImport = import;
        run(import);
    } else {
        auto *import = new TorrentsImport(qbtEngine(), this);
        m_torrentsImport = import;
        run(import);
    }
}

// --- #88: links finish later (C40 X7) ----------------------------------------------------------

void App::finishImportedLinks()
{
    TransmissionEngine *transmission = transmissionEngine();
    if ((transmission == nullptr && delugeEngine() == nullptr && qbtEngine() == nullptr) ||
        m_demoMode || !m_hasServer || !m_engine->globalState()->connected())
        return;
    // Never beside an export or an import, nor a look still on its way; and calmly.
    if (!m_torrentsRunning.isEmpty() || m_linksFinisher || m_delugeLinksFinisher ||
        m_qbtLinksFinisher)
        return;
    // #409: a Deluge's link runs on once it has its details, and what it downloads costs it its
    // names. Asked for once: what that look leaves waits for the interval.
    const bool arrived =
        std::any_of(m_linksAwaited.cbegin(), m_linksAwaited.cend(), [this](const QString &hash) {
            const int row = m_engine->torrents()->indexOfHash(hash);
            return row >= 0 && m_engine->torrents()->torrentAt(row).totalSize >= 0;
        });
    if (!arrived && m_linksAsked.isValid() && m_linksAsked.durationElapsed() < m_linksInterval)
        return;
    m_linksAsked.start();
    const QString journal = TorrentsImport::Journal::pathFor(m_server.id);
    // DECISIONS C64: a cut-off import's held "Add .part to unfinished files" first, once
    // nothing on the daemon checks; the links then, in the same look (never beside it: the
    // journal is one run's at a time).
    if (transmission != nullptr && TransmissionTorrentsImport::holdsPartialNames(journal)) {
        auto *putBack = new TransmissionTorrentsImport(transmission, this);
        m_linksFinisher = putBack;
        connect(putBack,
                &TransmissionTorrentsImport::partialNamesPutBack,
                this,
                [this, putBack, journal, session = m_sessions.current()](
                    const TorrentsImport::Outcome &o) {
                    putBack->deleteLater();
                    if (m_linksFinisher == putBack)
                        m_linksFinisher.clear();
                    if (o.partialNames == TorrentsImportPlan::PartialNames::OffAndBack) {
                        const QString text =
                            tr("Transmission's Add .part to unfinished files is on again (it "
                               "was off while omaseed checked files).");
                        qInfo().noquote() << QStringLiteral("torrents: %1").arg(text);
                        m_outcomes->reportWords({{QStringLiteral("kind"), QStringLiteral("done")},
                                                 {QStringLiteral("mark"), QStringLiteral("✓")},
                                                 {QStringLiteral("headline"), text}});
                    }
                    // #385: the links in `journal` are that server's, never the next one's.
                    if (!session.over() && m_torrentsRunning.isEmpty() && !m_linksFinisher)
                        finishLinksIn(journal);
                });
        putBack->putBackPartialNames(journal);
        return;
    }
    finishLinksIn(journal);
}

void App::awaitLinkDetails(const QString &journal)
{
    m_linksAwaited.clear();
    if (delugeEngine() == nullptr)
        return;
    const QHash<QString, QJsonObject> links = TorrentsImport::Journal::load(journal).links;
    for (const QJsonObject &entry : links) {
        const QString hash = entry.value(QLatin1String("hash")).toString();
        const int row = m_engine->torrents()->indexOfHash(hash);
        if (row < 0 || m_engine->torrents()->torrentAt(row).totalSize < 0)
            m_linksAwaited.insert(hash);
    }
}

void App::finishLinksIn(const QString &journal)
{
    TransmissionEngine *transmission = transmissionEngine();
    DelugeEngine *deluge = delugeEngine();
    if (transmission == nullptr && deluge == nullptr && qbtEngine() == nullptr)
        return;
    // The journal's shape is one (TorrentsImportPlan), so any engine's count reads it.
    if (TransmissionTorrentsImport::linksWaiting(journal) == 0)
        return;
    TorrentsImport::Options options;
    options.journalPath = journal;
    options.localPathFor = [this](const QString &serverPath) {
        return m_freeSpace.localPathFor(serverPath);
    };
    options.startAgain = [this](const QString &hash) { m_checkedStart->startAgain({hash}); };
    options.staysStopped = [this](const QString &hash, int percent) {
        m_checkedStart->staysStopped(hash, percent);
    };
    // One finisher, whichever engine's; `held` is the member that keeps it.
    const auto run = [this, options](auto *finisher, auto *held) {
        using Importer = std::remove_pointer_t<decltype(finisher)>;
        *held = finisher;
        connect(finisher,
                &Importer::finished,
                this,
                [this, journal = options.journalPath, session = m_sessions.current()]() {
                    if (!session.over())
                        awaitLinkDetails(journal);
                });
        connect(finisher,
                &Importer::finished,
                this,
                [this, finisher, held](const TorrentsImport::Outcome &o) {
                    finisher->deleteLater();
                    if (*held == finisher)
                        held->clear();
                    if (o.finished == 0)
                        return;
                    const QString text =
                        count(o.finished,
                              "1 imported link got its details and was checked.",
                              "%1 imported links got their details and were checked.");
                    qInfo().noquote() << QStringLiteral("torrents: %1").arg(text);
                    QVariantMap words{{QStringLiteral("kind"), QStringLiteral("done")},
                                      {QStringLiteral("mark"), QStringLiteral("✓")},
                                      {QStringLiteral("headline"), text}};
                    if (!o.refused.isEmpty()) {
                        words[QStringLiteral("kind")] = QStringLiteral("mixed");
                        words[QStringLiteral("mark")] = QStringLiteral("!");
                        words[QStringLiteral("line")] =
                            tr("Files not renamed: the rename could replace a file already on "
                               "disk (%1).")
                                .arg(o.refused.join(QStringLiteral(", ")));
                    }
                    m_outcomes->reportWords(words);
                });
        endWithServer(finisher);
        finisher->finishLinks(options);
    };
    if (transmission != nullptr)
        run(new TransmissionTorrentsImport(transmission, this), &m_linksFinisher);
    else if (deluge != nullptr)
        run(new DelugeTorrentsImport(deluge, this), &m_delugeLinksFinisher);
    else
        run(new TorrentsImport(qbtEngine(), this), &m_qbtLinksFinisher);
}

// --- C50 GT6 (#295): the removed folder ---------------------------------------------------------

void App::keepRemoved(const QString &hash,
                      const std::function<void(const QString &, const QString &)> &done)
{
    if (m_demoMode || !m_hasServer || !m_engine->globalState()->connected()) {
        done({}, tr("%1 is not connected.").arg(m_server.name));
        return;
    }
    TransmissionEngine *transmission = transmissionEngine();
    DelugeEngine *deluge = delugeEngine();
    if (!m_features.torrentsExport ||
        (qbtEngine() == nullptr && transmission == nullptr && deluge == nullptr)) {
        done({}, tr("%1 cannot export its torrents.").arg(m_server.name));
        return;
    }
    const int row = m_engine->torrents()->indexOfHash(hash.toLower());
    if (row < 0) {
        done({}, tr("%1 has no torrent %2.").arg(m_server.name, hash.left(8)));
        return;
    }
    const Torrent torrent = m_engine->torrents()->torrentAt(row);
    // A magnet that never got its metadata keeps its link (Q11); past that, a link is a
    // .torrent this machine couldn't read, and no way back.
    const bool bare = torrent.totalSize < 0;
    QString error;
    const QString path =
        RemovedKeep::prepare(torrent.hash, QDateTime::currentDateTimeUtc(), &error);
    if (path.isEmpty()) {
        done({}, error);
        return;
    }
    const QString id = QFileInfo(path).dir().dirName();
    const auto finished = [this, id, bare, done, name = torrent.name, server = m_server.name](
                              QObject *exporter, const TorrentsExport::Outcome &outcome) {
        exporter->deleteLater();
        QString why;
        if (!outcome.ok)
            why = outcome.error;
        else if (outcome.torrents != 1)
            why = tr("%1 no longer has %2.").arg(server, name);
        else if (outcome.magnets > 0 && !bare)
            why = tr("omaseed can't keep a way back for %1: it can't read its .torrent file "
                     "on %2's disk.")
                      .arg(name, server);
        if (!why.isEmpty() || !RemovedKeep::entry(id)) {
            RemovedKeep::forget(id);
            done({}, why.isEmpty() ? tr("%1 couldn't be kept.").arg(name) : why);
            return;
        }
        qInfo().noquote() << QStringLiteral("removed: %1 kept for %2 days in %3")
                                 .arg(name)
                                 .arg(RemovedKeep::kDays)
                                 .arg(tilde(QFileInfo(outcome.path).path()));
        refreshRemovedKept();
        done(id, {});
    };
    // The engine's own exporter, as Backup's (exportTorrents), for this one torrent alone.
    const auto run = [this, path, hash = torrent.hash, finished](auto *exporter) {
        using Exporter = std::remove_pointer_t<decltype(exporter)>;
        connect(exporter,
                &Exporter::finished,
                this,
                [exporter, finished](const TorrentsExport::Outcome &outcome) {
                    finished(exporter, outcome);
                });
        endWithServer(exporter);
        exporter->start(path,
                        m_server.name,
                        m_server.url.toString(),
                        omaseed::core::version(),
                        QStringList{hash});
    };
    const QString folder = m_torrentFilesReach == QLatin1String("readable")
                               ? m_torrentFilesFrom
                               : m_server.torrentsFolder;
    if (transmission != nullptr) {
        auto *exporter = new TransmissionTorrentsExport(transmission, this);
        exporter->setTorrentsFolder(folder);
        run(exporter);
    } else if (deluge != nullptr) {
        auto *exporter = new DelugeTorrentsExport(deluge, this);
        exporter->setTorrentsFolder(folder);
        run(exporter);
    } else {
        run(new TorrentsExport(qbtEngine(), this));
    }
}

void App::addBackRemoved(const QString &id, const std::function<void(const QString &)> &done)
{
    if (m_demoMode || !m_hasServer || !m_engine->globalState()->connected()) {
        done(tr("%1 is not connected.").arg(m_server.name));
        return;
    }
    if (!m_torrentsRunning.isEmpty()) {
        done(tr("Another export or import is running."));
        return;
    }
    QString error;
    std::optional<TorrentsBackup::Contents> taken = RemovedKeep::take(id, &error);
    if (!taken) {
        done(error);
        return;
    }
    // Q12: back only to the server it came from, and never by switching to it.
    if (taken->manifest.serverUrl != m_server.url.toString()) {
        done(tr("On %1: switch to it first.").arg(taken->manifest.serverName));
        return;
    }
    auto contents = std::make_shared<TorrentsBackup::Contents>(std::move(*taken));
    const QString name = contents->records.constFirst().name;
    setTorrentsRunning(QStringLiteral("import"), tr("adding %1 back…").arg(name));
    const ServerSession session = m_sessions.current();
    readServerHere([this, id, contents, name, done, server = m_server, session](
                       const TorrentsImport::Here &here, const QString &failure) {
        if (!failure.isEmpty()) {
            setTorrentsRunning(QString());
            done(tr("Could not read %1's torrents: %2").arg(server.name, failure));
            return;
        }
        const TorrentsImport::Plan plan = torrentsPlanHere(*contents, here);
        if (plan.count() == 0) {
            setTorrentsRunning(QString());
            done(tr("%1 is on %2 already.").arg(name, server.name));
            return;
        }
        // The journal is one run's at a time: a look at its links (C40 X7) gives way.
        if (m_linksFinisher)
            m_linksFinisher->cancel();
        if (m_delugeLinksFinisher)
            m_delugeLinksFinisher->cancel();
        if (m_qbtLinksFinisher)
            m_qbtLinksFinisher->cancel();
        // C50 GT6: paused (take() stopped the record, and nothing is checked), at the save
        // path it had: no rows.
        TorrentsImport::Options options;
        options.check = false;
        options.journalPath = TorrentsImport::Journal::pathFor(m_server.id);
        options.localPathFor = [this](const QString &serverPath) {
            return m_freeSpace.localPathFor(serverPath);
        };
        const auto finished = [this, id, name, done, server, session, total = plan.count()](
                                  QObject *import, const TorrentsImport::Outcome &o) {
            import->deleteLater();
            setTorrentsRunning(QString());
            // #403: the import inside is no one's file to import again.
            if (session.over() && !o.complete) {
                done(tr("the server was switched. It is still kept: add it back on %1 again.")
                         .arg(server.name));
                return;
            }
            if (o.cancelled || !o.complete) {
                done(tr("%1. It is still kept: add it back again.")
                         .arg(o.errors.isEmpty() ? tr("it was stopped") : o.errors.constFirst()));
                return;
            }
            if (!o.errors.isEmpty() || !o.refused.isEmpty() ||
                o.added + o.magnets + o.finished == 0) {
                done(torrentsImportResult(o, server.name, server.engine, total, QString()));
                return;
            }
            RemovedKeep::forget(id);
            refreshRemovedKept();
            qInfo().noquote()
                << QStringLiteral("removed: %1 added back to %2, stopped").arg(name, server.name);
            done(QString());
        };
        const auto run = [this, contents, plan, options, finished](auto *import) {
            using Importer = std::remove_pointer_t<decltype(import)>;
            connect(import,
                    &Importer::finished,
                    this,
                    [import, finished](const TorrentsImport::Outcome &o) { finished(import, o); });
            endWithServer(import);
            import->start(*contents, plan, options);
        };
        if (TransmissionEngine *transmission = transmissionEngine())
            run(new TransmissionTorrentsImport(transmission, this));
        else if (DelugeEngine *deluge = delugeEngine())
            run(new DelugeTorrentsImport(deluge, this));
        else
            run(new TorrentsImport(qbtEngine(), this));
    });
}

void App::sayCutOff(const QString &headline, const QString &line)
{
    QTimer::singleShot(0, this, [this, headline, line]() {
        m_outcomes->reportWords({{QStringLiteral("kind"), QStringLiteral("failed")},
                                 {QStringLiteral("mark"), QStringLiteral("✕")},
                                 {QStringLiteral("headline"), headline},
                                 {QStringLiteral("line"), line}});
    });
}

void App::refreshRemovedKept()
{
    QList<RemovedKeep::Entry> entries = RemovedKeep::list();
    if (entries == m_removedKept)
        return;
    m_removedKept = std::move(entries);
    Q_EMIT removedKeptChanged();
}

QVariantList App::removedKept() const
{
    QVariantList out;
    const QString here = m_server.url.toString();
    for (const RemovedKeep::Entry &entry : m_removedKept)
        out.append(QVariantMap{
            {QStringLiteral("id"), entry.id},
            {QStringLiteral("hash"), entry.hash},
            {QStringLiteral("name"), entry.name},
            {QStringLiteral("savePath"), entry.savePath},
            {QStringLiteral("server"),
             m_hasServer && entry.serverUrl == here ? m_server.name : entry.serverName},
            {QStringLiteral("here"), m_hasServer && entry.serverUrl == here},
            {QStringLiteral("removed"), Format::relativeTime(entry.removedAt.toLocalTime())},
            {QStringLiteral("until"),
             QLocale::c().toString(entry.keptUntil.toLocalTime().date(), QStringLiteral("d MMM"))},
        });
    return out;
}

/// One add back from the window on its way: what is left, and how it went (C50 GT6).
struct App::AddingBack
{
    QStringList ids;
    qsizetype next = 0;
    QStringList names;  ///< what came back
    QString failedName; ///< the first that didn't
    QString cause;      ///< why
    int failed = 0;
};

void App::addBack(const QStringList &ids)
{
    if (ids.isEmpty())
        return;
    auto run = std::make_shared<AddingBack>();
    run->ids = ids;
    addBackNext(run);
}

void App::addBackNext(const std::shared_ptr<AddingBack> &run)
{
    if (run->next >= run->ids.size()) {
        // C18 D1–D3's strip, in its own words: no row marks (the rows are new).
        const qsizetype back = run->names.size();
        QVariantMap words;
        if (run->failed == 0) {
            words = {{QStringLiteral("kind"), QStringLiteral("done")},
                     {QStringLiteral("mark"), QStringLiteral("✓")},
                     {QStringLiteral("headline"),
                      back == 1 ? tr("%1 added back · stopped").arg(run->names.constFirst())
                                : tr("%1 added back · stopped").arg(back)}};
        } else {
            words = {
                {QStringLiteral("kind"),
                 back == 0 ? QStringLiteral("failed") : QStringLiteral("mixed")},
                {QStringLiteral("mark"), back == 0 ? QStringLiteral("✕") : QStringLiteral("!")},
                {QStringLiteral("headline"),
                 back == 0 ? (run->failed == 1 ? tr("%1 didn't come back").arg(run->failedName)
                                               : tr("%1 didn't come back").arg(run->failed))
                           : tr("%1 added back, %2 didn't").arg(back).arg(run->failed)},
                {QStringLiteral("line"),
                 back == 0 && run->failed == 1 ? run->cause
                                               : tr("%1: %2").arg(run->failedName, run->cause)}};
        }
        m_outcomes->reportWords(words);
        return;
    }
    const QString id = run->ids.at(run->next++);
    const std::optional<RemovedKeep::Entry> entry = RemovedKeep::entry(id);
    const QString name = entry ? entry->name : id;
    addBackRemoved(id, [this, run, name](const QString &error) {
        if (error.isEmpty()) {
            run->names << name;
        } else {
            if (run->failed++ == 0) {
                run->failedName = name;
                run->cause = error;
            }
        }
        // Out of the import's own answer before the next one starts.
        QTimer::singleShot(0, this, [this, run]() { addBackNext(run); });
    });
}

void App::cancelTorrentsBackup()
{
    if (m_torrentsExport)
        m_torrentsExport->cancel();
    else if (m_transmissionExport)
        m_transmissionExport->cancel();
    else if (m_delugeExport)
        m_delugeExport->cancel();
    else if (m_torrentsImport)
        m_torrentsImport->cancel();
    else if (m_transmissionImport)
        m_transmissionImport->cancel();
    else if (m_delugeImport)
        m_delugeImport->cancel();
}

} // namespace omaseed::app
