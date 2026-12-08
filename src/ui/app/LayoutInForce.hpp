#pragma once

// LayoutInForce — `App.layout`: the layout the window is drawn with (DECISIONS C49, #288's
// design points 3 and 4), for QML, as integration/ThemeSkin is the skin's. Every key is the
// resolved one (LayoutReader::resolved), so a view reads `App.layout.tableOrder` without a
// fallback. `edit(key, value)` changes one key of the layout in force; App does the writing
// (AppLayout.cpp): the file's own key (LayoutFile::edit), omarchy cloned into `mine` on the
// first edit (C49 LY3 a), or the run's memory alone while the layout is pinned or a demo runs.

#include "core/Layout.hpp"
#include "core/LayoutFile.hpp"

#include <QJSValue>
#include <QJsonValue>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <optional>

namespace omaseed::app {

class LayoutInForce : public QObject
{
    Q_OBJECT

    /// The layout drawn: its name, "omarchy" for the built-in (and for a file drawn as omarchy,
    /// whose own name is `requested`).
    Q_PROPERTY(QString name READ name NOTIFY changed FINAL)
    /// The layout asked for (the choice, or OMASEED_LAYOUT), which may not be the one drawn.
    Q_PROPERTY(QString requested READ requested NOTIFY changed FINAL)
    Q_PROPERTY(int version READ version NOTIFY changed FINAL)
    /// Why the asked-for layout is drawn as omarchy, "" when it is drawn as written:
    /// "unparseable", "no version", "newer", "missing", "unknown layout".
    Q_PROPERTY(QString reason READ reason NOTIFY changed FINAL)
    /// What the reader left at omarchy's (C49 LY9 a), each `{key, value, why}`: the yellow line.
    Q_PROPERTY(QVariantList drops READ drops NOTIFY changed FINAL)
    /// The layout's `description`, "" when it has none: the Layout row's caption.
    Q_PROPERTY(QString description READ description NOTIFY changed FINAL)
    /// Whether an edit can be kept: false for a file that doesn't read or is newer (C49 LY3 a:
    /// the rows are disabled, the yellow line asks for the file to be fixed first).
    Q_PROPERTY(bool writable READ writable NOTIFY changed FINAL)
    /// OMASEED_LAYOUT picks the layout for this run: edits stay in memory, nothing is written.
    Q_PROPERTY(bool pinned READ pinned NOTIFY changed FINAL)
    /// The layout the first edit on omarchy made ("mine", "mine-2"…), "" until then (LY3 a:
    /// "Saved as your layout mine." once, under the Layout row).
    Q_PROPERTY(QString savedAs READ savedAs NOTIFY savedAsChanged FINAL)
    /// Why the last edit was refused, "" after one that was kept.
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged FINAL)

    // ---- each key, resolved (docs/66 §2) --------------------------------------------------
    /// `library.display`: rows, table or space.
    Q_PROPERTY(QString libraryDisplay READ libraryDisplay NOTIFY changed FINAL)
    Q_PROPERTY(QStringList rowsOrder READ rowsOrder NOTIFY changed FINAL)
    Q_PROPERTY(QStringList rowsHidden READ rowsHidden NOTIFY changed FINAL)
    Q_PROPERTY(QStringList tableOrder READ tableOrder NOTIFY changed FINAL)
    Q_PROPERTY(QStringList tableHidden READ tableHidden NOTIFY changed FINAL)
    /// `table.widths`: column key → base-12 units, only the ones set.
    Q_PROPERTY(QVariantMap tableWidths READ tableWidths NOTIFY changed FINAL)
    Q_PROPERTY(QStringList railOrder READ railOrder NOTIFY changed FINAL)
    Q_PROPERTY(QStringList railHidden READ railHidden NOTIFY changed FINAL)
    /// `rail.width` in base-12 units; 0 is the skin's `density.railWidth` (LY8 a).
    Q_PROPERTY(int railWidth READ railWidth NOTIFY changed FINAL)
    /// `rail.side`: left or right (DECISIONS C59 PL1).
    Q_PROPERTY(QString railSide READ railSide NOTIFY changed FINAL)
    /// `details.placement`: auto, right or bottom.
    Q_PROPERTY(QString detailsPlacement READ detailsPlacement NOTIFY changed FINAL)
    Q_PROPERTY(QStringList detailsOrder READ detailsOrder NOTIFY changed FINAL)
    Q_PROPERTY(QStringList detailsHidden READ detailsHidden NOTIFY changed FINAL)
    /// `details.width` and `.height` in base-12 units; 0 is the default.
    Q_PROPERTY(int detailsWidth READ detailsWidth NOTIFY changed FINAL)
    Q_PROPERTY(int detailsHeight READ detailsHeight NOTIFY changed FINAL)
    /// `console.columns`: a list of up to three lists of block names.
    Q_PROPERTY(QVariantList consoleColumns READ consoleColumns NOTIFY changed FINAL)
    Q_PROPERTY(QStringList consoleHidden READ consoleHidden NOTIFY changed FINAL)
    /// `statusLine`: bottom or top (DECISIONS C59 PL5).
    Q_PROPERTY(QString statusLine READ statusLine NOTIFY changed FINAL)
    /// `speeds`: title or status.
    Q_PROPERTY(QString speeds READ speeds NOTIFY changed FINAL)
    /// `addWindow`: two or one.
    Q_PROPERTY(QString addWindow READ addWindow NOTIFY changed FINAL)

public:
    /// What App does with an edit: the write, or why not.
    using Editor = std::function<core::LayoutWrite(const QString &, const QJsonValue &)>;

