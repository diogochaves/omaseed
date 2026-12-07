#pragma once

// LayoutReader — reads a layout file (`layouts/<name>/layout.json`, DECISIONS C49 LY1 a) into
// a Layout, as SkinReader reads a skin (C37): all or nothing at the file, drops with why at the
// key (LY9 a), the guards of LY4 a. Pure Qt Core; tests/core/tst_layoutreader.cpp.

#include "core/Layout.hpp"

#include <QByteArray>
#include <QJsonObject>

namespace omaseed::core {

class LayoutReader
{
public:
    /// The key set's version this omaseed reads; a newer file is drawn as omarchy (C37's rule).
    static constexpr int kVersion = 1;

    /// The built-in layout (C49 LY2 a, named omarchy): today's window, every key written out,
    /// never on disk. Version kVersion, nothing dropped.
    static Layout omarchy();

    /// A layout file's text, read and checked. One that doesn't parse, has no integer
    /// `version` or is newer than `appVersion` is omarchy's with a reason; one that reads
    /// keeps every key it gives in the right shape, and drops the rest with why: an unknown
    /// key or block, a block named twice (the first kept), a width outside 32–1200, a value
    /// not offered, and the guards (LY4 a, #288 build calls 1 and 3): needs you and attention
    /// stay shown and first, Name stays shown and first, now stays shown, servers stays last
    /// in the rail, and one details tab always shows.
    static Layout parse(const QByteArray &json, int appVersion = kVersion);

    /// `file` laid over omarchy(): every key set. A block the file's list leaves out keeps
    /// its default place, by its default neighbour, and its default visibility (docs/66 §2),
    /// so a block a later omaseed adds still shows; a block named in `order` and not in
    /// `hidden` shows. The guards hold here too (needs you, Name and attention first and
    /// shown, now shown, servers last), for a layout made in code. A file not drawn
    /// resolves to omarchy() with its name, reason and drops kept.
    static Layout resolved(const Layout &file);
    /// One list resolved: the file's blocks in its order, and each block it leaves out after
    /// the nearest block named before it in `defaultOrder` (first, with none). Hidden: the
    /// file's hidden, and the defaults not named in the file's order, in the resolved order.
    static LayoutList resolved(const LayoutList &file,
                               const QStringList &defaultOrder,
                               const QStringList &defaultHidden = {});

    /// `layout` as layout.json says it, `version` and `$schema` left to the writer:
    /// the keys it sets, an empty list and a default width left out, which reads back the
    /// same. With `everyKey`, `layout` resolved and every key written, a default width as null
    /// (`layout clone`'s file, docs/66 §2). QJsonObject sorts the keys; a writer that keeps a
    /// file's order works on the file's own text.
    static QJsonObject toJson(const Layout &layout, bool everyKey = false);

    /// layout.schema.json (C49, as C37 U4's skin.schema.json): JSON Schema 2020-12 for what
    /// parse() reads, made from LayoutBlocks' tables, omarchy's value as each key's default.
    static QJsonObject schema();
};

} // namespace omaseed::core
