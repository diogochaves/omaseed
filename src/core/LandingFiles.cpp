#include "core/LandingFiles.hpp"

#include <QSet>

#include <algorithm>

namespace omaseed::core {

QString LandingFiles::destinationContent(const Landing &landing)
{
    return contentAt(landing.source.savePath, landing.source.contentPath, landing.to);
}

QString
LandingFiles::contentAt(const QString &savePath, const QString &contentPath, const QString &folder)
{
    const QString to = SharedData::normalize(folder);
    const QString save = SharedData::normalize(savePath);
    const QString content = SharedData::normalize(contentPath);
    if (save.isEmpty() || !SharedData::isUnder(content, save) || content == save)
        return to;
    const QString below =
        content.mid(save.endsWith(QLatin1Char('/')) ? save.size() : save.size() + 1);
    return SharedData::normalize(to + QLatin1Char('/') + below);
}

QString LandingFiles::destinationOf(const Landing &landing, const QString &file)
{
    return SharedData::normalize(SharedData::normalize(landing.to) + QLatin1Char('/') +
                                 SharedData::normalize(file));
}

LandingFiles::Result LandingFiles::find(const QList<Landing> &landings,
                                        const QHash<QString, QStringList> &files)
{
    Result result;
    QList<QString> content;
    content.reserve(landings.size());
    for (const Landing &landing : landings)
        content << (SharedData::normalize(landing.source.contentPath).isEmpty()
                        ? QString() // a magnet without its metadata: no files yet
                        : destinationContent(landing));

    QSet<QString> needed;
    const auto need = [&](const QString &hash) {
        if (!files.contains(hash) && !needed.contains(hash)) {
            needed.insert(hash);
            result.needFiles << hash;
        }
    };
    QHash<QString, QSet<QString>> landed; // hash → its destination paths, made once
    const auto landedOf = [&](qsizetype i) -> const QSet<QString> & {
        const Landing &landing = landings.at(i);
        const QString key = landing.hash + QLatin1Char('\n') + landing.to;
        auto found = landed.find(key);
        if (found == landed.end()) {
            QSet<QString> paths;
            for (const QString &file : files.value(landing.hash))
                paths.insert(destinationOf(landing, file));
            found = landed.insert(key, paths);
        }
        return found.value();
    };

    for (qsizetype a = 0; a < landings.size(); ++a) {
        if (content.at(a).isEmpty())
            continue;
        for (qsizetype b = a + 1; b < landings.size(); ++b) {
            const Landing &one = landings.at(a);
            const Landing &other = landings.at(b);
            if (one.hash == other.hash || content.at(b).isEmpty())
                continue;
            // Only torrents whose content lands one inside (or on) the other can meet on a file.
            if (!SharedData::isUnder(content.at(a), content.at(b)) &&
                !SharedData::isUnder(content.at(b), content.at(a)))
                continue;
            // C55 SF1: torrents on the same files where they are move together; one copy lands.
            const SharedData::Relation now = SharedData::relate(one.source, other.source);
            if (now == SharedData::Relation::Same || now == SharedData::Relation::Nested)
                continue;
            if (!files.contains(one.hash) || !files.contains(other.hash)) {
                need(one.hash);
                need(other.hash);
                continue;
            }
            if (now == SharedData::Relation::NeedsFiles &&
                SharedData::filesOverlap(
                    one.source, files.value(one.hash), other.source, files.value(other.hash)))
                continue;
            const QSet<QString> mine = landedOf(a); // a copy: landedOf(b) may grow the hash
            QStringList met;
            for (const QString &path : landedOf(b))
                if (mine.contains(path))
                    met << path;
            if (met.isEmpty())
                continue;
            std::sort(met.begin(), met.end());
            result.clashes.append({a, b, met.constFirst()});
        }
    }
    return result;
}

} // namespace omaseed::core
