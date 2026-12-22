#include "BiliAccount.h"
#include "BiliUrl.h"
#include "qrcodegen.hpp"

#include <QBuffer>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QSettings>
#include <QUrlQuery>

#ifdef Q_OS_MACOS
#include <Security/Security.h>
#endif

using namespace Qt::StringLiterals;

namespace {
constexpr auto passport = u"passport.bilibili.com";
constexpr auto gamePassport = u"passport.biligame.com";
constexpr auto api = u"api.bilibili.com";
constexpr auto cookieName = "SESSDATA";
constexpr auto csrfName = "bili_jct";
constexpr int maxReplyBytes = 128 * 1024;
constexpr int qrLifetimeMs = 180000;

using BiliUrl::isOrigin;

bool isExchangeUrl(const QUrl &url)
{
    const auto path = url.path(QUrl::FullyEncoded);
    return (isOrigin(url, passport) || isOrigin(url, gamePassport))
        && (path == u"/x/passport-login/web/crossDomain" || path == u"/crossDomain")
        && !url.hasFragment();
}

bool validCookieValue(const QByteArray &value)
{
    if (value.size() < 16 || value.size() > 1024)
        return false;
    for (auto character : value) {
        const auto byte = static_cast<unsigned char>(character);
        if (byte <= 0x20 || byte >= 0x7f || byte == ';' || byte == '\\' || byte == '"')
            return false;
    }
    return true;
}

bool liveCookie(const QNetworkCookie &cookie)
{
    return cookie.name() == cookieName && validCookieValue(cookie.value())
        && (cookie.isSessionCookie() || cookie.expirationDate() > QDateTime::currentDateTimeUtc());
}

bool liveCsrf(const QNetworkCookie &cookie)
{
    static const QRegularExpression token(u"\\A[0-9a-fA-F]{32}\\z"_s);
    return cookie.name() == csrfName && token.match(QString::fromLatin1(cookie.value())).hasMatch()
        && (cookie.isSessionCookie() || cookie.expirationDate() > QDateTime::currentDateTimeUtc());
}

struct Credentials {
    QNetworkCookie session;
    QNetworkCookie csrf;
};

Credentials credentialsFrom(const QNetworkReply *reply)
{
    Credentials result;
    const auto origin = reply->url();
    if (!isOrigin(origin, passport) && !isOrigin(origin, gamePassport))
        return result;
    const auto parent = isOrigin(origin, passport) ? u"bilibili.com"_s : u"biligame.com"_s;
    for (const auto &[name, value] : reply->rawHeaderPairs()) {
        if (name.compare("Set-Cookie", Qt::CaseInsensitive) != 0)
            continue;
        for (const auto &cookie : QNetworkCookie::parseCookies(value)) {
            const auto domain = cookie.domain();
            if (!domain.isEmpty() && domain != origin.host() && domain != parent && domain != u"."_s + parent)
                continue;
            if (liveCookie(cookie))
                result.session = cookie;
            else if (liveCsrf(cookie))
                result.csrf = cookie;
        }
    }
    return result;
}

QJsonObject dataFrom(QNetworkReply *reply)
{
    const auto root = QJsonDocument::fromJson(reply->readAll()).object();
    return root.value(u"code"_s).toInt(-1) == 0 ? root.value(u"data"_s).toObject() : QJsonObject();
}

QUrl qrFor(const QUrl &url)
{
    try {
        const auto qr = qrcodegen::QrCode::encodeText(url.toEncoded().constData(), qrcodegen::QrCode::Ecc::MEDIUM);
        constexpr int border = 4;
        constexpr int pixels = 6;
        const auto size = (qr.getSize() + border * 2) * pixels;
        QImage image(size, size, QImage::Format_RGB32);
        if (image.isNull())
            return {};
        image.fill(Qt::white);
        for (int y = 0; y < qr.getSize(); ++y) {
            for (int x = 0; x < qr.getSize(); ++x) {
                if (!qr.getModule(x, y))
                    continue;
                for (int row = 0; row < pixels; ++row) {
                    auto *line = reinterpret_cast<QRgb *>(image.scanLine((y + border) * pixels + row));
                    std::fill_n(line + (x + border) * pixels, pixels, qRgb(0, 0, 0));
                }
            }
        }
        QByteArray png;
        QBuffer device(&png);
        if (device.open(QIODevice::WriteOnly) && image.save(&device, "PNG"))
            return QUrl::fromEncoded("data:image/png;base64," + png.toBase64());
    } catch (const std::exception &) {
        return {};
    }
    return {};
}

#ifdef Q_OS_MACOS
constexpr auto storageDisabled = "bilibili/session-storage-disabled";

CFMutableDictionaryRef keychainQuery()
{
    const auto query = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                 &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, CFSTR("MpvDesktop.Bilibili"));
    CFDictionarySetValue(query, kSecAttrAccount, CFSTR("WebSession"));
    return query;
}

