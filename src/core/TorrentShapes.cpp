#include "core/TorrentShapes.hpp"

#include <QFile>
#include <QPair>
#include <QSet>

#include <algorithm>

namespace omaseed::core {

TorrentShapes::Shape TorrentShapes::of(const TorrentFile &parsed)
{
    Shape shape;
    shape.v2Only = parsed.isV2Only();
    shape.multiFile = parsed.multiFile;
    shape.pads = parsed.padFiles;
    // Transmission 4.1 refuses any torrent two of whose files share a path ("duplicate
    // path", scripts/dev/research/257-crossing-hybrids): a pad file is named after its
    // size, so two paddings of one size collide (C62 XC1).
    QSet<QString> paths;
    for (const TorrentFileEntry &file : parsed.files)
        paths.insert(file.path);
    for (const TorrentFileEntry &pad : parsed.padFiles) {
        shape.padBytes += pad.size;
        if (paths.contains(pad.path))
            shape.padsRepeat = true;
        paths.insert(pad.path);
    }
    return shape;
}

QHash<QString, TorrentShapes::Shape> TorrentShapes::read(const TorrentsBackup::Contents &contents,
                                                         QString *error)
{
    if (error)
        error->clear();
    QFile file(contents.path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("cannot open %1").arg(contents.path);
        return {};
    }
    // In the archive's order, so the one pass only ever reads forward.
    QList<QPair<qint64, QString>> order;
    order.reserve(contents.torrents.size());
    for (auto it = contents.torrents.cbegin(); it != contents.torrents.cend(); ++it)
        order.append({it->offset, it.key()});
    std::sort(order.begin(), order.end());

    QHash<QString, Shape> shapes;
    shapes.reserve(order.size());
    for (const auto &entry : std::as_const(order)) {
        QString why;
        const QByteArray bytes = TorrentsBackup::torrentBytes(&file, contents, entry.second, &why);
        if (bytes.isEmpty()) {
            if (error)
                *error = why.isEmpty() ? QStringLiteral("an empty .torrent") : why;
            return {};
        }
        const TorrentFile parsed = TorrentFile::parse(bytes);
        if (parsed.isValid())
            shapes.insert(entry.second, of(parsed));
    }
    return shapes;
}

} // namespace omaseed::core
