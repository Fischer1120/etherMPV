#pragma once

#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

namespace BiliUrl {
inline bool isOrigin(const QUrl &url, QStringView host)
{
    return url.isValid() && url.scheme() == u"https" && url.host() == host
        && url.port(443) == 443 && url.userInfo().isEmpty();
}

inline bool validScanUrl(const QUrl &url, const QString &key)
{
    using namespace Qt::StringLiterals;
    static const QRegularExpression keyPattern(u"\\A[A-Za-z0-9_-]{16,128}\\z"_s);
    if (!keyPattern.match(key).hasMatch() || url.hasFragment() || url.toEncoded().size() > 512)
        return false;

    // The passport API now returns a separate account.bilibili.com scan page.
    // This allowlist is only for the QR image, never for cookie exchange.
    const auto path = url.path(QUrl::FullyEncoded);
    const bool current = isOrigin(url, u"account.bilibili.com") && path == u"/h5/account-h5/auth/scan-web";
    const bool legacy = isOrigin(url, u"passport.bilibili.com") && path == u"/h5-app/passport/login/scan";
    if (!current && !legacy)
        return false;
    const QUrlQuery query(url);
    const auto callbacks = query.allQueryItemValues(u"callback"_s);
    return query.allQueryItemValues(u"qrcode_key"_s) == QStringList{key}
        && (callbacks.isEmpty() || callbacks == QStringList{u"close"_s});
}
}
