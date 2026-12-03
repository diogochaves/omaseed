#include "core/IncomingRoom.hpp"

#include <algorithm>

namespace omaseed::core::IncomingRoom {

QList<Drive> sum(const QList<Incoming> &incoming, bool preallocates)
{
    QList<Drive> out;
    for (const Incoming &one : incoming) {
        auto it = std::find_if(out.begin(), out.end(), [&one](const Drive &drive) {
            return drive.drive == one.drive;
        });
        if (it == out.end()) {
            Drive drive;
            drive.drive = one.drive;
            drive.keep = one.keep;
            drive.preallocated = preallocates;
            out << drive;
            it = std::prev(out.end());
        }
        Drive &drive = *it;
        drive.onDisk += one.onDisk;
        drive.fullSize += std::max(one.onDisk, one.fullSize);
        drive.growing += one.growing;
        drive.hashes << one.hashes;
        if (one.line >= 0 && !drive.lines.contains(one.line))
            drive.lines << one.line;
        // The tightest reading of the drive wins; what's promised there is the same figure for
        // every line, so the largest is taken, never their sum.
        if (one.free >= 0 && (drive.free < 0 || one.free < drive.free))
            drive.free = one.free;
        drive.keep = std::max(drive.keep, one.keep);
        drive.promised = std::max(drive.promised, one.promised);
    }
    for (Drive &drive : out) {
        drive.needs = preallocates ? drive.fullSize : drive.onDisk;
        drive.seen = drive.free >= 0;
        drive.room = drive.seen ? drive.free - drive.keep - drive.promised : -1;
        drive.over = drive.seen && drive.needs > drive.room;
    }
    return out;
}

bool preallocates(const QVariantMap &prefs, EngineKind engine, bool *known)
{
    const auto said = [&prefs, known](const char *key) {
        const QString name = QString::fromLatin1(key);
        if (known != nullptr)
            *known = prefs.contains(name);
        return !prefs.contains(name) || prefs.value(name).toBool();
    };
    switch (engine) {
    case EngineKind::Qbittorrent:
        return said("preallocate_all");
    case EngineKind::Deluge:
        return said("pre_allocate_storage");
    case EngineKind::Transmission:
        return said("preallocation"); // 0 none, 1 sparse, 2 full: any but 0 is true
    case EngineKind::Unknown:
        break;
    }
    if (known != nullptr)
        *known = false;
    return true;
}

} // namespace omaseed::core::IncomingRoom
