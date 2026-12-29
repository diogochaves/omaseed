#pragma once

// What App.cpp and AppAdd.cpp both use: the portal's file chooser as a dialog of our window,
// and an environment variable read.

#include <QFileDialog>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QWindow>

namespace omaseed::app {

/// The portal places a chooser as a dialog of the window that asked only when it is told
/// which window that is; without it Hyprland tiles the chooser beside us (Strata's does).
/// Qt's static pickers take a QWidget parent, which a Quick window is not, so the dialog's
/// own window is made transient for ours instead, and Qt hands that to the portal.
inline void makeTransientFor(QFileDialog &dialog, QWindow *window)
{
    if (!window)
        return;
    dialog.winId();
    dialog.windowHandle()->setTransientParent(window);
}

inline QStringList runPicker(QFileDialog &dialog, QWindow *window)
{
    makeTransientFor(dialog, window);
    return dialog.exec() == QDialog::Accepted ? dialog.selectedFiles() : QStringList();
}

inline QString env(const char *name)
{
    return QProcessEnvironment::systemEnvironment().value(QString::fromLatin1(name));
}

} // namespace omaseed::app
