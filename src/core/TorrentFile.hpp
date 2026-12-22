#pragma once

#include "core/FileNumbers.hpp"

#include <QList>
#include <QString>
#include <QStringList>

namespace omaseed::core {

/// One file described by a .torrent, with its path relative to the torrent's root ('/'
/// separated, even for a single-file torrent where it is just the torrent's name). BEP-47
/// pad files are left out, so the n-th entry is the file qBittorrent calls index n.
struct TorrentFileEntry
{
    QString path;
    qint64 size = 0;

    bool operator==(const TorrentFileEntry &other) const = default;
};

/// A parsed .torrent file: metadata plus the exact infohash(es) needed to talk to trackers
/// and qBittorrent about it. Parsing is synchronous and pure (no I/O); callers doing this for
/// large files off the UI thread should run parse() on QtConcurrent themselves.
class TorrentFile
{
public:
    /// Parses a .torrent file's raw bytes. On failure returns a TorrentFile with isValid()
    /// false; when errorMessage is non-null it is filled with why.
    static TorrentFile parse(const QByteArray &data, QString *errorMessage = nullptr);

    bool isValid() const { return m_valid; }

    QString name;
    qint64 totalSize = 0;
    QList<TorrentFileEntry> files;
    /// BEP-47 pad files (`attr` holding 'p') and BitComet's (by name), in the order the info lists
    /// them, each with its path under the torrent's root as `files` has it (libtorrent's are
    /// `.pad/<size>`). Kept apart so `files` stays qBittorrent's numbering; Transmission counts
    /// them as files (DECISIONS C62 XC1, XC2).
    QList<TorrentFileEntry> padFiles;
    /// Each of `files`' place in the list an engine that counts padding numbers. A v2-only
    /// torrent's too, though its info names no padding: libtorrent puts one after each file
    /// that doesn't end on a piece.
    FileNumbers numbers;

    /// Lowercase hex SHA-1 of the original "info" dict bytes. Empty only when parsing failed.
    QString infoHashV1;
    /// Lowercase hex SHA-256 of the original "info" dict bytes, present only when the torrent
    /// declares "meta version" 2 (BEP-52 v2-only or v1+v2 hybrid). Empty for v1-only torrents.
    QString infoHashV2;

    QString announce;
    /// BEP-12 announce-list: each entry is one tier of tracker URLs, tried in order.
    QList<QStringList> announceList;

    QString comment;
    QString createdBy;
    /// Unix seconds from the "creation date" field, or 0 when absent.
    qint64 creationDate = 0;

    bool isPrivate = false;
    /// The info dict's `source`: the tag a private tracker asks for (#146, C27 CR6); "" when
    /// absent. Inside the info, so it changes the info hash.
    QString source;
    /// The files sit in a folder named `name` (a multi-file torrent), rather than the torrent
    /// being one file called `name`.
    bool multiFile = false;
    qint64 pieceLength = 0;
    qint64 pieceCount = 0;

    /// The id qBittorrent keys this torrent by, and that every `hash=` parameter after the
    /// add takes: see `torrentIdFor`.
    QString torrentId() const;

    /// The info dict carries v1 "pieces": v1-only or hybrid. A v2-only torrent still has an
    /// `infoHashV1` (the SHA-1 of its info bytes) but no v1 metadata.
    bool hasV1() const { return m_hasV1; }
    /// BEP-52 v2 only: a v2 info hash and no v1 metadata (Transmission reads none, C62 XC1).
    bool isV2Only() const { return !m_hasV1 && !infoHashV2.isEmpty(); }
    /// v1 and v2 metadata in one info dict.
    bool isHybrid() const { return m_hasV1 && !infoHashV2.isEmpty(); }

    /// The id qBittorrent (libtorrent 2's `info_hash_t::get_best()`) keys a torrent by in
    /// maindata: its v2 infohash cut to its first 40 hex digits (BEP-52's truncated form)
    /// whenever it has one, hybrid and v2-only alike, else its v1 infohash. Lower case.
    /// The one place this rule lives; App uses it for magnets and parsed files.
    static QString torrentIdFor(const QString &infoHashV1, const QString &infoHashV2);

    /// Builds a magnet link (`magnet:?xt=urn:btih:...&dn=...&tr=...`) for this torrent: the
    /// v1 topic when it has v1 metadata, `xt=urn:btmh:1220<sha256>` when it has v2 (both for
    /// a hybrid), and every tracker from announce/announce-list, deduplicated in order.
    QString magnetLink() const;

    /// Every tracker from announce/announce-list, deduplicated, in order.
    QStringList trackers() const;

    /// `data` with its BEP-52 "piece layers" put right where qBittorrent's `torrents/export`
    /// (libtorrent's writer) breaks them: files of identical content share one
    /// "pieces root", and the exported layer under that root is the file's layer once per
    /// file that shares it, which libtorrent then refuses to load ("a piece layer is
    /// invalid"; torrents/add answers 415, #71). A layer that is exactly whole copies of its
    /// first `ceil(length / piece length) × 32` bytes is cut back to them. Nothing else is
    /// touched (the "info" bytes, so the hashes, stay as they are); `data` comes back as it
    /// is when nothing needs it, or when it is not a .torrent this can read. `repaired`, when
    /// given, is set to the number of layers cut.
    static QByteArray repairPieceLayers(const QByteArray &data, int *repaired = nullptr);

private:
    bool m_valid = false;
    /// The info dict carries v1 "pieces" (v1-only or hybrid).
    bool m_hasV1 = false;
};

} // namespace omaseed::core
