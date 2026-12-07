#include "core/UserLayouts.hpp"

#include "core/LayoutReader.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QRegularExpression>

#include <algorithm>

Q_LOGGING_CATEGORY(lcLayouts, "omaseed.layouts", QtInfoMsg)

namespace omaseed::core {

namespace {

const QString kFile = QStringLiteral("/layout.json");

Layout omarchyBecause(const QString &name, const QString &reason)
{
    Layout layout;
    layout.name = name;
    layout.reason = reason;
    return layout;
}

} // namespace

UserLayouts::UserLayouts(QString dir, QObject *parent)
    : QObject(parent)
    , m_dir(std::move(dir))
{
    if (m_dir.isEmpty())
        return; // no folder: no user layouts, nothing to watch
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(kDebounceMs);
    connect(&m_debounce, &QTimer::timeout, this, &UserLayouts::settle);
    // As UserSkins: editors save by renaming a temporary file over layout.json, which a file
    // watch loses and the folder's watch sees, so every event rebuilds the watches.
    const auto touched = [this](const QString &) {
        rewatch();
        m_debounce.start();
    };
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, touched);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, touched);
    m_layouts = list();
    rewatch();
}

QStringList UserLayouts::builtInNames()
{
    return {QStringLiteral("omarchy")};
}

QStringList UserLayouts::reservedNames()
{
    return {QStringLiteral("omarchy"), QStringLiteral("console"), QStringLiteral("desktop")};
}

QString UserLayouts::nameProblem(const QString &name)
{
    // DECISIONS C49 (#288 build call 8): the skins' rule (C37 U1), word for word.
    static const QRegularExpression rule(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]*$"));
    if (name.startsWith(QLatin1Char('.')))
        return QStringLiteral("hidden");
    if (name.size() > 63)
        return QStringLiteral("longer than 63 characters");
    if (!rule.match(name).hasMatch())
        return QStringLiteral("a layout's name is letters, digits, . _ and -");
    if (name.endsWith(QLatin1Char('.')))
        return QStringLiteral("a layout's name doesn't end in .");
    for (const QString &reserved : reservedNames())
        if (name.compare(reserved, Qt::CaseInsensitive) == 0)
            return QStringLiteral("%1 is reserved").arg(reserved);
    return {};
}

QString UserLayouts::folderOf(const QString &name) const
{
    return m_dir + QLatin1Char('/') + name;
}

QString UserLayouts::fileOf(const QString &name) const
{
    return folderOf(name) + kFile;
}

void UserLayouts::setDrawn(const QString &name)
{
    const QString drawn =
        builtInNames().contains(name) || !nameProblem(name).isEmpty() ? QString() : name;
    m_drawn = drawn;
    m_drawnLayout = drawn.isEmpty() ? Layout{} : read(drawn);
    rewatch();
}

void UserLayouts::rewatch()
{
    if (m_dir.isEmpty())
        return;
    const QStringList watched = m_watcher.directories() + m_watcher.files();
    if (!watched.isEmpty())
        m_watcher.removePaths(watched);
    // The nearest folder above that exists too, so a layouts/ made after the start is seen
    // (UserSkins' #360): each event rewatches, stepping down as the folders appear.
    QStringList wanted{m_dir};
    for (QString above = QFileInfo(m_dir).absolutePath();;) {
        wanted << above;
        const QString next = QFileInfo(above).absolutePath();
        if (QFileInfo::exists(above) || next == above)
            break;
        above = next;
    }
    for (const UserLayout &layout : std::as_const(m_layouts))
        wanted << layout.path << layout.path + kFile;
    if (!m_drawn.isEmpty())
        wanted << folderOf(m_drawn) << fileOf(m_drawn);
    wanted.removeDuplicates();
    wanted.removeIf([](const QString &path) { return !QFileInfo::exists(path); });
    if (!wanted.isEmpty())
        m_watcher.addPaths(wanted);
}

void UserLayouts::settle()
{
    // Compared by what reads, not by the event: a rewrite that reads the same is silent.
    const QList<UserLayout> layouts = list();
    const bool listed = layouts != m_layouts;
    m_layouts = layouts;
    bool drawn = false;
    if (!m_drawn.isEmpty()) {
        const Layout layout = read(m_drawn);
        drawn = !(layout == m_drawnLayout);
        m_drawnLayout = layout;
    }
    rewatch();
    if (drawn)
        Q_EMIT drawnChanged();
    if (listed)
        Q_EMIT changed();
}

Layout UserLayouts::readFolder(const QString &path, const QString &name)
{
    QFile file(path + kFile);
    if (!file.open(QIODevice::ReadOnly))
        return omarchyBecause(name, QStringLiteral("missing"));
    Layout layout = LayoutReader::parse(file.readAll());
    layout.name = name; // the folder names the layout (C49 LY1 a, as C37 U1)
    return layout;
}

QList<UserLayout> UserLayouts::list() const
{
    QList<UserLayout> layouts;
    if (m_dir.isEmpty())
        return layouts;
    const QDir dir(m_dir);
    const auto entries =
        dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDir::NoSort);
    for (const QFileInfo &entry : entries) {
        const QString name = entry.fileName();
        if (const QString problem = nameProblem(name); !problem.isEmpty()) {
            qCInfo(lcLayouts).noquote() << "layouts: left out" << name << "-" << problem;
            continue;
        }
        const Layout layout = LayoutReader::resolved(readFolder(entry.filePath(), name));
        layouts << UserLayout{name, entry.filePath(), layout, layout.description};
    }
    std::sort(layouts.begin(), layouts.end(), [](const UserLayout &a, const UserLayout &b) {
        const int order = a.name.compare(b.name, Qt::CaseInsensitive);
        return order != 0 ? order < 0 : a.name < b.name;
    });
    return layouts;
}

Layout UserLayouts::read(const QString &name) const
{
    if (builtInNames().contains(name))
        return LayoutReader::omarchy();
    if (!m_dir.isEmpty() && nameProblem(name).isEmpty() && QFileInfo(folderOf(name)).isDir())
        return LayoutReader::resolved(readFolder(folderOf(name), name));
    return LayoutReader::resolved(omarchyBecause(name, QStringLiteral("unknown layout")));
}

} // namespace omaseed::core