QNetworkCookie storedCookie(QNetworkCookie &csrf)
{
    if (QSettings().value(QLatin1StringView(storageDisabled)).toBool())
        return QNetworkCookie();
    const auto query = keychainQuery();
    CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);
    CFDictionarySetValue(query, kSecUseAuthenticationUI, kSecUseAuthenticationUIFail);
    CFTypeRef result = nullptr;
    const auto status = SecItemCopyMatching(query, &result);
    CFRelease(query);
    if (status != errSecSuccess || !result)
        return QNetworkCookie();
    QNetworkCookie cookie;
    if (CFGetTypeID(result) == CFDataGetTypeID()) {
        const auto data = static_cast<CFDataRef>(result);
        const auto length = CFDataGetLength(data);
        if (length <= 2048) {
            const auto bytes = reinterpret_cast<const char *>(CFDataGetBytePtr(data));
            const auto record = QJsonDocument::fromJson(QByteArray::fromRawData(bytes, length)).object();
            const auto expiry = QDateTime::fromSecsSinceEpoch(static_cast<qint64>(record.value(u"expires"_s).toDouble()), Qt::UTC);
            cookie = QNetworkCookie(cookieName, record.value(u"session"_s).toString().toLatin1());
            cookie.setExpirationDate(expiry);
            QNetworkCookie token(csrfName, record.value(u"csrf"_s).toString().toLatin1());
            token.setExpirationDate(QDateTime::fromSecsSinceEpoch(record.value(u"csrfExpires"_s).toInteger(), Qt::UTC));
            if (liveCookie(cookie) && liveCsrf(token))
                csrf = token;
        }
    }
    CFRelease(result);
    return liveCookie(cookie) ? cookie : QNetworkCookie();
}

bool storeCookie(const QNetworkCookie &cookie, const QNetworkCookie &csrf)
{
    if (cookie.isSessionCookie())
        return false;
    QJsonObject record{{u"session"_s, QString::fromLatin1(cookie.value())},
                       {u"expires"_s, static_cast<double>(cookie.expirationDate().toSecsSinceEpoch())}};
    if (liveCsrf(csrf) && !csrf.isSessionCookie()) {
        record.insert(u"csrf"_s, QString::fromLatin1(csrf.value()));
        record.insert(u"csrfExpires"_s, csrf.expirationDate().toSecsSinceEpoch());
    }
    const auto bytes = QJsonDocument(record).toJson(QJsonDocument::Compact);
    const auto data = CFDataCreate(kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(bytes.constData()), bytes.size());
    if (!data)
        return false;

    const auto query = keychainQuery();
    const auto values = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                  &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(values, kSecValueData, data);
    const auto updated = SecItemUpdate(query, values);
    auto status = updated;
    if (updated == errSecItemNotFound) {
        CFDictionarySetValue(query, kSecValueData, data);
        status = SecItemAdd(query, nullptr);
    }
    CFRelease(values);
    CFRelease(query);
    CFRelease(data);
    if (status == errSecSuccess)
        QSettings().remove(QLatin1StringView(storageDisabled));
    return status == errSecSuccess;
}

bool forgetCookie()
{
    QSettings().setValue(QLatin1StringView(storageDisabled), true);
    const auto query = keychainQuery();
    const auto status = SecItemDelete(query);
    CFRelease(query);
    if (status == errSecSuccess || status == errSecItemNotFound) {
        QSettings().remove(QLatin1StringView(storageDisabled));
        return true;
    }
    return false;
}
#else
QNetworkCookie storedCookie(QNetworkCookie &) { return QNetworkCookie(); }
bool storeCookie(const QNetworkCookie &, const QNetworkCookie &) { return false; }
bool forgetCookie() { return true; }
#endif

