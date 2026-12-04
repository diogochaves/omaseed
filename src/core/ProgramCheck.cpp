#include "core/ProgramCheck.hpp"

#include "core/Format.hpp"

#include <QCoreApplication>
#include <QHash>
#include <QVariantList>

#include <optional>

namespace omaseed::core::ProgramCheck {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("ProgramCheck", text);
}

/// "A", "A and B", "A, B and 3 more": AX3 names two, then counts the rest.
QString named(const QList<Program> &programs)
{
    if (programs.size() == 1)
        return programs.constFirst().path;
    if (programs.size() == 2)
        return tr("%1 and %2").arg(programs.at(0).path, programs.at(1).path);
    return tr("%1, %2 and %3 more")
        .arg(programs.at(0).path, programs.at(1).path)
        .arg(programs.size() - 2);
}

/// The kind with the most bytes, or nothing when two share the top.
std::optional<FileKinds::Kind> biggestKind(const QList<TorrentFileEntry> &files,
                                           const QList<FileKinds::Kind> &kinds)
{
    QHash<int, qint64> bytes;
    for (int at = 0; at < int(files.size()) && at < int(kinds.size()); ++at)
        bytes[int(kinds.at(at))] += files.at(at).size;
    std::optional<FileKinds::Kind> biggest;
    qint64 most = -1;
    bool tie = false;
    for (auto it = bytes.cbegin(); it != bytes.cend(); ++it) {
        if (it.value() > most) {
            most = it.value();
            biggest = FileKinds::Kind(it.key());
            tie = false;
        } else if (it.value() == most) {
            tie = true;
        }
    }
    return tie ? std::nullopt : biggest;
}

} // namespace

Result check(const QList<TorrentFileEntry> &files,
             const QList<FileKinds::Kind> &kinds,
             const QList<bool> &wanted)
{
    Result result;
    QList<Program> ticked;
    qint64 allBytes = 0;
    for (int at = 0; at < int(files.size()) && at < int(kinds.size()); ++at) {
        if (kinds.at(at) != FileKinds::Kind::Programs)
            continue;
        const Program program{at, files.at(at).path, files.at(at).size};
        result.programs.append(program);
        allBytes += program.size;
        if (at >= int(wanted.size()) || wanted.at(at)) {
            ticked.append(program);
            result.bytes += program.size;
        }
    }
    if (result.programs.isEmpty())
        return result;

    // AX2: only a video's or an album's torrent; a tie for the biggest kind says nothing.
    const std::optional<FileKinds::Kind> biggest = biggestKind(files, kinds);
    if (biggest != FileKinds::Kind::Video && biggest != FileKinds::Kind::Audio)
        return result;
    const bool video = biggest == FileKinds::Kind::Video;
    result.speaks = true;
    result.content = video ? QStringLiteral("video") : QStringLiteral("audio");

    if (ticked.isEmpty()) {
        // AX3: skipped, the line says so with undo.
        result.skipped = true;
        result.bytes = allBytes;
        const bool one = result.programs.size() == 1;
        result.skippedLine =
            one ? tr("Skipped %1.")
                      .arg(result.programs.constFirst().path.section(QLatin1Char('/'), -1))
                : tr("Skipped %1 programs.").arg(result.programs.size());
        result.skippedDetail = one ? tr("It won't download, so this torrent won't seed whole.")
                                   : tr("They won't download, so this torrent won't seed whole.");
        result.undo = tr("undo");
        return result;
    }

    const bool one = ticked.size() == 1;
    const QString size = Format::size(result.bytes);
    if (video) {
        result.headline =
            one ? tr("A video with a program inside: %1, %2.").arg(named(ticked), size)
                : tr("A video with %1 programs inside: %2, %3.")
                      .arg(QString::number(ticked.size()), named(ticked), size);
        result.detail = one ? tr("A video plays without one. A program in a video's torrent is how "
                                 "most torrent malware arrives.")
                            : tr("A video plays without them. A program in a video's torrent is "
                                 "how most torrent malware arrives.");
    } else {
        result.headline = one ? tr("Music with a program inside: %1, %2.").arg(named(ticked), size)
                              : tr("Music with %1 programs inside: %2, %3.")
                                    .arg(QString::number(ticked.size()), named(ticked), size);
        result.detail = one ? tr("Music plays without one. A program in an album's torrent is how "
                                 "most torrent malware arrives.")
                            : tr("Music plays without them. A program in an album's torrent is "
                                 "how most torrent malware arrives.");
    }
    result.action = one ? tr("skip it") : tr("skip them");
    return result;
}

QVariantMap Result::toMap() const
{
    QVariantList list;
    for (const Program &program : programs) {
        list.append(QVariantMap{
            {QStringLiteral("index"), program.index},
            {QStringLiteral("path"), program.path},
            {QStringLiteral("size"), program.size},
        });
    }
    return {
        {QStringLiteral("speaks"), speaks},
        {QStringLiteral("content"), content},
        {QStringLiteral("programs"), list},
        {QStringLiteral("bytes"), bytes},
        {QStringLiteral("headline"), headline},
        {QStringLiteral("detail"), detail},
        {QStringLiteral("action"), action},
        {QStringLiteral("skipped"), skipped},
        {QStringLiteral("skippedLine"), skippedLine},
        {QStringLiteral("skippedDetail"), skippedDetail},
        {QStringLiteral("undo"), undo},
    };
}

} // namespace omaseed::core::ProgramCheck
