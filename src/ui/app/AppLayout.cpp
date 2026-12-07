// App's #288 block (board 66, DECISIONS C49): the layout in force. The choice is state.json's
// `appearance.layout` (design point 4), OMASEED_LAYOUT pins one for a run and writes nothing,
// and the first start that finds no choice migrates what state.json arranged (LY12 a). The
// rows and keys that are the layout's (the Servers switch, add window, details panel and `I`,
// speeds, the rail's width, the library's display) read and write it here. The declarations
// sit at the end of App.hpp.
#include "ui/app/App.hpp"

#include "core/LayoutMigration.hpp"
#include "core/LayoutReader.hpp"
#include "core/Paths.hpp"
#include "core/StateFile.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>

namespace omaseed::app {

using core::Layout;
using core::LayoutFile;
using core::LayoutMigration;
using core::LayoutReader;
using core::LayoutWrite;
using core::LibraryDisplays;
using core::UserLayouts;

namespace {

/// The server whose table the migration reads (LY12 a): servers.json's default, or its only
/// server. Read from the file, since the store loads with start().
QString defaultServerIdOnDisk()
{
    QFile file(core::paths::configDir() + QStringLiteral("/servers.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const QString id = root.value(QStringLiteral("defaultId")).toString();
    if (!id.isEmpty())
        return id;
    const QJsonArray servers = root.value(QStringLiteral("servers")).toArray();
    return servers.size() == 1 ? servers.first().toObject().value(QStringLiteral("id")).toString()
                               : QString();
}

/// A reason a layout can still be edited for: none, or a choice whose folder is gone (the
/// first edit makes `mine` then, as on omarchy). A file that doesn't read is the person's to
/// fix first (C49 LY3 a).
bool editableReason(const QString &reason)
{
    return reason.isEmpty() || reason == QLatin1String("missing") ||
           reason == QLatin1String("unknown layout");
}

} // namespace

void App::setUpLayout()
{
    m_userLayouts = new UserLayouts(core::paths::configDir() + QStringLiteral("/layouts"), this);
    m_layout = new LayoutInForce(this);
    m_layout->setEditor(
        [this](const QString &key, const QJsonValue &value) { return editLayout(key, value); });
    m_layoutPin = qEnvironmentVariable("OMASEED_LAYOUT").trimmed();
    connect(m_userLayouts, &UserLayouts::changed, this, &App::userLayoutsChanged);
    // C49 (as C37 U1): a save of the drawn file redraws, live.
    connect(m_userLayouts, &UserLayouts::drawnChanged, this, &App::redrawLayout);
    // C49 LY5 a: the rows display's groups in the layout's order, its hidden ones left out.
    connect(m_layout, &LayoutInForce::changed, this, [this]() {
        m_filtered->setGroupOrder(m_layout->rowsOrder());
        m_filtered->setHiddenGroups(m_layout->rowsHidden());
    });
    readLayoutChoice();
    redrawLayout();
}

void App::readLayoutChoice()
{
    m_layoutMigrated = {};
    m_layoutMigratedName.clear();
    const QJsonValue saved =
        stateSection(QStringLiteral("appearance")).value(QStringLiteral("layout"));
    m_layoutChoice = saved.toString().trimmed();
    if (!m_layoutChoice.isEmpty())
        return;
    // C49 LY12 a: no choice yet. What state.json arranged, against omarchy's; an install that
    // arranged nothing of its own chooses omarchy (saved with the next write).
    const bool exists = QFile::exists(core::StateFile::path());
    const core::LayoutMigrationResult migration = LayoutMigration::fromState(
        exists ? core::StateFile::read() : QJsonObject(), defaultServerIdOnDisk());
    if (!migration.differs) {
        m_layoutChoice = QStringLiteral("omarchy");
        return;
    }
    m_layoutMigrated = LayoutMigration::fileKeys(migration);
    m_layoutMigratedName = LayoutFile::freeName(m_userLayouts->dir());
}

Layout App::chosenLayout() const
{
    if (!m_layoutMigrated.isEmpty()) {
        Layout layout =
            LayoutReader::resolved(LayoutReader::parse(LayoutFile::text(m_layoutMigrated)));
        layout.name = m_layoutMigratedName;
        return layout;
    }
    return m_userLayouts->read(m_layoutChoice.isEmpty() ? QStringLiteral("omarchy")
                                                        : m_layoutChoice);
}

void App::redrawLayout()
{
    const bool pinned = !m_layoutPin.isEmpty();
    const Layout layout = pinned ? m_userLayouts->read(m_layoutPin) : chosenLayout();
    m_userLayouts->setDrawn(pinned                       ? m_layoutPin
                            : m_layoutMigrated.isEmpty() ? m_layoutChoice
                                                         : QString());
    m_layout->draw(
        layout, pinned ? m_layoutPin : layoutChoice(), editableReason(layout.reason), pinned);
    applyLayoutDisplay();
    Q_EMIT settingsChanged();
}

void App::applyLayoutDisplay()
{
    // The walks' OMASEED_DISPLAY pins every scope for the run (C24 H4), the library's too.
    if (LibraryDisplays::isName(
            LibraryDisplays::canonical(qEnvironmentVariable("OMASEED_DISPLAY"))))
        return;
    if (m_displays.set(LibraryDisplays::libraryKey(), m_layout->libraryDisplay()))
        updateDisplay();
}

void App::writeMigratedLayout()
{
    if (m_layoutMigrated.isEmpty() || layoutHeld())
        return;
    const QJsonObject keys = m_layoutMigrated;
    m_layoutMigrated = {};
    const QString name = LayoutFile::freeName(m_userLayouts->dir());
    const LayoutWrite write = LayoutFile::create(m_userLayouts->dir(), name, keys);
    if (!write.ok()) {
        // Kept in memory: the arrangement is still drawn, and the next run tries again.
        qWarning().noquote()
            << QStringLiteral("layouts: the migration's %1 not written: %2").arg(name, write.why);
        m_layoutMigrated = keys;
        return;
    }
    qInfo().noquote()
        << QStringLiteral("layouts: what state.json arranged is the layout %1").arg(name);
    m_layoutChoice = name;
    m_layoutMigratedName.clear();
    loadSettings(); // the rest of state.json's settings, before they are written back
    saveSettings();
    redrawLayout();
}

QString App::layoutChoice() const
{
    if (!m_layoutMigrated.isEmpty())
        return m_layoutMigratedName;
    return m_layoutChoice.isEmpty() ? QStringLiteral("omarchy") : m_layoutChoice;
}

void App::setLayoutChoice(const QString &name)
{
    const QString wanted = name.trimmed().isEmpty() ? QStringLiteral("omarchy") : name.trimmed();
    if (!UserLayouts::builtInNames().contains(wanted) &&
        !UserLayouts::nameProblem(wanted).isEmpty())
        return;
    // What the migration made is kept before another layout is chosen over it.
    writeMigratedLayout();
    if (m_layoutChoice == wanted && m_layoutMigrated.isEmpty())
        return;
    m_layoutMigrated = {};
    m_layoutChoice = wanted;
    m_layout->setSavedAs({});
    loadSettings();
    saveSettings();
    redrawLayout();
}

QVariantList App::userLayoutsList() const
{
    QVariantList layouts;
    for (const core::UserLayout &layout : m_userLayouts->list())
        layouts << QVariantMap{{QStringLiteral("name"), layout.name},
                               {QStringLiteral("description"), layout.description},
                               {QStringLiteral("reads"), layout.layout.drawn()},
                               {QStringLiteral("reason"), layout.layout.reason},
                               {QStringLiteral("dropped"), layout.layout.drops.size()}};
    return layouts;
}

void App::openLayoutsFolder() const
{
    const QString dir = m_userLayouts->dir();
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void App::openLayoutFile() const
{
    const QString file = m_userLayouts->fileOf(m_layout->requested());
    if (UserLayouts::builtInNames().contains(m_layout->requested()) || !QFileInfo::exists(file)) {
        openLayoutsFolder();
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(file));
}

LayoutWrite App::editLayout(const QString &key, const QJsonValue &value)
{
    LayoutWrite write;
    // Checked against the layout in force first: a value the reader would drop is refused
    // before anything is cloned or written (C49 LY9 a).
    const std::optional<Layout> edited =
        LayoutInForce::edited(m_layout->layout(), key, value, &write);
    if (!edited)
        return write;

    // Design point 4: a pinned run, and a demo (APP-16), keep the edit in memory only.
    if (layoutHeld()) {
        m_layout->draw(*edited, m_layout->requested(), m_layout->writable(), m_layout->pinned());
        applyLayoutDisplay();
        Q_EMIT settingsChanged();
        return write;
    }
    if (!m_layout->writable()) {
        write = LayoutWrite{
            LayoutWrite::Status::Unreadable,
            m_layout->reason() == QLatin1String("newer")
                ? QStringLiteral("written by a newer omaseed")
                : QStringLiteral("the file is %1: fix it first").arg(m_layout->reason()),
            m_userLayouts->fileOf(m_layout->requested())};
        return write;
    }

    writeMigratedLayout();
    QString name = layoutChoice();
    // C49 LY3 a, #288 build call 4: the first edit on omarchy (or on a choice whose folder is
    // gone) clones omarchy into `mine` (`mine-2` if taken) and chooses it.
    if (UserLayouts::builtInNames().contains(name) || !m_layout->reason().isEmpty()) {
        const QString fresh = LayoutFile::freeName(m_userLayouts->dir());
        write = LayoutFile::clone(m_userLayouts->dir(), LayoutReader::omarchy(), fresh);
        if (!write.ok())
            return write;
        name = fresh;
        m_layoutChoice = fresh;
        m_layout->setSavedAs(fresh);
    }
    write = LayoutFile::edit(m_userLayouts->fileOf(name), key, value);
    // Drawn from the file at once, not after the watch's settle; the watch then finds it the
    // same and says nothing.
    loadSettings();
    saveSettings();
    redrawLayout();
    return write;
}

} // namespace omaseed::app
