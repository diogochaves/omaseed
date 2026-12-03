#include "core/AgentSpace.hpp"

#include "core/AgentWords.hpp"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace omaseed::core::AgentAnswers {

namespace {

const QStringList &healths()
{
    static const QStringList words{QStringLiteral("wellSeeded"),
                                   QStringLiteral("thin"),
                                   QStringLiteral("alone"),
                                   QStringLiteral("notCounted"),
                                   QStringLiteral("unknown"),
                                   QStringLiteral("incomplete")};
    return words;
}

/// A group's sums as they build up: bytes and counts, whole and by health.
struct Sums
{
    int count = 0;
    qint64 bytes = 0;
    qint64 onDisk = 0;
    int privateCount = 0;
    QHash<QString, std::pair<int, qint64>> byHealth;

    void add(const SpaceTorrent &torrent, const QString &health)
    {
        ++count;
        bytes += torrent.size;
        onDisk += torrent.completed;
        if (torrent.isPrivate)
            ++privateCount;
        auto &slot = byHealth[health];
        ++slot.first;
        slot.second += torrent.size;
    }

    QJsonObject json() const
    {
        QJsonObject health;
        for (const QString &word : healths()) {
            const auto slot = byHealth.value(word);
            health.insert(word,
                          QJsonObject{{QStringLiteral("count"), slot.first},
                                      {QStringLiteral("bytes"), slot.second}});
        }
        return QJsonObject{{QStringLiteral("count"), count},
                           {QStringLiteral("bytes"), bytes},
                           {QStringLiteral("onDisk"), onDisk},
                           {QStringLiteral("private"), privateCount},
                           {QStringLiteral("health"), health}};
    }
};

QString keyOf(const SpaceTorrent &torrent, const QString &by)
{
    if (by == QLatin1String("folder"))
        return torrent.folder;
    if (by == QLatin1String("tracker"))
        return torrent.tracker;
    return torrent.drive;
}

/// The groups of `sums`, the biggest first, then by key.
QStringList biggestFirst(const QHash<QString, Sums> &sums)
{
    QStringList keys = sums.keys();
    std::sort(keys.begin(), keys.end(), [&sums](const QString &a, const QString &b) {
        const qint64 left = sums.value(a).bytes;
        const qint64 right = sums.value(b).bytes;
        return left != right ? left > right : a < b;
    });
    return keys;
}

/// Where a torrent's files are, as a key that two torrents seeding the same files share.
QString contentKey(const SpaceTorrent &torrent)
{
    if (!torrent.contentPath.isEmpty())
        return torrent.contentPath;
    QString folder = torrent.folder;
    if (!folder.endsWith(QLatin1Char('/')))
        folder += QLatin1Char('/');
    return folder + torrent.name;
}

QJsonValue ratioJson(double ratio)
{
    return std::isfinite(ratio) ? QJsonValue(std::round(ratio * 1000.0) / 1000.0)
                                : QJsonValue(QJsonValue::Null);
}

} // namespace

QString hintOf(const SpaceTorrent &torrent, const QString &health)
{
    if (health != QLatin1String("notCounted"))
        return {};
    return torrent.isPrivate ? QStringLiteral("replaced?") : QStringLiteral("no count");
}

QString healthOf(const SpaceTorrent &torrent, int seeders)
{
    if (torrent.progress < 1.0)
        return QStringLiteral("incomplete");
    if (torrent.seeders < 0)
        return QStringLiteral("unknown");
    // #317: 0 on a whole torrent means the tracker isn't counting them, who have it all: a
    // private tracker that dropped it, or a public one that gives no count. 1 is only them.
    if (torrent.seeders == 0)
        return QStringLiteral("notCounted");
    if (torrent.seeders == 1)
        return QStringLiteral("alone");
    if (torrent.seeders < seeders)
        return QStringLiteral("thin");
    return QStringLiteral("wellSeeded");
}