class AccountCookieJar final : public QNetworkCookieJar
{
public:
    AccountCookieJar(std::function<QByteArray()> session, QObject *parent)
        : QNetworkCookieJar(parent), session_(std::move(session))
    {
    }

    QList<QNetworkCookie> cookiesForUrl(const QUrl &url) const override
    {
        auto cookies = QNetworkCookieJar::cookiesForUrl(url);
        if (isOrigin(url, api)) {
            const auto bytes = session_();
            if (!bytes.isEmpty()) {
                QNetworkCookie cookie(cookieName, bytes);
                cookie.setSecure(true);
                cookie.setHttpOnly(true);
                cookie.setDomain(u"api.bilibili.com"_s);
                cookie.setPath(u"/"_s);
                cookies.append(cookie);
            }
        }
        return cookies;
    }

    bool setCookiesFromUrl(const QList<QNetworkCookie> &cookies, const QUrl &url) override
    {
        QList<QNetworkCookie> permitted;
        for (const auto &cookie : cookies) {
            if (cookie.name() != cookieName && cookie.name() != csrfName)
                permitted.append(cookie);
        }
        return QNetworkCookieJar::setCookiesFromUrl(permitted, url);
    }

private:
    std::function<QByteArray()> session_;
};
}

BiliAccount::BiliAccount(QNetworkAccessManager &network, Storage storage, QObject *parent)
    : QObject(parent), network_(network), storage_(storage)
{
    if (storage == Storage::Platform)
        session_ = storedCookie(csrf_);
    stored_ = signedIn();
    status_ = stored_ ? QStringLiteral("已从钥匙串恢复会话") : QStringLiteral("使用哔哩哔哩 App 扫码登录");
    pollTimer_.setSingleShot(true);
    connect(&pollTimer_, &QTimer::timeout, this, &BiliAccount::poll);
    expiryTimer_.setSingleShot(true);
    connect(&expiryTimer_, &QTimer::timeout, this, &BiliAccount::watchExpiry);
    watchExpiry();
}

bool BiliAccount::signedIn() const
{
    return liveCookie(session_);
}

void BiliAccount::watchExpiry()
{
    if (session_.isSessionCookie())
        return;
    const auto remaining = QDateTime::currentDateTimeUtc().msecsTo(session_.expirationDate());
    if (remaining <= 0)
        expire();
    else
        expiryTimer_.start(int(qMin<qint64>(remaining, 24 * 60 * 60 * 1000)));
}

void BiliAccount::attach(QNetworkAccessManager *manager)
{
    if (!manager || dynamic_cast<AccountCookieJar *>(manager->cookieJar()))
        return;
    const QPointer<BiliAccount> account(this);
    manager->setCookieJar(new AccountCookieJar([account] {
        return account && account->signedIn() ? account->session_.value() : QByteArray();
    }, manager));
}

void BiliAccount::get(const QUrl &url, std::function<void(QNetworkReply *)> done, const QByteArray &cookie)
{
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setTransferTimeout(9000);
    request.setRawHeader("User-Agent", "Mozilla/5.0 (compatible; etherMPV/0.1; Qt)");
    request.setRawHeader("Referer", "https://www.bilibili.com/");
    request.setRawHeader("Accept", "application/json, */*;q=0.8");
    if (!cookie.isEmpty() && isOrigin(url, api))
        request.setRawHeader("Cookie", QByteArray(cookieName) + '=' + cookie);

    auto *reply = network_.get(request);
    pending_ = reply;
    connect(reply, &QNetworkReply::readyRead, this, [reply] {
        if (reply->bytesAvailable() > maxReplyBytes)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, done = std::move(done)] {
        reply->deleteLater();
        if (pending_ == reply) {
            pending_ = nullptr;
            done(reply);
        }
    });
}

