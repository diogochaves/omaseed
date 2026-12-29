#pragma once

// What the add sheet, the bar widget and a batch ask of an engine when they add torrents, in
// omaseed's terms (docs/36 §4, docs/DECISIONS.md C14). An unset field is left to the server
// (or, for the fields automatic management decides, to the category). The qBittorrent engine
// turns these into torrents/add's form; another engine sends what it can.

#include "core/ApiError.hpp"
#include "core/engines/DetailsData.hpp"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace omaseed::core {

/// How the files of a new torrent are laid out under its save path.
enum class ContentLayout {
    Original,    ///< as the metainfo has them
    Subfolder,   ///< always in a folder named after the torrent
    NoSubfolder, ///< never in one
};

/// When a torrent that is not added stopped stops all the same (docs/29 D5).
enum class StopCondition {
    MetadataReceived, ///< as soon as its metadata is in, so its files can be chosen
    FilesChecked,     ///< once its files are checked
};

struct AddOptions
{
    std::optional<QString> savePath;
    /// The server's temp folder for this torrent (DECISIONS C47 I9, #271 (1), (4)): false sends
    /// it straight to `savePath`; true downloads it first to `downloadPath` (or the server's
    /// temp folder when that is unset). Unset leaves the server's setting. Engines without
    /// EngineFeatures::tempFolderPerAdd send neither.
    std::optional<bool> useDownloadPath;
    std::optional<QString> downloadPath;
    std::optional<QString> category;
    QStringList tags;
    std::optional<bool> stopped;
    std::optional<bool> skipChecking;
    std::optional<ContentLayout> contentLayout;
    std::optional<QString> rename;
    std::optional<qint64> upLimit; ///< bytes/s
    std::optional<qint64> dlLimit; ///< bytes/s
    std::optional<bool> autoManagement;
    std::optional<bool> sequentialDownload;
    std::optional<bool> firstLastPiece;
    /// One per file, in file order, padding left out: the engine puts it in its own numbers
    /// (C73). Only for one magnet or link whose metadata the engine already looked up
    /// (EngineClient::fetchMetadata, docs/29 §2); empty leaves it off.
    QList<FilePriority> filePriorities;
    std::optional<StopCondition> stopCondition;
    /// The search plugin that fetches a link to a `.torrent` (a search result's, DECISIONS C26
    /// SR9; EngineFeatures::search). Unset leaves it off.
    std::optional<QString> downloader;
};

/// One `.torrent` of an add: the name it is uploaded under and its bytes.
struct AddFile
{
    QString fileName;
    QByteArray bytes;
};

/// What an add answered when it went through: every torrent in it, or some of several. What was
/// asked and didn't follow is in the answer too, never an error (DECISIONS C89).
struct AddResult
{
    /// What became of one torrent sent.
    enum class Took {
        Added,
        AlreadyThere,
        Refused,
        Unsaid, ///< the call was taken and named no torrent
    };
    /// What an engine sets by a call of its own once the torrents are in.
    enum class FollowUp { None, SpeedLimits, Label };

    /// The server took the request and refused the torrents in it (qBittorrent 4.x answers
    /// "Fails." with a 200 for that; 5.x answers 409, which is an error).
    bool refused = false;
    /// The ids of the torrents it added, when the server says (qBittorrent 5.x).
    QStringList addedIds;
    /// Of several sent at once, how many the server says it didn't take while it took the
    /// others; 0 when it doesn't say. Every one refused is `refused`, or an error.
    int missing = 0;
    /// Why the first of the `missing` wasn't taken, when the engine answers one by one
    /// (Transmission, Deluge); no error when the server doesn't say.
    ApiError why;
    /// One for each torrent sent, in the order sent (the `.torrent`s, then the magnets and links),
    /// when the engine answers one by one (Transmission, Deluge); empty when it doesn't.
    QList<Took> each;
    /// The torrents are in and this wasn't set on `unsetIds` (among `addedIds`), for `unsetWhy`,
    /// the first refusal: Transmission's limits, Deluge's label.
    FollowUp unset = FollowUp::None;
    QStringList unsetIds;
    ApiError unsetWhy;
};

} // namespace omaseed::core