QByteArray space(const SpaceInput &input)
{
    const Options &options = input.options;
    const QString by = options.by.isEmpty() ? QStringLiteral("drive") : options.by;
    // C52: a second level the same as the first says nothing new.
    const QString then =
        options.then.isEmpty() || options.then == by ? QStringLiteral("none") : options.then;
    const int seeders = options.seeders > 0 ? options.seeders : AgentWords::kDefaultSeeders;
    const int top = options.top > 0 ? options.top : AgentWords::kDefaultTop;

    Sums total;
    QHash<QString, Sums> groups;
    QHash<QString, QHash<QString, Sums>> subgroups;
    // Each drive's torrent bytes, each content path once.
    QHash<QString, qint64> driveTorrentBytes;
    QHash<QString, int> driveCount;
    QSet<QString> seenContent;
    QList<const SpaceTorrent *> listed;
    for (const SpaceTorrent &torrent : input.torrents) {
        const QString health = healthOf(torrent, seeders);
        total.add(torrent, health);
        const QString key = keyOf(torrent, by);
        groups[key].add(torrent, health);
        if (then != QLatin1String("none"))
            subgroups[key][keyOf(torrent, then)].add(torrent, health);
        ++driveCount[torrent.drive];
        const QString content = torrent.drive + QLatin1Char('\n') + contentKey(torrent);
        if (!seenContent.contains(content)) {
            seenContent.insert(content);
            driveTorrentBytes[torrent.drive] += torrent.completed;
        }
        if (!options.group.isEmpty() && key == options.group)
            listed.append(&torrent);
    }

    QJsonArray drives;
    for (const SpaceDrive &drive : input.drives) {
        const qint64 used = std::max<qint64>(0, drive.bytesTotal - drive.bytesFree);
        const qint64 torrentBytes = driveTorrentBytes.value(drive.root);
        drives.append(QJsonObject{
            {QStringLiteral("root"), drive.root},
            {QStringLiteral("fileSystem"), drive.fileSystem},
            {QStringLiteral("bytes"), drive.bytesTotal},
            {QStringLiteral("free"), drive.bytesFree},
            {QStringLiteral("used"), used},
            {QStringLiteral("torrents"), driveCount.value(drive.root)},
            {QStringLiteral("torrentBytes"), torrentBytes},
            {QStringLiteral("notTorrents"), std::max<qint64>(0, used - torrentBytes)},
        });
    }

    QJsonArray groupArray;
    for (const QString &key : biggestFirst(groups)) {
        QJsonObject group = groups.value(key).json();
        group.insert(QStringLiteral("key"), key);
        if (then != QLatin1String("none")) {
            QJsonArray inner;
            const QHash<QString, Sums> &under = subgroups[key];
            for (const QString &innerKey : biggestFirst(under)) {
                QJsonObject sub = under.value(innerKey).json();
                sub.insert(QStringLiteral("key"), innerKey);
                inner.append(sub);
            }
            group.insert(QStringLiteral("then"), inner);
        }
        groupArray.append(group);
    }

    QJsonValue group = QJsonValue::Null;
    if (!options.group.isEmpty()) {
        std::stable_sort(
            listed.begin(), listed.end(), [](const SpaceTorrent *a, const SpaceTorrent *b) {
                return a->size > b->size;
            });
        QJsonArray torrents;
        for (qsizetype i = 0; i < listed.size() && i < top; ++i) {
            const SpaceTorrent &torrent = *listed.at(i);
            const QString health = healthOf(torrent, seeders);
            const QString hint = hintOf(torrent, health);
            torrents.append(QJsonObject{
                {QStringLiteral("hash"), torrent.hash},
                {QStringLiteral("name"), torrent.name},
                {QStringLiteral("size"), torrent.size},
                {QStringLiteral("onDisk"), torrent.completed},
                {QStringLiteral("seeders"), torrent.seeders},
                {QStringLiteral("health"), health},
                {QStringLiteral("hint"),
                 hint.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(hint)},
                {QStringLiteral("private"), torrent.isPrivate},
                {QStringLiteral("seedingTime"), torrent.seedingTime},
                {QStringLiteral("ratio"), ratioJson(torrent.ratio)},
                {QStringLiteral("tracker"), torrent.tracker},
                {QStringLiteral("folder"), torrent.folder},
                // C56 RF1: where its files are, as the server says (folder/name may not be).
                {QStringLiteral("contentPath"), contentKey(torrent)},
                {QStringLiteral("drive"), torrent.drive},
            });
        }
        group = QJsonObject{
            {QStringLiteral("key"), options.group},
            {QStringLiteral("found"), groups.contains(options.group)},
            {QStringLiteral("torrents"), torrents},
            {QStringLiteral("more"), std::max<qsizetype>(0, listed.size() - top)},
        };
    }
    QList<std::pair<QString, QJsonValue>> fields =
        envelope(QStringLiteral("space"), input.at, input.omaseed);
    fields.append({
        {QStringLiteral("server"), serverJson(input.server)},
        {QStringLiteral("by"), by},
        {QStringLiteral("then"), then},
        {QStringLiteral("seeders"), seeders},
        {QStringLiteral("total"), total.json()},
        {QStringLiteral("drives"), drives},
        {QStringLiteral("groups"), groupArray},
        {QStringLiteral("group"), group},
    });
    return AgentWords::orderedJson(fields);
}

} // namespace omaseed::core::AgentAnswers