void BiliAccount::startLogin()
{
    if (busy_ || signedIn())
        return;
    busy_ = true;
    pollErrors_ = 0;
    status_ = QStringLiteral("正在获取登录二维码…");
    emit changed();

    get(QUrl(u"https://passport.bilibili.com/x/passport-login/web/qrcode/generate?source=main-fe-header"_s), [this](QNetworkReply *reply) {
        if (reply->error() != QNetworkReply::NoError) {
            finish(QStringLiteral("无法连接哔哩哔哩登录服务，请检查网络后重试"));
            return;
        }
        const auto data = dataFrom(reply);
        const auto scanUrl = QUrl(data.value(u"url"_s).toString(), QUrl::StrictMode);
        const auto key = data.value(u"qrcode_key"_s).toString();
        if (!BiliUrl::validScanUrl(scanUrl, key)) {
            finish(QStringLiteral("登录服务未返回有效的扫码地址，请重新获取"));
            return;
        }
        qrImage_ = qrFor(scanUrl);
        if (qrImage_.isEmpty()) {
            finish(QStringLiteral("生成二维码失败，请重试"));
            return;
        }
        qrKey_ = key;
        deadline_.restart();
        status_ = QStringLiteral("等待扫码");
        pollTimer_.start(1800);
        emit changed();
    });
}

void BiliAccount::poll()
{
    if (deadline_.elapsed() >= qrLifetimeMs) {
        finish(QStringLiteral("二维码已过期，请重新获取"));
        return;
    }
    QUrl url(u"https://passport.bilibili.com/x/passport-login/web/qrcode/poll"_s);
    QUrlQuery query;
    query.addQueryItem(u"qrcode_key"_s, qrKey_);
    query.addQueryItem(u"source"_s, u"main-fe-header"_s);
    url.setQuery(query);
    get(url, [this](QNetworkReply *reply) {
        const auto data = dataFrom(reply);
        const auto code = data.value(u"code"_s).toInt(-1);
        if (reply->error() != QNetworkReply::NoError || code == -1) {
            if (++pollErrors_ <= 3) {
                status_ = QStringLiteral("登录服务暂时无法连接，正在重试…");
                pollTimer_.start(2200);
                emit changed();
            } else {
                finish(QStringLiteral("登录服务暂时无法连接，请重试"));
            }
            return;
        }
        pollErrors_ = 0;
        if (code == 86101 || code == 86090) {
            status_ = code == 86101 ? QStringLiteral("等待扫码") : QStringLiteral("请在哔哩哔哩 App 内确认登录");
            pollTimer_.start(1800);
            emit changed();
            return;
        }
        if (code != 0) {
            finish(code == 86038 ? QStringLiteral("二维码已过期，请重新获取") : QStringLiteral("未能完成扫码登录，请重试"));
            return;
        }
        const auto candidate = credentialsFrom(reply);
        if (!candidate.session.name().isEmpty()) {
            verify(candidate.session, candidate.csrf);
        } else {
            const auto callback = QUrl(data.value(u"url"_s).toString(), QUrl::StrictMode);
            if (isExchangeUrl(callback))
                exchange(callback, 2);
            else
                finish(QStringLiteral("登录服务没有返回可验证的会话，请重试"));
        }
    });
}

void BiliAccount::exchange(const QUrl &url, int redirects)
{
    qrImage_ = QUrl();
    status_ = QStringLiteral("正在确认登录…");
    emit changed();
    get(url, [this, redirects](QNetworkReply *reply) {
        const auto candidate = credentialsFrom(reply);
        if (reply->error() == QNetworkReply::NoError && !candidate.session.name().isEmpty()) {
            verify(candidate.session, candidate.csrf);
            return;
        }
        const auto location = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        const auto destination = reply->url().resolved(location);
        if (redirects > 0 && !location.isEmpty() && isExchangeUrl(destination))
            exchange(destination, redirects - 1);
        else
            finish(QStringLiteral("哔哩哔哩没有颁发可用会话，请重新扫码"));
    });
}

void BiliAccount::refreshProfile()
{
    if (!busy_ && signedIn()) {
        busy_ = true;
        verify(session_, csrf_);
    }
}

