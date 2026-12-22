#include "core/KeepAside.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <utility>

namespace omaseed::core {

namespace {

const QString kTag = QStringLiteral(".unreadable-");
const QString kStamp = QStringLiteral("yyyyMMdd-HHmmss");

/// The kept files of `info`'s, oldest first: by the stamp, then by the number (`-N`) one kept in
/// the same second got.
QStringList keptOf(const QFileInfo &info)
{
    const qsizetype from = info.fileName().size() + kTag.size();
    const auto when = [from](const QString &name) {
        return std::pair{name.mid(from, kStamp.size()), name.mid(from + kStamp.size() + 1).toInt()};
    };
    QStringList kept = info.absoluteDir().entryList({info.fileName() + kTag + QLatin1Char('*')},
                                                    QDir::Files | QDir::Hidden | QDir::System);
    std::sort(kept.begin(), kept.end(), [&when](const QString &a, const QString &b) {
        return when(a) < when(b);
    });
    return kept;
}

} // namespace

QString keepAside(const QString &path)
{
    const QFileInfo info(path);
    const QString stem = path + kTag + QDateTime::currentDateTime().toString(kStamp);
    QString aside = stem;
    if (const QStringList before = keptOf(info); !before.isEmpty()) {
        const QString last = info.absolutePath() + QLatin1Char('/') + before.constLast();
        if (last.startsWith(stem))
            aside = stem + QStringLiteral("-%1").arg(last.mid(stem.size() + 1).toInt() + 1);
    }
    // A link (dotfiles) is moved itself: the file it names is the person's, its mode too.
    const bool link = info.isSymLink();
    if (!QFile::rename(path, aside))
        return {};
    if (!link)
        QFile::setPermissions(aside, QFileDevice::ReadOwner | QFileDevice::WriteOwner);

    QStringList kept = keptOf(info);
    while (kept.size() > kKeptAside)
        info.absoluteDir().remove(kept.takeFirst());
    return aside;
}

} // namespace omaseed::core
