#include "core/MountInfo.hpp"

#include <QFile>
#include <QRegularExpression>
#include <QStringList>

namespace omaseed::core::MountInfo {

QString unescape(const QString &field)
{
    static const QRegularExpression octal(QStringLiteral("\\\\([0-7]{3})"));
    QString out;
    qsizetype last = 0;
    auto it = octal.globalMatch(field);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out += field.mid(last, m.capturedStart() - last);
        out += QChar(m.captured(1).toInt(nullptr, 8));
        last = m.capturedEnd();
    }
    return out + field.mid(last);
}

QList<Entry> read(const QString &path)
{
    QList<Entry> out;
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    static const QRegularExpression space(QStringLiteral("\\s+"));
    const QStringList lines = QString::fromUtf8(in.readAll()).split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        const QStringList fields = raw.trimmed().split(space, Qt::SkipEmptyParts);
        if (fields.size() <= 4)
            continue;
        Entry entry;
        entry.id = fields.at(0).toInt();
        entry.root = unescape(fields.at(3));
        entry.majMin = fields.at(2);
        entry.mountPoint = unescape(fields.at(4));
        const qsizetype dash = fields.indexOf(QStringLiteral("-"), 5);
        if (dash > 0 && dash + 1 < fields.size())
            entry.fsType = fields.at(dash + 1);
        if (dash > 0 && dash + 2 < fields.size())
            entry.source = unescape(fields.at(dash + 2));
        if (dash > 0 && dash + 3 < fields.size())
            entry.indirect =
                entry.fsType == QLatin1String("autofs") &&
                fields.at(dash + 3).split(QLatin1Char(',')).contains(QLatin1String("indirect"));
        out << entry;
    }
    return out;
}

} // namespace omaseed::core::MountInfo