void BiliAccount::verify(const QNetworkCookie &candidate, const QNetworkCookie &csrf)
{
    const bool refreshing = signedIn();
    qrImage_ = QUrl();
    status_ = refreshing ? QStringLiteral("正在刷新账号信息…") : QStringLiteral("正在验证会话…");
    emit changed();
    get(QUrl(u"https://api.bilibili.com/x/web-interface/nav"_s), [this, candidate, csrf, refreshing](QNetworkReply *reply) {
        const auto result = QJsonDocument::fromJson(reply->readAll()).object();
        const auto code = result.value(u"code"_s).toInt(-1);
        const auto data = result.value(u"data"_s).toObject();
        const auto id = data.value(u"mid"_s).toInteger();
        const bool ok = reply->error() == QNetworkReply::NoError;
        const auto loggedIn = data.value(u"isLogin"_s);
        if (refreshing && ok && (code == -101 || (code == 0 && loggedIn.isBool() && !loggedIn.toBool()))) {
            expire();
            return;
        }
        if (!ok || code != 0 || !loggedIn.toBool() || id <= 0 || !liveCookie(candidate)) {
            finish(refreshing ? QStringLiteral("账号信息暂时无法获取，请重试")
                              : QStringLiteral("登录会话验证失败，请重新扫码"));
            return;
        }
        const auto uid = QString::number(id);
        const bool changedUser = !refreshing || uid != userId_;
        if (!refreshing) {
            session_ = candidate;
            csrf_ = csrf;
            stored_ = storage_ == Storage::Platform && storeCookie(session_, csrf_);
            watchExpiry();
        }
        userId_ = uid;
        displayName_ = data.value(u"uname"_s).toString().trimmed().left(80);
        avatar_ = BiliUrl::image(data.value(u"face"_s).toString());
        finish(stored_ ? QStringLiteral("已登录哔哩哔哩 · 会话保存在钥匙串")
                       : QStringLiteral("已登录哔哩哔哩 · 仅在本次运行中有效"));
        if (changedUser)
            emit sessionChanged();
    }, candidate.value());
}

QNetworkReply *BiliAccount::addToWatchLater(const QString &aid)
{
    static const QRegularExpression validAid(u"\\A[1-9][0-9]{0,18}\\z"_s);
    if (!signedIn() || !liveCsrf(csrf_) || !validAid.match(aid).hasMatch() || aid.toLongLong() <= 0)
        return nullptr;

    // Keep the write token out of QML, the general cookie jar, URLs and redirects.
    QNetworkRequest request(QUrl(u"https://api.bilibili.com/x/v2/history/toview/add"_s));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setTransferTimeout(12000);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    request.setRawHeader("User-Agent", "Mozilla/5.0 (compatible; etherMPV/0.1; Qt)");
    request.setRawHeader("Origin", "https://www.bilibili.com");
    request.setRawHeader("Referer", "https://www.bilibili.com/");
    request.setRawHeader("Cookie", "SESSDATA=" + session_.value() + "; bili_jct=" + csrf_.value());
    return network_.post(request, "aid=" + aid.toLatin1() + "&csrf=" + csrf_.value());
}

void BiliAccount::clearPending()
{
    pollTimer_.stop();
    if (pending_) {
        auto *reply = pending_;
        pending_ = nullptr;
        reply->abort();
    }
    qrKey_.clear();
    qrImage_ = QUrl();
    busy_ = false;
}

void BiliAccount::finish(const QString &status)
{
    clearPending();
    status_ = status;
    emit changed();
}

void BiliAccount::cancelLogin()
{
    if (busy_ && !signedIn())
        finish(QStringLiteral("已取消扫码登录"));
}

void BiliAccount::logout()
{
    clearSession(QStringLiteral("已退出播放器内的哔哩哔哩会话"));
}

void BiliAccount::expire()
{
    clearSession(QStringLiteral("登录已过期，请重新扫码"));
}

void BiliAccount::clearSession(const QString &status)
{
    expiryTimer_.stop();
    session_ = QNetworkCookie();
    csrf_ = QNetworkCookie();
    stored_ = false;
    userId_.clear();
    displayName_.clear();
    avatar_ = QUrl();
    const bool removed = storage_ == Storage::Memory || forgetCookie();
    finish(removed ? status : QStringLiteral("已退出，会话在钥匙串中无法删除"));
    emit sessionChanged();
}
