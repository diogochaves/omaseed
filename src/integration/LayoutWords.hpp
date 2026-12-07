#pragma once

// LayoutWords — the answers of `omaseed layout list | clone | use` (DECISIONS C49 LY10 a, LY11 a;
// the model is SkinWords, C37 U3, U6): each one JSON object in the words' envelope, and the
// lines made from it.
//
// - `layout list` and `layout clone` need no display and no bus: the CLI answers them itself.
// - `layout use` is the running omaseed's (AgentService), and the CLI's when none is running:
//   both check the name here (pick) and answer with use(). Outside C50's gate, as `skin use`
//   (#288 build call 10).
// - Nothing here writes into a layout that is there (clone refuses a taken name, in any case),
//   and saveChoice never writes over a state.json that doesn't parse.
// - Codes (C49 LY11 a): unknown-layout, bad-name, layout-exists exit 2; unreadable 1;
//   not-written 5.

#include "core/Layout.hpp"

#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QString>

namespace omaseed::integration::LayoutWords {

/// What a word did: `json` its answer when `code` is "", else the failure's code and words.
struct Outcome
{
    QString code;
    QString message;
    QByteArray json;
};

/// A layout a word names, checked: `layout` read and resolved when `code` is "", else why not
/// (bad-name, unknown-layout, unreadable) and the words.
struct Pick
{
    QString code;
    QString message;
    core::Layout layout;
    QString path; ///< the user layout's folder, "" for a built-in
};

/// The layout called `name`, built in or one of `layoutsDir`'s folders, as clone's source and
/// use's choice must be: one that reads (C49 LY4 a: a broken file is never chosen by a word).
Pick pick(const QString &layoutsDir, const QString &name);

/// The layout choice state.json holds (`appearance.layout`, C49 design point 4), read only;
/// "omarchy" when there is none or the file doesn't read.
QString savedChoice();

/// `layout list`: the built-in omarchy, then `layoutsDir`'s layouts (sorted without case);
/// `choice` the saved one, `pinned` OMASEED_LAYOUT ("" for none).
QByteArray list(const QString &layoutsDir,
                const QString &choice,
                const QString &pinned,
                const QDateTime &at,
                const QString &omaseed);

/// `layout clone <from> <name>`: writes `layoutsDir/<name>/layout.json` with every key out
/// (LayoutFile::clone), never over a folder (or file) already there, in any case.
Outcome clone(const QString &layoutsDir,
              const QString &from,
              const QString &name,
              const QDateTime &at,
              const QString &omaseed);

/// `layout use`'s answer: `layout` {name, drawn, reason, dropped}, and whether the open window
/// is arranged by it now (`live`) or it waits for the next start.
QByteArray use(const QString &name,
               const core::Layout &layout,
               bool live,
               const QDateTime &at,
               const QString &omaseed);

/// `layout use` with no omaseed running: `appearance.layout` saved in state.json, every other
/// key kept. A state.json that doesn't parse is never written (not-written).
Outcome saveChoice(const QString &name);

/// What `check --layout NAME [SKIN]` found (C49 LY10 a): the layout as read (omarchy's, with
/// its reason, when it doesn't read), the skin and the display it was drawn in, and its picture.
struct CheckFacts
{
    QString name;
    core::Layout layout;
    QString skin;
    QString display;
    QString picture;
};

/// `check --layout`'s answer (command "check --layout"): layout, version, drawn, why (only when
/// not drawn), dropped [{key, value, why}], skin, display, picture.
QByteArray check(const CheckFacts &facts, const QDateTime &at, const QString &omaseed);

/// The lines of a layout answer (`command` "layout list", "layout clone", "layout use",
/// "check --layout"), "" for another; `home` is shortened to "~" in paths.
QString lines(const QJsonObject &answer, const QString &home);

} // namespace omaseed::integration::LayoutWords
