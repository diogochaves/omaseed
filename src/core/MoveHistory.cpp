#include "core/MoveHistory.hpp"

#include "core/SharedData.hpp"

#include <algorithm>

namespace omaseed::core {

namespace {

QJsonObject pathsJson(const QHash<QString, QString> &paths)
{
    QJsonObject out;
    for (auto it = paths.cbegin(); it != paths.cend(); ++it)
        out.insert(it.key(), it.value());
    return out;
}

QHash<QString, QString> pathsOf(const QJsonValue &value)
{
    QHash<QString, QString> out;
    const QJsonObject object = value.toObject();
    for (auto it = object.constBegin(); it != object.constEnd(); ++it)
        out.insert(it.key(), it.value().toString());
    return out;
}

QString norm(const QString &path)
{
    return SharedData::normalize(path);
}

} // namespace

QJsonObject UsedCopy::toJson() const
{
    QJsonObject out{{QStringLiteral("checkedPercent"), checkedPercent}};
    if (checkingAt.isValid())
        out.insert(QStringLiteral("checkingAt"), checkingAt.toString(Qt::ISODate));
    if (keptAsAsked)
        out.insert(QStringLiteral("keptAsAsked"), true);
    if (!sharedWith.isEmpty())
        out.insert(QStringLiteral("sharedWith"), QJsonArray::fromStringList(sharedWith));
    if (filesDeleted >= 0)
        out.insert(QStringLiteral("filesDeleted"), filesDeleted);
    if (bytesDeleted >= 0)
        out.insert(QStringLiteral("bytesDeleted"), bytesDeleted);
    if (keptFiles > 0)
        out.insert(QStringLiteral("keptFiles"), keptFiles);
    if (stayed > 0)
        out.insert(QStringLiteral("stayed"), stayed);
    if (!refused.isEmpty())
        out.insert(QStringLiteral("refused"), refused);
    return out;
}

UsedCopy UsedCopy::fromJson(const QJsonObject &object)
{
    UsedCopy copy;
    copy.checkedPercent = object.value(QStringLiteral("checkedPercent")).toInt(100);
    copy.checkingAt =
        QDateTime::fromString(object.value(QStringLiteral("checkingAt")).toString(), Qt::ISODate);
    copy.keptAsAsked = object.value(QStringLiteral("keptAsAsked")).toBool();
    copy.sharedWith = object.value(QStringLiteral("sharedWith")).toVariant().toStringList();
    copy.filesDeleted = object.value(QStringLiteral("filesDeleted")).toInt(-1);
    copy.bytesDeleted = object.value(QStringLiteral("bytesDeleted")).toInteger(-1);
    copy.keptFiles = object.value(QStringLiteral("keptFiles")).toInt();
    copy.stayed = object.value(QStringLiteral("stayed")).toInt();
    copy.refused = object.value(QStringLiteral("refused")).toString();
    return copy;
}

QJsonObject MoveRecord::toJson() const
{
    QJsonObject out{{QStringLiteral("id"), id},
                    {QStringLiteral("kind"), kind},
                    {QStringLiteral("title"), title},
                    {QStringLiteral("newPath"), newPath},
                    {QStringLiteral("startedAt"), startedAt.toString(Qt::ISODate)},
                    {QStringLiteral("finishedAt"), finishedAt.toString(Qt::ISODate)},
                    {QStringLiteral("from"), pathsJson(from)},
                    {QStringLiteral("to"), pathsJson(to)},
                    {QStringLiteral("names"), pathsJson(names)}};
    if (!hadAutoTmm.isEmpty())
        out.insert(QStringLiteral("hadAutoTmm"), QJsonArray::fromStringList(hadAutoTmm));
    if (carried > 0) {
        out.insert(QStringLiteral("carried"), carried);
        out.insert(QStringLiteral("carriedTo"), carriedTo);
        if (!carriedFrom.isEmpty())
            out.insert(QStringLiteral("carriedFrom"), carriedFrom);
        if (!carriedFiles.isEmpty())
            out.insert(QStringLiteral("carriedFiles"), LooseCarry::toJson(carriedFiles));
    }
    if (!replaced.isEmpty())
        out.insert(QStringLiteral("replaced"), QJsonArray::fromStringList(replaced));
    if (!by.isEmpty())
        out.insert(QStringLiteral("by"), by);
    if (foldersRemoved > 0)
        out.insert(QStringLiteral("foldersRemoved"), foldersRemoved);
    if (!usedCopy.isEmpty()) {
        QJsonObject copies;
        for (auto it = usedCopy.cbegin(); it != usedCopy.cend(); ++it)
            copies.insert(it.key(), it.value().toJson());
        out.insert(QStringLiteral("usedCopy"), copies);
    }
    return out;
}

MoveRecord MoveRecord::fromJson(const QJsonObject &object)
{
    MoveRecord record;
    record.id = object.value(QStringLiteral("id")).toString();
    record.kind = object.value(QStringLiteral("kind")).toString();
    record.title = object.value(QStringLiteral("title")).toString();
    record.newPath = object.value(QStringLiteral("newPath")).toString();
    record.startedAt =
        QDateTime::fromString(object.value(QStringLiteral("startedAt")).toString(), Qt::ISODate);
    record.finishedAt =
        QDateTime::fromString(object.value(QStringLiteral("finishedAt")).toString(), Qt::ISODate);
    record.from = pathsOf(object.value(QStringLiteral("from")));
    record.to = pathsOf(object.value(QStringLiteral("to")));
    record.names = pathsOf(object.value(QStringLiteral("names")));
    record.hadAutoTmm = object.value(QStringLiteral("hadAutoTmm")).toVariant().toStringList();
    record.carried = object.value(QStringLiteral("carried")).toInt();
    record.carriedTo = object.value(QStringLiteral("carriedTo")).toString();
    record.carriedFrom = object.value(QStringLiteral("carriedFrom")).toString();
    record.carriedFiles =
        LooseCarry::fromJson(object.value(QStringLiteral("carriedFiles")).toArray());
    record.replaced = object.value(QStringLiteral("replaced")).toVariant().toStringList();
    record.by = object.value(QStringLiteral("by")).toString();
    record.foldersRemoved = object.value(QStringLiteral("foldersRemoved")).toInt();
    const QJsonObject copies = object.value(QStringLiteral("usedCopy")).toObject();
    for (auto it = copies.constBegin(); it != copies.constEnd(); ++it)
        record.usedCopy.insert(it.key(), UsedCopy::fromJson(it.value().toObject()));
    return record;
}

void MoveHistory::add(MoveRecord record, const QDateTime &now)
{
    if (record.from.isEmpty())
        return;
    m_records.prepend(std::move(record));
    prune(now);
}

bool MoveHistory::prune(const QDateTime &now)
{
    const qsizetype before = m_records.size();
    const QDateTime oldest = now.addDays(-kMaxDays);
    m_records.removeIf([&oldest](const MoveRecord &record) {
        return record.finishedAt.isValid() && record.finishedAt < oldest;
    });
    while (m_records.size() > kMaxMoves)
        m_records.removeLast();
    return m_records.size() != before;
}

int MoveHistory::indexOf(const QString &id) const
{
    for (int i = 0; i < m_records.size(); ++i) {
        if (m_records.at(i).id == id)
            return i;
    }
    return -1;
}

const MoveRecord *MoveHistory::find(const QString &id) const
{
    const int at = indexOf(id);
    return at < 0 ? nullptr : &m_records.at(at);
}

MoveRecord *MoveHistory::find(const QString &id)
{
    const int at = indexOf(id);
    return at < 0 ? nullptr : &m_records[at];
}

const MoveRecord *MoveHistory::newest() const
{
    return m_records.isEmpty() ? nullptr : &m_records.constFirst();
}

const MoveRecord *MoveHistory::lastFor(const QString &hash) const
{
    for (const MoveRecord &record : m_records) {
        if (record.from.contains(hash))
            return &record;
    }
    return nullptr;
}

bool MoveHistory::backDone(const QString &id,
                           const QStringList &hashes,
                           const QStringList &filesBack)
{
    const int at = indexOf(id);
    if (at < 0)
        return false;
    MoveRecord &record = m_records[at];
    bool changed = false;
    for (const QString &hash : hashes) {
        changed = record.from.remove(hash) > 0 || changed;
        record.to.remove(hash);
        record.names.remove(hash);
        record.hadAutoTmm.removeAll(hash);
        record.usedCopy.remove(hash);
    }
    // C32 D19: what went back is no longer the move's to carry back.
    const qsizetype files = record.carriedFiles.size();
    record.carriedFiles.removeIf(
        [&filesBack](const CarryFile &file) { return filesBack.contains(file.relative); });
    if (record.carriedFiles.size() != files) {
        record.carried = std::max(0, record.carried - int(files - record.carriedFiles.size()));
        changed = true;
    }
    if (record.from.isEmpty()) {
        m_records.removeAt(at);
        return true;
    }
    return changed;
}

int MoveHistory::BackCheck::stay() const
{
    int count = int(outside.size() + gone.size());
    for (const auto &group : movedAgain)
        count += int(group.second.size());
    return count;
}

MoveHistory::BackCheck MoveHistory::check(const QString &id,
                                          const QHash<QString, QString> &savePaths,
                                          const QStringList &only) const
{
    BackCheck out;
    const int at = indexOf(id);
    if (at < 0)
        return out;
    const MoveRecord &record = m_records.at(at);
    QStringList hashes = record.from.keys();
    hashes.sort();
    for (const QString &hash : std::as_const(hashes)) {
        if (!only.isEmpty() && !only.contains(hash))
            continue;
        const auto now = savePaths.constFind(hash);
        if (now == savePaths.cend()) {
            out.gone << hash;
            continue;
        }
        const QString here = norm(*now);
        if (here == norm(record.to.value(hash))) {
            out.goBack << hash;
            continue;
        }
        // The later move that put it where it is now: newer records come first.
        QString by;
        for (int i = 0; i < at; ++i) {
            const MoveRecord &later = m_records.at(i);
            if (later.from.contains(hash) && norm(later.to.value(hash)) == here) {
                by = later.id;
                break;
            }
        }
        if (by.isEmpty()) {
            out.outside << hash;
            continue;
        }
        auto group = std::find_if(out.movedAgain.begin(),
                                  out.movedAgain.end(),
                                  [&by](const auto &entry) { return entry.first == by; });
        if (group == out.movedAgain.end())
            out.movedAgain.append({by, {hash}});
        else
            group->second << hash;
    }
    // Newest move first, as the history reads.
    std::sort(out.movedAgain.begin(), out.movedAgain.end(), [this](const auto &a, const auto &b) {
        return indexOf(a.first) < indexOf(b.first);
    });
    return out;
}

QJsonArray MoveHistory::toJson() const
{
    QJsonArray out;
    for (const MoveRecord &record : m_records)
        out.append(record.toJson());
    return out;
}

MoveHistory MoveHistory::fromJson(const QJsonArray &array)
{
    MoveHistory history;
    for (const QJsonValue &value : array) {
        MoveRecord record = MoveRecord::fromJson(value.toObject());
        if (!record.id.isEmpty() && !record.from.isEmpty())
            history.m_records.append(std::move(record));
    }
    return history;
}

} // namespace omaseed::core
