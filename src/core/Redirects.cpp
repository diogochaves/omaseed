#include "core/Redirects.hpp"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QVariant>

namespace omaseed::core::Redirects {

namespace {

constexpr auto kFrom = "omaseedRedirectFrom";
constexpr auto kTo = "omaseedRedirectTo";
/// A longer address is named by its origin alone: the text is the other side's.
constexpr qsizetype kLongestAddress = 120;

const QString kHttp = QStringLiteral("http");
const QString kHttps = QStringLiteral("https");

int portOf(const QUrl &url)
{
    return url.port(url.scheme() == kHttps ? 443 : 80);
}

QString shown(const QUrl &url)
{
    const auto drop = QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment;
    const QString whole = url.toString(drop | QUrl::FullyEncoded);
    return whole.size() <= kLongestAddress
               ? whole
               : url.toString(drop | QUrl::RemovePath | QUrl::FullyEncoded);
}

} // namespace

bool sameOrigin(const QUrl &one, const QUrl &other)
{
    return one.scheme() == other.scheme() && one.host() == other.host() &&
           portOf(one) == portOf(other);
}

void restrict(QNetworkAccessManager *manager)
{
    manager->setRedirectPolicy(QNetworkRequest::UserVerifiedRedirectPolicy);
}

void watch(QNetworkReply *reply)
{
    const QUrl from = reply->url();
    const QNetworkAccessManager::Operation operation = reply->operation();
    QObject::connect(
        reply, &QNetworkReply::redirected, reply, [reply, from, operation](const QUrl &to) {
            // By now the reply has the operation it would go on with: a POST may be a GET.
            if (sameOrigin(from, to) && reply->operation() == operation) {
                Q_EMIT reply->redirectAllowed();
                return;
            }
            reply->setProperty(kFrom, from);
            reply->setProperty(kTo, to);
            reply->abort();
        });
}

ApiError refusal(const QNetworkReply *reply, const QString &what, const QUrl &base)
{
    const QUrl from = reply->property(kFrom).toUrl();
    const QUrl to = reply->property(kTo).toUrl();
    if (!to.isValid())
        return {};
    // ErrorWords::forServer reads these two back (GlobalState keeps only the text).
    if (from.scheme() == kHttp && to.scheme() == kHttps && from.host() == to.host()) {
        QUrl save = base;
        save.setScheme(kHttps);
        save.setPort(portOf(to) == 443 ? -1 : to.port());
        if (save.path() == QLatin1String("/"))
            save.setPath(QString());
        return ApiError(
            ApiError::Kind::Redirect,
            QStringLiteral("%1: redirects to %2, the address to save").arg(what, shown(save)));
    }
    return ApiError(ApiError::Kind::Redirect,
                    QStringLiteral("%1: redirects to %2").arg(what, shown(to)));
}

} // namespace omaseed::core::Redirects
