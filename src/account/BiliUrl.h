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

// Only let the image loader see Bilibili's public image CDN, never an API URL.
inline QUrl image(const QString &source)
{
    using namespace Qt::StringLiterals;
    static const QRegularExpression cdn(u"\\Ai[0-9]+\\.hdslb\\.com\\z"_s);
    QUrl url(source, QUrl::StrictMode);
    if (!url.isValid() || source.size() > 1024 || !cdn.match(url.host()).hasMatch()
        || (!url.scheme().isEmpty() && url.scheme() != u"http" && url.scheme() != u"https")
        || !url.userInfo().isEmpty() || url.port() != -1 || !url.path().startsWith(u"/bfs/")
        || url.path().contains(u".."))
        return {};
    url.setScheme(u"https"_s);
    return url.adjusted(QUrl::RemoveQuery | QUrl::RemoveFragment);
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
