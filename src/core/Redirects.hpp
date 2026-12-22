#pragma once

// Redirects: where a request may be sent on to (DECISIONS C84).
//
// Qt follows a redirect with every header the request had, `Authorization` included, to any
// host, and repeats a POST's body there after a 307 or 308. A request of omaseed's holds the
// server's login, its session or an action, so it follows a redirect only on the origin it was
// sent to (scheme, host and port), and only while it stays the request it was: after a 301,
// 302 or 303 Qt sends a POST again as a GET with no body. Any other redirect is refused before
// anything is sent, with an ApiError::Kind::Redirect that names where it pointed. The same
// host over https is refused too: the error names the address to save.
//
//     Redirects::restrict(nam);                  // once, for every request of the manager
//     Redirects::watch(nam->get(request));       // each reply, before it can finish
//     Redirects::refusal(reply, what, baseUrl);  // in `finished`, before anything else

#include "core/ApiError.hpp"

#include <QString>
#include <QUrl>

QT_BEGIN_NAMESPACE
class QNetworkAccessManager;
class QNetworkReply;
QT_END_NAMESPACE

namespace omaseed::core::Redirects {

/// Whether both have one scheme, host and port (a scheme's own port may be left out).
bool sameOrigin(const QUrl &one, const QUrl &other);

/// Nothing `manager` sends follows a redirect by itself: watch() decides on each.
void restrict(QNetworkAccessManager *manager);
/// Lets `reply` follow the redirects it may, and aborts it at the first it may not.
void watch(QNetworkReply *reply);
/// The error of a reply watch() aborted; no error for any other. `what` names the request and
/// `base` is the server's saved address.
ApiError refusal(const QNetworkReply *reply, const QString &what, const QUrl &base);

} // namespace omaseed::core::Redirects