    explicit LayoutInForce(QObject *parent = nullptr);

    const core::Layout &layout() const { return m_layout; }
    QString name() const
    {
        return m_layout.reason.isEmpty() ? m_layout.name : QStringLiteral("omarchy");
    }
    QString requested() const { return m_requested; }
    int version() const { return m_layout.version; }
    QString reason() const { return m_layout.reason; }
    QVariantList drops() const;
    QString description() const { return m_layout.description; }
    bool writable() const { return m_writable; }
    bool pinned() const { return m_pinned; }
    QString savedAs() const { return m_savedAs; }
    QString problem() const { return m_problem; }

    QString libraryDisplay() const { return m_layout.libraryDisplay; }
    QStringList rowsOrder() const { return m_layout.rows.order; }
    QStringList rowsHidden() const { return m_layout.rows.hidden; }
    QStringList tableOrder() const { return m_layout.table.order; }
    QStringList tableHidden() const { return m_layout.table.hidden; }
    QVariantMap tableWidths() const;
    QStringList railOrder() const { return m_layout.rail.order; }
    QStringList railHidden() const { return m_layout.rail.hidden; }
    int railWidth() const { return m_layout.railWidth.value_or(0); }
    QString railSide() const { return m_layout.railSide; }
    QString detailsPlacement() const { return m_layout.detailsPlacement; }
    QStringList detailsOrder() const { return m_layout.details.order; }
    QStringList detailsHidden() const { return m_layout.details.hidden; }
    int detailsWidth() const { return m_layout.detailsWidth.value_or(0); }
    int detailsHeight() const { return m_layout.detailsHeight.value_or(0); }
    QVariantList consoleColumns() const;
    QStringList consoleHidden() const { return m_layout.consoleHidden; }
    QString statusLine() const { return m_layout.statusLine; }
    QString speeds() const { return m_layout.speeds; }
    QString addWindow() const { return m_layout.addWindow; }

    /// Sets one key of the layout in force (a dotted path as layout.json says it:
    /// `details.placement`, `table.widths.size`, `rail.hidden`). `value` is the JSON value;
    /// undefined takes the key out (omarchy's then), null keeps a width at its default. True
    /// when it was kept; false sets `problem`. On omarchy the first edit makes `mine` (LY3 a).
    Q_INVOKABLE bool edit(const QString &key, const QJSValue &value);
    /// The same from C++.
    core::LayoutWrite set(const QString &key, const QJsonValue &value);

    /// Draw `layout` (resolved), asked for as `requested`. Emits changed() when anything moved.
    void draw(const core::Layout &layout, const QString &requested, bool writable, bool pinned);
    void setSavedAs(const QString &name);
    void setEditor(Editor editor) { m_editor = std::move(editor); }

    /// `layout` with `key` set to `value` as LayoutFile::edit would set it in its file, or
    /// why not (`write`): the edit's check, and a pinned or demo run's whole edit.
    static std::optional<core::Layout> edited(const core::Layout &layout,
                                              const QString &key,
                                              const QJsonValue &value,
                                              core::LayoutWrite *write);

Q_SIGNALS:
    void changed();
    void savedAsChanged();
    void problemChanged();

private:
    void setProblem(const QString &problem);

    core::Layout m_layout;
    QString m_requested = QStringLiteral("omarchy");
    bool m_writable = true;
    bool m_pinned = false;
    QString m_savedAs;
    QString m_problem;
    Editor m_editor;
};

} // namespace omaseed::app
