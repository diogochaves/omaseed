#pragma once

// UserLayouts — the person's layouts folder (DECISIONS C49 LY1 a, docs/66 §2): one folder each
// under `layouts/` in omaseed's config folder, `layouts/<name>/layout.json`, read as
// integration/UserSkins reads skins (C37 U1). Pure file IO: it lists them, holds their names to
// the skin rule (#288 build call 8), reads one and watches the folder. The built-in omarchy is
// never on disk; read() gives it by its name. Pure Qt Core; tests/core/tst_userlayouts.cpp.

#include "core/Layout.hpp"

#include <QFileSystemWatcher>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

namespace omaseed::core {

/// One layout in the person's folder, as `layout list` and the Layout row show it.
struct UserLayout
{
    /// The folder's name, which is the layout's (C49 LY1 a, as C37 U1).
    QString name;
    /// The folder, `…/layouts/<name>`.
    QString path;
    /// Its layout.json read and resolved (reason "missing" when there is none).
    Layout layout;
    /// The layout's `description`, "" when it has none.
    QString description;
    bool operator==(const UserLayout &) const = default;
};

class UserLayouts : public QObject
{
    Q_OBJECT

public:
    /// `dir` is the `layouts/` folder (`paths::configDir() + "/layouts"`; a test's own folder).
    explicit UserLayouts(QString dir, QObject *parent = nullptr);

    QString dir() const { return m_dir; }

    /// The built-in layouts' names: omarchy (C49 LY2 a).
    static QStringList builtInNames();
    /// The names no user layout may take, in any case (#288 build call 8): omarchy, and
    /// console and desktop, kept free as the skins keep them (console for LY2 b).
    static QStringList reservedNames();

    /// Why `name` can't be a user layout's, "" when it can (C49, C37 U1's rule): letters,
    /// digits, `.`, `_` and `-`, 1 to 63 of them, starting with a letter or a digit, not
    /// ending in `.`, and not a reserved name in any case.
    static QString nameProblem(const QString &name);

    /// The folder holding `name`'s layout.json, and the file itself.
    QString folderOf(const QString &name) const;
    QString fileOf(const QString &name) const;

    /// The folders whose names pass, sorted without case, each read. A folder whose name
    /// fails is left out and logged under `omaseed.layouts` with why.
    QList<UserLayout> list() const;

    /// The layout called `name`, resolved (LayoutReader::resolved: every key set, drops and
    /// reason kept): omarchy for "omarchy"; the folder's for a user layout; omarchy's with
    /// reason "unknown layout" for a name with no folder and "missing" for a folder with no
    /// layout.json.
    Layout read(const QString &name) const;

    /// The folder `path`'s layout.json as the file says it (LayoutReader::parse: only the
    /// keys it sets), named `name`; reason "missing" when there is no file.
    static Layout readFolder(const QString &path, const QString &name);

    // ---- the watch (as C37 U1: a save redraws, live) -------------------------------------

    /// The listing as last read: what changed() compares against.
    QList<UserLayout> layouts() const { return m_layouts; }
    /// The layout drawn, so its file is watched and its changes reach drawnChanged(): a user
    /// layout's name, or "" (omarchy, or a name that is none) for nothing to follow.
    void setDrawn(const QString &name);
    QString drawn() const { return m_drawn; }

    /// How long a burst of file events settles before the folder is read again.
    static constexpr int kDebounceMs = 250;

Q_SIGNALS:
    /// The listing moved: a layout added, removed, renamed, or one that reads differently.
    void changed();
    /// The drawn layout's file reads differently (a save, a break, a fix, its folder gone or
    /// back). Never for a rewrite that reads the same.
    void drawnChanged();

private:
    void rewatch();
    void settle();

    QString m_dir;
    QString m_drawn;
    Layout m_drawnLayout;
    QList<UserLayout> m_layouts;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};

} // namespace omaseed::core
