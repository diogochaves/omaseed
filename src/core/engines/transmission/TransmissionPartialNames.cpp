#include "core/engines/transmission/TransmissionPartialNames.hpp"

#include "core/engines/transmission/TransmissionRpc.hpp"
#include "core/engines/transmission/TransmissionTranslate.hpp"

#include <QJsonArray>
#include <QPointer>

#include <algorithm>

namespace omaseed::core::TransmissionPartialNames {

namespace {

using Retry = TransmissionRpc::Retry;

/// tr_torrent_activity: waiting for its check, and in it.
constexpr int kStatusCheckWait = 1;
constexpr int kStatusChecking = 2;

} // namespace

bool isChecking(const QJsonObject &torrent)
{
    const int status = torrent.value(QLatin1String("status")).toInt();
    return status == kStatusCheckWait || status == kStatusChecking;
}

void putBack(TransmissionRpc *rpc,
             QObject *context,
             const QStringList &hashes,
             bool all,
             std::function<bool()> live,
             std::function<void(PartialNames)> then)
{
    if (rpc == nullptr)
        return then(PartialNames::StillOff);
    const QPointer<TransmissionRpc> wire(rpc);
    const auto turnOn = [wire, context, live, then] {
        if (wire.isNull())
            return then(PartialNames::StillOff);
        const QJsonObject params{{QStringLiteral("fields"), QJsonArray{kSetting}}};
        wire->call(QStringLiteral("session_get"), params, Retry::OnTransient)
            ->then(context, [wire, context, live, then](const Result<QJsonObject> &r) {
                if (!live())
                    return;
                if (r.isError() || wire.isNull())
                    return then(PartialNames::StillOff);
                if (r.value().value(kSetting).toBool())
                    return then(PartialNames::ChangedMeanwhile); // not ours to turn off again
                wire->call(QStringLiteral("session_set"), {{kSetting, true}})
                    ->then(context, [live, then](const Result<QJsonObject> &y) {
                        if (!live())
                            return;
                        then(y.isError() ? PartialNames::StillOff : PartialNames::OffAndBack);
                    });
            });
    };
    if (!all && hashes.isEmpty())
        return turnOn(); // nothing on the daemon to wait for
    QJsonObject params{{QStringLiteral("fields"),
                        QJsonArray{QStringLiteral("hash_string"), QStringLiteral("status")}}};
    if (!all)
        params.insert(QStringLiteral("ids"), QJsonArray::fromStringList(hashes));
    rpc->call(QStringLiteral("torrent_get"), params, Retry::OnTransient)
        ->then(context, [live, then, turnOn](const Result<QJsonObject> &x) {
            if (!live())
                return;
            if (x.isError())
                return then(PartialNames::StillOff);
            const QList<QJsonObject> rows = TransmissionTranslate::rows(x.value());
            // A check that ends with it off names the files back (or keeps the source's
            // names); one still to end would name them .part if it went back on now.
            if (std::any_of(rows.cbegin(), rows.cend(), isChecking))
                return then(PartialNames::StillOff);
            turnOn();
        });
}

} // namespace omaseed::core::TransmissionPartialNames
