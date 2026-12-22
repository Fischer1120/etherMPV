#include "BiliLibrary.h"
#include "BiliAccount.h"
#include "BiliUrl.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QSet>
#include <QUrlQuery>

#include <utility>

using namespace Qt::StringLiterals;

namespace {
constexpr int maxReplyBytes = 2 * 1024 * 1024;

QVariantList videoList(const QJsonArray &items, bool favorites)
{
    static const QRegularExpression bvPattern(u"\\ABV[A-Za-z0-9]{10}\\z"_s);
    QVariantList videos;
    QSet<QString> seen;
    for (const auto &value : items) {
        const auto item = value.toObject();
        if (favorites) {
            // Favorites can also contain audio, deleted entries and other resources.
            if (item.value("type").toInt() != 2 || (item.value("attr").toInt() & 1))
                continue;
        } else if (item.value("goto").toString() != u"av" || item.value("business_info").isObject()) {
            continue;
        }
        const auto title = item.value("title").toString().trimmed().left(300);
        auto id = item.value("bvid").toString();
        if (id.isEmpty() && favorites)
            id = item.value("bv_id").toString();
        if (id.isEmpty() && item.value("id").toInteger() > 0)
            id = u"av"_s + QString::number(item.value("id").toInteger());
        else if (!bvPattern.match(id).hasMatch())
            continue;
        if (title.isEmpty() || seen.contains(id))
            continue;
        seen.insert(id);
        const auto owner = item.value(favorites ? "upper" : "owner").toObject();
        const auto cover = BiliUrl::image(item.value(favorites ? "cover" : "pic").toString());
        // Never send a server-provided navigation/deep link to the player.
        videos.append(QVariantMap{
            {u"title"_s, title}, {u"author"_s, owner.value("name").toString().left(80)},
            {u"cover"_s, cover}, {u"duration"_s, qMax(0, item.value("duration").toInt())},
            {u"url"_s, u"https://www.bilibili.com/video/"_s + id}
        });
    }
    return videos;
}
}

BiliLibrary::BiliLibrary(BiliAccount &account, QNetworkAccessManager &network, QObject *parent)
    : QObject(parent), account_(account), network_(network)
{
    account_.attach(&network_);
    connect(&account_, &BiliAccount::sessionChanged, this, &BiliLibrary::clear);
}

void BiliLibrary::cancel()
{
    if (auto *old = std::exchange(pending_, nullptr))
        old->abort();
}

void BiliLibrary::resetPage()
{
    videos_.clear();
    page_ = 0;
    hasNext_ = false;
}

void BiliLibrary::clear()
{
    cancel();
    resetPage();
    folderIndex_ = -1;
    folders_.clear();
    folderIds_.clear();
    error_.clear();
    emit changed();
}

void BiliLibrary::request(const QUrl &url, std::function<void(const QJsonObject &)> receive)
{
    cancel();
    error_.clear();
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    req.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    req.setTransferTimeout(12000);
    req.setRawHeader("User-Agent", "Mozilla/5.0 (compatible; etherMPV/0.1; Qt)");
    req.setRawHeader("Referer", "https://www.bilibili.com/");
    req.setRawHeader("Accept", "application/json");
    auto *reply = network_.get(req);
    pending_ = reply;
    connect(reply, &QNetworkReply::readyRead, this, [reply] {
        if (reply->bytesAvailable() > maxReplyBytes)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, receive = std::move(receive)] {
        reply->deleteLater();
        if (pending_ != reply)
            return;
        pending_ = nullptr;
        if (reply->error() != QNetworkReply::NoError || reply->bytesAvailable() > maxReplyBytes
            || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
            error_ = QStringLiteral("连接哔哩哔哩失败，请稍后重试");
        } else {
            const auto root = QJsonDocument::fromJson(reply->readAll()).object();
            const auto code = root.value("code").toInt(-1);
            if (code == -101 && account_.signedIn()) {
                account_.expire();
                return;
            }
            const auto data = root.value("data");
            if (code == 0 && (data.isObject() || data.isNull()))
                receive(data.toObject());
            else if (code == -352 || code == -412)
                error_ = QStringLiteral("哔哩哔哩暂时限制了访问，请稍后重试");
            else
                error_ = QStringLiteral("暂时无法获取内容，请重试");
        }
        emit changed();
    });
    emit changed();
}

void BiliLibrary::loadRecommendations()
{
    if (folderIndex_ >= 0)
        clear();
    QUrl url(u"https://api.bilibili.com/x/web-interface/index/top/feed/rcmd"_s);
    const auto batch = QString::number(++batch_);
    url.setQuery(QUrlQuery{{"fresh_type", "3"}, {"ps", "12"}, {"fresh_idx", batch}, {"fresh_idx_1h", batch}});
    request(url, [this](const QJsonObject &data) {
        videos_ = videoList(data.value("item").toArray(), false);
    });
}

void BiliLibrary::loadFolders()
{
    const auto previous = folderIds_.value(folderIndex_);
    clear();
    if (!account_.signedIn() || account_.userId().isEmpty())
        return;
    QUrl url(u"https://api.bilibili.com/x/v3/fav/folder/created/list-all"_s);
    url.setQuery(QUrlQuery{{"up_mid", account_.userId()}});
    request(url, [this, previous](const QJsonObject &data) {
        for (const auto &value : data.value("list").toArray()) {
            const auto folder = value.toObject();
            const auto id = folder.value("id").toInteger();
            const auto title = folder.value("title").toString().trimmed().left(100);
            if (id <= 0 || title.isEmpty())
                continue;
            folderIds_.append(QString::number(id));
            folders_.append(u"%1  (%2)"_s.arg(title).arg(folder.value("media_count").toInt()));
        }
        if (!folders_.isEmpty())
            selectFolder(qMax(0, int(folderIds_.indexOf(previous))));
    });
}

void BiliLibrary::selectFolder(int index)
{
    if (!account_.signedIn() || index < 0 || index >= folderIds_.size())
        return;
    folderIndex_ = index;
    resetPage();
    loadPage(1);
}

void BiliLibrary::loadPage(int page)
{
    if (!account_.signedIn() || folderIndex_ < 0 || page < 1 || qAbs(page - page_) > 1
        || (page > page_ && page_ > 0 && !hasNext_))
        return;
    QUrl url(u"https://api.bilibili.com/x/v3/fav/resource/list"_s);
    url.setQuery(QUrlQuery{{"media_id", folderIds_.at(folderIndex_)}, {"pn", QString::number(page)}, {"ps", "20"}});
    request(url, [this, page](const QJsonObject &data) {
        videos_ = videoList(data.value("medias").toArray(), true);
        page_ = page;
        hasNext_ = data.value("has_more").toBool();
    });
}
