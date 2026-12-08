#pragma once

// TransmissionPartialNames — what a Transmission import and export share about the daemon's
// "Add .part to unfinished files" (`rename_partial_files`; docs/DECISIONS.md C64, C66): the
// setting's name, the check states, and the step that puts the setting back on once nothing
// it was held off for is checking.

#include "core/TorrentsImportPlan.hpp"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

namespace omaseed::core {

class TransmissionRpc;

namespace TransmissionPartialNames {

using PartialNames = TorrentsImportPlan::PartialNames;

/// The session field.
inline const QString kSetting = QStringLiteral("rename_partial_files");

/// tr_torrent_activity 1 (waiting for its check) or 2 (in it), from a torrent_get row with
/// `status`.
bool isChecking(const QJsonObject &torrent);

/// C64 PN2, C66 PB2: once none of `hashes` (every torrent on the daemon, with `all`) is
/// checking, the setting back on, only if it is still off. `then` hears OffAndBack, or
/// ChangedMeanwhile when someone turned it on meanwhile, or StillOff when one of them still
/// checks or the daemon didn't answer (whoever holds the journal keeps it then). `live` is
/// asked before each answer is used: false drops it, and `then` is never called. With no
/// `hashes` and not `all`, the setting is asked at once. A null `rpc` is StillOff, at once.
void putBack(TransmissionRpc *rpc,
             QObject *context,
             const QStringList &hashes,
             bool all,
             std::function<bool()> live,
             std::function<void(PartialNames)> then);

} // namespace TransmissionPartialNames

} // namespace omaseed::core
