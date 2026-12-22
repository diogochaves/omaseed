#pragma once

// FileNumbers — a torrent's real files against the whole list an engine numbers (#383, #386;
// docs/DECISIONS.md C73). A torrent may hold BEP-47 padding between its files. qBittorrent
// leaves it out of its lists and numbers; Transmission and Deluge count it, in the order of the
// info's own list, and Deluge pads a v2-only torrent whose info names none
// (scripts/dev/research/383-padding-indexes). omaseed's own number for a file is
// qBittorrent's: its place in TorrentFile::files, in the add sheet and in an export's records.
//
// The one map between the two: every index or list that crosses to or from an engine that
// counts the padding (EngineFeatures::countsPadding) goes through it. One made of nothing maps
// every number to itself.

#include <QList>
#include <QString>

#include <optional>
#include <utility>

namespace omaseed::core {

class FileNumbers
{
public:
    /// The whole list in order: each entry is a file or the padding after one.
    void addFile() { m_at.append(m_listed++); }
    void addPadding() { ++m_listed; }

    /// The same told from an engine's own list, (path, size) in its order, where there is no
    /// .torrent to ask: by isPadding.
    static FileNumbers ofListed(const QList<std::pair<QString, qint64>> &list);
    /// Padding by its name: libtorrent's `.pad/<size>` (qBittorrent's creator, every hybrid on
    /// a Deluge) or BitComet's `_____padding_file_`. `size` below 0: not known.
    static bool isPadding(const QString &path, qint64 size = -1);
    /// BitComet's padding, which its .torrent marks by name alone: libtorrent's own rule, the
    /// name anywhere in the path. A `.pad/` without BEP-47's `attr` is a file to libtorrent.
    static bool isBitCometPadding(const QString &path);

    int files() const { return int(m_at.size()); }
    int listed() const { return m_listed; }
    bool padded() const { return m_listed > files(); }

    /// The engine's number for file `file`.
    int toListed(int file) const { return m_at.value(file, file); }

    /// One value per file as one per entry of the engine's list. Padding takes the value of the
    /// file before it, whose last piece it shares: left wanted beside a skipped file, it has
    /// Transmission download that piece and count it missing. A list of another length, or with
    /// no padding to count, is returned as it is.
    template<class T>
    QList<T> toListed(const QList<T> &perFile) const
    {
        if (!padded() || perFile.isEmpty() || perFile.size() != files())
            return perFile;
        QList<T> out;
        out.reserve(m_listed);
        int file = 0;
        for (int at = 0; at < m_listed; ++at) {
            if (file + 1 < files() && m_at.at(file + 1) <= at)
                ++file;
            out.append(perFile.at(file));
        }
        return out;
    }

    /// An engine's list as one value per file: its padding left out, or as it is when it holds
    /// none. Nothing for a list of any other length: which file is which can't be told.
    template<class T>
    std::optional<QList<T>> toFiles(const QList<T> &list) const
    {
        if (list.size() == files())
            return list;
        if (list.size() != m_listed)
            return std::nullopt;
        QList<T> out;
        out.reserve(m_at.size());
        for (const int at : m_at)
            out.append(list.at(at));
        return out;
    }

private:
    QList<int> m_at;  ///< each file's place in the whole list
    int m_listed = 0; ///< the whole list's length
};

} // namespace omaseed::core
