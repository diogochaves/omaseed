#include "core/CopyJournal.hpp"

#include "core/Format.hpp"

namespace omaseed::core::CopyJournal {

QString used(const Used &copy)
{
    QString line = QStringLiteral("move: %1 used the copy in %2, checked %3 %")
                       .arg(copy.name, copy.to)
                       .arg(copy.checkedPercent);
    if (!copy.sharedWith.isEmpty()) {
        // FT6: board 26's rule, C56 RF4's words.
        return line + QStringLiteral("; its copy in %1 stays: %2 seed%3 it")
                          .arg(copy.from,
                               copy.sharedWith.join(QStringLiteral(", ")),
                               copy.sharedWith.size() == 1 ? QStringLiteral("s") : QString());
    }
    if (copy.keptAsAsked)
        return line + QStringLiteral("; its copy in %1 kept, as asked").arg(copy.from);
    if (!copy.refused.isEmpty())
        return line + QStringLiteral("; its copy in %1 stays: %2").arg(copy.from, copy.refused);
    if (copy.filesDeleted > 0)
        line += QStringLiteral("; deleted its %1 %2 (%3) from %4")
                    .arg(Format::count(copy.filesDeleted),
                         copy.filesDeleted == 1 ? QStringLiteral("file") : QStringLiteral("files"),
                         Format::size(copy.bytesDeleted),
                         copy.from);
    else
        line += QStringLiteral("; nothing deleted from %1").arg(copy.from); // all stayed or gone
    if (copy.kept > 0)
        line += QStringLiteral("; kept %1 no torrent owns").arg(Format::count(copy.kept));
    if (copy.stayed > 0)
        line += QStringLiteral("; %1 stayed, %2 size changed since the move was checked")
                    .arg(Format::count(copy.stayed),
                         copy.stayed == 1 ? QStringLiteral("its") : QStringLiteral("their"));
    return line;
}

QString checkedShort(const QString &name, const QString &to, const QString &from, int percent)
{
    if (percent < 0)
        return QStringLiteral("move: %1: the copy in %2 didn't check; pointed back at %3; both "
                              "kept")
            .arg(name, to, from);
    return QStringLiteral("move: %1: the copy in %2 checked %3 %; pointed back at %4; both kept")
        .arg(name, to)
        .arg(percent)
        .arg(from);
}

QString stuckShort(const QString &name, const QString &to, const QString &from, int minutes)
{
    return QStringLiteral("move: %1: the copy in %2 was still checking after %3 min; pointed "
                          "back at %4; both kept")
        .arg(name, to)
        .arg(minutes)
        .arg(from);
}

} // namespace omaseed::core::CopyJournal
