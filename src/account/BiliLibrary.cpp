#include "BiliLibrary.h"
#include "BiliAccount.h"
#include "BiliUrl.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QSet>
#include <QUrlQuery>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace {
constexpr int maxReplyBytes = 2 * 1024 * 1024;
constexpr int maxAddReplyBytes = 64 * 1024;
constexpr int pageSize = 20;

enum class ListType { Feed, Favorites, WatchLater };

QVariantList videoList(const QJsonArray &items, ListType type)
{
    const bool favorites = type == ListType::Favorites;
    static const QRegularExpression bvPattern(u"\\ABV[A-Za-z0-9]{10}\\z"_s);
    QVariantList videos;
    QSet<QString> seen;
    for (const auto &value : items) {
        const auto entry = value.toObject();
        const auto item = type == ListType::WatchLater ? entry.value("arc_info").toObject() : entry;
        if (item.isEmpty())
            continue;
        if (favorites) {
            // Favorites can also contain audio, deleted entries and other resources.
            if (item.value("type").toInt() != 2 || (item.value("attr").toInt() & 1))
                continue;
        } else if (type == ListType::WatchLater) {
            if (item.value("state").toInt() < 0)
                continue;
        } else if (item.value("goto").toString() != u"av" || item.value("business_info").isObject()) {
            continue;
        }
        const auto title = item.value("title").toString().trimmed().left(300);
        const auto aid = item.value(type == ListType::WatchLater ? "aid" : "id").toInteger();
        auto id = entry.value("bvid").toString(item.value("bvid").toString());
        if (id.isEmpty() && favorites)
            id = item.value("bv_id").toString();
        QString url;
        auto cover = BiliUrl::image(item.value(favorites ? "cover" : "pic").toString());
        const auto pgc = entry.value("is_pgc");
        if (type == ListType::WatchLater && (pgc.toBool() || pgc.toInt() == 1)) {
            const auto episode = entry.value("bangumi_info").toObject();
            const auto ep = episode.value("ep_id").toInteger();
            if (ep <= 0)
                continue;
            id = u"ep"_s + QString::number(ep);
            url = u"https://www.bilibili.com/bangumi/play/"_s + id;
            if (cover.isEmpty())
                cover = BiliUrl::image(episode.value("cover").toString());
        } else {
            if (id.isEmpty() && aid > 0)
                id = u"av"_s + QString::number(aid);
            else if (!bvPattern.match(id).hasMatch())
                continue;
            url = u"https://www.bilibili.com/video/"_s + id;
        }
        if (title.isEmpty() || seen.contains(id))
            continue;
        seen.insert(id);
        const auto owner = item.value(favorites ? "upper" : "owner").toObject();
        int duration = qMax(0, item.value("duration").toInt());
        if (!duration && type == ListType::WatchLater) {
            qint64 total = 0;
            for (const auto &part : item.value("pages").toArray())
                total += qMax(0, part.toObject().value("duration").toInt());
            duration = int(qMin<qint64>(total, 365 * 86400));
        }
        // Never send a server-provided navigation/deep link to the player.
        videos.append(QVariantMap{
            {u"title"_s, title}, {u"author"_s, owner.value("name").toString().left(80)},
            {u"cover"_s, cover}, {u"duration"_s, duration}, {u"url"_s, url},
            {u"aid"_s, aid > 0 ? QString::number(aid) : QString()}
        });
    }
    return videos;
}
}

