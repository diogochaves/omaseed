#include "core/PaddingFiles.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QStringList>

#include <algorithm>

namespace omaseed::core {

namespace {

constexpr qint64 kChunk = 64 * 1024;

/// `path`'s parts when it stays under the torrent's root: relative, no empty, `.` or `..`
/// part. Empty otherwise (a .torrent is not trusted to name only its own folder).
QStringList partsUnder(const QString &path)
{
    if (path.isEmpty() || path.startsWith(QLatin1Char('/')) || path.contains(QLatin1Char('\\')))
        return {};
    const QStringList parts = path.split(QLatin1Char('/'));
    for (const QString &part : parts) {
        if (part.isEmpty() || part == QLatin1String(".") || part == QLatin1String(".."))
            return {};
    }
    return parts;
}

/// Every folder between `top` and the file `parts` names is a plain folder or not there yet:
/// a link would put the pad somewhere else.
bool foldersPlain(const QString &top, const QStringList &parts)
{
    QString at = top;
    for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
        at += QLatin1Char('/') + parts.at(i);
        const QFileInfo info(at);
        if (info.isSymLink())
            return false;
        if (!info.exists())
            return true; // nothing below it is there either
        if (!info.isDir())
            return false;
    }
    return true;
}

/// `file` holds `size` bytes, all zeros. Read in chunks: a sparse file reads fast.
bool allZeros(const QString &file, qint64 size)
{
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly) || in.size() != size)
        return false;
    QByteArray chunk(int(std::min(kChunk, std::max<qint64>(size, 1))), Qt::Uninitialized);
    qint64 left = size;
    while (left > 0) {
        const qint64 n = in.read(chunk.data(), std::min<qint64>(left, chunk.size()));
        if (n <= 0)
            return false;
        if (!std::all_of(chunk.cbegin(), chunk.cbegin() + n, [](char c) { return c == 0; }))
            return false;
        left -= n;
    }
    return true;
}

} // namespace

PaddingFiles::Check PaddingFiles::check(const QString &localTop,
                                        const QList<TorrentFileEntry> &pads)
{
    Check out;
    // Only where the torrent's folder is (C62 XC2): never a folder made for the pads alone.
    const QFileInfo top(localTop);
    const bool topSeen = !localTop.isEmpty() && top.isDir() && !top.isSymLink();
    QHash<QString, qint64> seen;
    for (const TorrentFileEntry &pad : pads) {
        if (const auto it = seen.constFind(pad.path); it != seen.constEnd()) {
            if (*it != pad.size)
                out.conflict.append(pad); // one path, two sizes: no file can be both
            continue;
        }
        seen.insert(pad.path, pad.size);
        const QStringList parts = partsUnder(pad.path);
        if (!topSeen || parts.isEmpty() || pad.size < 0 || !foldersPlain(localTop, parts)) {
            out.conflict.append(pad);
            continue;
        }
        const QString file = localTop + QLatin1Char('/') + parts.join(QLatin1Char('/'));
        const QFileInfo info(file);
        if (!info.isSymLink() && !info.exists())
            out.write.append(pad);
        else if (!info.isSymLink() && info.isFile() && allZeros(file, pad.size))
            out.alreadyFine.append(pad);
        else
            out.conflict.append(pad); // C62 XC2: never overwritten
    }
    return out;
}

bool PaddingFiles::write(const QString &localTop, const Check &check, QString *error)
{
    if (error)
        error->clear();
    if (!check.ok()) {
        if (error)
            *error =
                QStringLiteral("%1 is there and is not padding").arg(check.conflict.first().path);
        return false;
    }
    QStringList written;
    QStringList madeFolders; // outermost first
    const auto undo = [&written, &madeFolders] {
        for (const QString &file : std::as_const(written))
            QFile::remove(file);
        for (auto it = madeFolders.crbegin(); it != madeFolders.crend(); ++it)
            QDir().rmdir(*it); // only when empty
    };
    for (const TorrentFileEntry &pad : check.write) {
        const QStringList parts = partsUnder(pad.path);
        const QString file = localTop + QLatin1Char('/') + parts.join(QLatin1Char('/'));
        QString at = localTop;
        for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
            at += QLatin1Char('/') + parts.at(i);
            const QFileInfo folder(at);
            bool fine = !folder.isSymLink() && folder.isDir();
            if (!folder.isSymLink() && !folder.exists()) {
                fine = QDir().mkdir(at);
                if (fine)
                    madeFolders.append(at);
            }
            if (!fine) {
                undo();
                if (error)
                    *error = QStringLiteral("cannot make %1").arg(at);
                return false;
            }
        }
        QFile out(file);
        // Created, never opened once it exists: a file that appeared since stops it all.
        if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            undo();
            if (error)
                *error = QStringLiteral("cannot write %1: %2").arg(pad.path, out.errorString());
            return false;
        }
        written.append(file);
        // Zeros without writing them: a hole where the file system allows (C63 W1).
        if (!out.resize(pad.size)) {
            const QString why = out.errorString();
            out.close();
            undo();
            if (error)
                *error = QStringLiteral("cannot write %1: %2").arg(pad.path, why);
            return false;
        }
    }
    return true;
}

} // namespace omaseed::core
