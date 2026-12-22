#pragma once

// FilePlaces — where the library's folders really are (DECISIONS C68, #397): two torrents saved in
// `/data/films` and `/alias/films` use the same files when the one is a symlink to the other, a
// bind mount of it, or a pool (mergerfs, overlay) and the drive under it. Comparing paths as text
// sees none of those, and a delete or a move then takes a file another torrent uses.
//
// read() looks at the disk once, on a worker, and gives a snapshot: plain data, safe to copy to
// another thread. key() then says, without the disk, where a path is, in a form that is the same
// for every path to one file and that nests as paths do (SharedData::isUnder). It is only for
// comparing, never a path to open.
//
// - Symlinks, bind mounts, btrfs subvolumes: each folder is resolved once, to its filesystem and
//   the folder there (/proc/self/mountinfo). No torrent's file is stat'd. A link to a folder
//   straight in a folder given (a torrent's own folder kept elsewhere) is followed too.
// - A pool shows a drive's files under a device of its own, so only a file tells: the files at
//   stake (the ones a delete or a move may take) are looked for in the folders on the other side
//   of a pool, by their names (SecondCopy::sameEntry). Where no folder is on a pool, a network
//   or FUSE mount, nothing is looked for.
// - Two hard links in two folders are two keys: one can go and the other stays.
// - Not seen: a link in place of a single file, or deeper in a torrent's folder.
//
// Callers compare the text too, and take either as an answer: a key only ever adds a match.

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace omaseed::core {

class FilePlaces
{
public:
    /// Where `folders` are (this machine's paths: the library's save folders, and any other a
    /// compared path is under). `atStake`: files whose other paths are to be found when a pool
    /// is between two of the folders. Reads the disk: on a worker.
    static FilePlaces read(const QStringList &folders, const QStringList &atStake = {});

    /// `local` as compared, or `local` itself under no folder read.
    QString key(const QString &local) const;
    /// Whether every one of `folders` was read.
    bool knows(const QStringList &folders) const;
    /// Whether a pool (or a network or FUSE mount) is between one of `folders` and another folder
    /// read: then only read() with the files at stake can tell.
    bool acrossPool(const QStringList &folders) const;

private:
    struct Place
    {
        QString key;
        QString mount;     ///< its filesystem ("8:1"), "" when unknown
        bool view = false; ///< on a filesystem that shows another's files
    };
    /// The folders of two keys are one: every path under the one is the same under the other.
    void join(const QString &one, const QString &two);
    /// The one key of all those join() made the same.
    QString resolved(const QString &path) const;

    QHash<QString, Place> m_folders; ///< local path → where it is; also mounts and links in them
    QHash<QString, QString> m_same;  ///< key of a folder → the key it goes by (join)
    QSet<QString> m_read;            ///< the folders given
};

} // namespace omaseed::core