BiliLibrary::BiliLibrary(BiliAccount &account, QNetworkAccessManager &network, QObject *parent)
    : QObject(parent), account_(account), network_(network)
{
    account_.attach(&network_);
    connect(&account_, &BiliAccount::sessionChanged, this, [this] {
        // An old account's replies must not populate the next account's cards.
        const auto previous = std::exchange(adding_, {});
        for (auto *reply : previous)
            reply->abort();
        saved_.clear();
        emit watchLaterChanged();
        clear();
    });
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
    watchLater_ = false;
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
    if (folderIndex_ >= 0 || watchLater_)
        clear();
    QUrl url(u"https://api.bilibili.com/x/web-interface/index/top/feed/rcmd"_s);
    const auto batch = QString::number(++batch_);
    url.setQuery(QUrlQuery{{"fresh_type", "3"}, {"ps", "12"}, {"fresh_idx", batch}, {"fresh_idx_1h", batch}});
    request(url, [this](const QJsonObject &data) {
        videos_ = videoList(data.value("item").toArray(), ListType::Feed);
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

void BiliLibrary::loadWatchLater()
{
    clear();
    if (!account_.signedIn())
        return;
    watchLater_ = true;
    loadPage(1);
}

void BiliLibrary::addToWatchLater(const QString &aid)
{
    if (!account_.signedIn() || watchLater_ || folderIndex_ >= 0 || aid.isEmpty()
        || adding_.contains(aid) || saved_.contains(aid))
        return;
    const auto inFeed = std::any_of(videos_.cbegin(), videos_.cend(), [&aid](const QVariant &video) {
        return video.toMap().value(u"aid"_s).toString() == aid;
    });
    if (!inFeed)
        return;
    auto *reply = account_.addToWatchLater(aid);
    if (!reply) {
        emit watchLaterResult(QStringLiteral("缺少添加权限，请退出账号后重新扫码登录"), false);
        return;
    }
    adding_.insert(aid, reply);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > maxAddReplyBytes)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, aid, reply] {
        if (adding_.value(aid) != reply)
            return;
        adding_.remove(aid);
        int code = -1;
        if (reply->error() == QNetworkReply::NoError && reply->bytesAvailable() <= maxAddReplyBytes
            && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
            code = QJsonDocument::fromJson(reply->readAll()).object().value("code").toInt(-1);
        }
        if (code == -101) {
            account_.expire();
            emit watchLaterResult(QStringLiteral("登录已过期，请重新扫码后再添加"), false);
            return;
        }
        if (code == 0)
            saved_.insert(aid);
        emit watchLaterChanged();
        if (code == 0) {
            emit watchLaterResult(QStringLiteral("已加入稍后再看"), true);
            // A user can open the list while the POST is still in flight.
            if (watchLater_ && (page_ == 0 || (page_ == 1 && !busy())))
                loadPage(1);
        } else if (code == -111) {
            emit watchLaterResult(QStringLiteral("验证已失效，请退出账号后重新扫码登录"), false);
        } else if (code == -352 || code == -412) {
            emit watchLaterResult(QStringLiteral("哔哩哔哩暂时限制了访问，请稍后重试"), false);
        } else {
            emit watchLaterResult(QStringLiteral("未能加入稍后再看，请刷新列表或重试"), false);
        }
    });
    emit watchLaterChanged();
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
    if (!account_.signedIn() || (!watchLater_ && folderIndex_ < 0) || page < 1 || qAbs(page - page_) > 1
        || (page > page_ && page_ > 0 && !hasNext_))
        return;
    if (watchLater_) {
        QUrl url(u"https://api.bilibili.com/x/v2/medialist/toview/web"_s);
        url.setQuery(QUrlQuery{{"mobi_app", "web"}, {"use_pn", "true"}, {"desc", "true"},
                               {"pn", QString::number(page)}, {"ps", QString::number(pageSize)}});
        request(url, [this, page](const QJsonObject &data) {
            const auto list = data.value("list");
            if (!list.isArray() && !list.isNull()) {
                error_ = QStringLiteral("暂时无法获取稍后再看，请重试");
                return;
            }
            videos_ = videoList(list.toArray(), ListType::WatchLater);
            page_ = page;
            const auto more = data.value("has_more");
            hasNext_ = more.isDouble() ? more.toInt() > 0
                : more.toBool(qint64(page) * pageSize < data.value("count").toInteger());
            // A complete refresh also reflects removals made on the website.
            // A single page of a larger list cannot invalidate other pages.
            if (page == 1 && !hasNext_)
                saved_.clear();
            for (const auto &entry : videos_) {
                const auto aid = entry.toMap().value(u"aid"_s).toString();
                if (!aid.isEmpty())
                    saved_.insert(aid);
            }
            emit watchLaterChanged();
        });
        return;
    }
    QUrl url(u"https://api.bilibili.com/x/v3/fav/resource/list"_s);
    url.setQuery(QUrlQuery{{"media_id", folderIds_.at(folderIndex_)}, {"pn", QString::number(page)}, {"ps", "20"}});
    request(url, [this, page](const QJsonObject &data) {
        videos_ = videoList(data.value("medias").toArray(), ListType::Favorites);
        page_ = page;
        hasNext_ = data.value("has_more").toBool();
    });
}
