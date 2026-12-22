#include "core/FileNumbers.hpp"

namespace omaseed::core {

bool FileNumbers::isBitCometPadding(const QString &path)
{
    return path.contains(QLatin1String("_____padding_file_"));
}

bool FileNumbers::isPadding(const QString &path, qint64 size)
{
    if (isBitCometPadding(path))
        return true;
    const QString name = path.section(QLatin1Char('/'), -1);
    if (path.section(QLatin1Char('/'), -2, -2) != QLatin1String(".pad"))
        return false;
    bool number = false;
    const qint64 said = name.toLongLong(&number);
    return number && (size < 0 || said == size);
}

FileNumbers FileNumbers::ofListed(const QList<std::pair<QString, qint64>> &list)
{
    FileNumbers numbers;
    for (const auto &[path, size] : list) {
        if (isPadding(path, size))
            numbers.addPadding();
        else
            numbers.addFile();
    }
    return numbers;
}

} // namespace omaseed::core
