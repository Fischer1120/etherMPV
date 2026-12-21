#include "OnlineResolver.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QUrlQuery>
#include <QUuid>
#include <QXmlStreamReader>
#include <QtEndian>

#include <QMap>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace {
class DouyuHash final : public QObject
{
    Q_OBJECT

public:
    Q_INVOKABLE QString md5(const QString &value) const
    {
        if (value.size() > 4096)
            return {};
        return QString::fromLatin1(QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Md5).toHex());
    }
};

QByteArray douyuPlayForm(const QString &script, const QString &room, const QString &device, int rate)
{
    // The site's challenge runs in a fresh engine without Qt extensions, filesystem or network access.
    DouyuHash hash;
    QJSEngine engine;
    QJSEngine::setObjectOwnership(&hash, QJSEngine::CppOwnership);
    engine.globalObject().setProperty("mpvHash", engine.newQObject(&hash));
    const auto environment = engine.evaluate(
        "(function(hash) { return { MD5: function(value) { return hash.md5(String(value)); } }; })(mpvHash)");
    engine.globalObject().setProperty("CryptoJS", environment);
    engine.globalObject().deleteProperty("mpvHash");

    std::mutex timerMutex;
    std::condition_variable deadline;
    bool complete = false;
    std::thread watchdog([&] {
        std::unique_lock lock(timerMutex);
        if (!deadline.wait_for(lock, std::chrono::milliseconds(300), [&] { return complete; }))
            engine.setInterrupted(true);
    });
    const auto joinWatchdog = qScopeGuard([&] {
        {
            std::lock_guard lock(timerMutex);
            complete = true;
        }
        deadline.notify_one();
        watchdog.join();
    });
    const auto timestamp = QString::number(QDateTime::currentSecsSinceEpoch());
    const auto result = engine.evaluate(script, "douyu-web-challenge");
    QJSValue signedParameters;
    if (!result.isError()) {
        auto function = engine.globalObject().property("ub98484234");
        if (function.isCallable())
            signedParameters = function.call({room, device, timestamp});
    }
    if (!signedParameters.isString())
        return {};
    const auto response = signedParameters.toString();
    if (response.size() > 1024)
        return {};

    const QUrlQuery challenge(response);
    const auto sign = challenge.queryItemValue("sign");
    const auto version = challenge.queryItemValue("v");
    static const QRegularExpression signaturePattern(R"(^[0-9a-fA-F]{32}$)");
    static const QRegularExpression versionPattern(R"(^[0-9]{1,30}$)");
    if (!signaturePattern.match(sign).hasMatch() || !versionPattern.match(version).hasMatch()
        || challenge.queryItemValue("did") != device || challenge.queryItemValue("tt") != timestamp)
        return {};
    QUrlQuery form;
    form.addQueryItem("v", version);
    form.addQueryItem("did", device);
    form.addQueryItem("tt", timestamp);
    form.addQueryItem("sign", sign);
    form.addQueryItem("rate", QString::number(rate));
    return form.query(QUrl::FullyEncoded).toUtf8();
}

const QUrl biliHome(QStringLiteral("https://www.bilibili.com/"));
const QUrl biliLiveHome(QStringLiteral("https://live.bilibili.com/"));
const QUrl douyuHome(QStringLiteral("https://www.douyu.com/"));
const QByteArray userAgent("Mozilla/5.0 (compatible; etherMPV/0.1)");
constexpr qsizetype requestLimit = 20 * 1024 * 1024;

bool webUrl(const QUrl &url)
{
    return url.isValid() && (url.scheme() == "https" || url.scheme() == "http")
        && !url.host().isEmpty() && url.userInfo().isEmpty();
}

QString idText(const QJsonValue &value)
{
    if (value.isString())
        return value.toString();
    const qint64 number = value.toInteger(-1);
    return number >= 0 ? QString::number(number) : QString();
}

QUrl apiUrl(const QString &base, std::initializer_list<std::pair<QString, QString>> items)
{
    QUrl url(base);
    QUrlQuery query;
    for (const auto &[key, value] : items) {
        if (!value.isEmpty())
            query.addQueryItem(key, value);
    }
    url.setQuery(query);
    return url;
}

QUrl mediaUrl(const QJsonObject &record)
{
    for (const auto &key : {"baseUrl", "base_url", "url"}) {
        const QUrl url(record.value(key).toString());
        if (webUrl(url))
            return url;
    }
    return {};
}

bool protectedStream(const QJsonObject &record)
{
    for (const auto &key : {"has_drm", "is_drm", "isDrm", "drm_tech_type"}) {
        const auto flag = record.value(key);
        if (flag.toBool() || flag.toInt() > 0 || flag.toString() == "true")
            return true;
    }
    return false;
}

QString resolution(const QJsonObject &record, QString fallback)
{
    const int height = record.value("height").toInt();
    return height > 0 ? QString::number(height) + 'p' : std::move(fallback);
}

QString biliError(const QJsonObject &object)
{
    const QString message = object.value("message").toString(object.value("msg").toString());
    return (message.isEmpty() || message == "0")
        ? QObject::tr("哔哩哔哩未返回可用数据。") : message.left(250);
}

bool accessDenied(const QJsonObject &object)
{
    const int code = object.value("code").toInt();
    return code == -101 || code == -10403 || code == -10500 || code == -404
        || code == -403 || code == -111 || code == -509 || code == 6002003;
}

QByteArray douyuCommand(const QByteArray &command)
{
    QByteArray message(12, '\0');
    const quint32 size = quint32(command.size() + 9);
    qToLittleEndian(size, message.data());
    qToLittleEndian(size, message.data() + 4);
    qToLittleEndian(quint16(689), message.data() + 8);
    message.append(command).append('\0');
    return message;
}

QString executablePath(const QString &name)
{
    QString executable = QStandardPaths::findExecutable(name);
    if (executable.isEmpty()) {
        executable = QStandardPaths::findExecutable(name, {
            QCoreApplication::applicationDirPath(), "/opt/homebrew/bin", "/usr/local/bin"
        });
    }
    return executable;
}
}

OnlineResolver::OnlineResolver(QObject *parent) : QObject(parent)
{
    m_livePoll.setSingleShot(true);
    connect(&m_livePoll, &QTimer::timeout, this, &OnlineResolver::pollBiliChat);
    m_reconnectChat.setSingleShot(true);
    connect(&m_reconnectChat,&QTimer::timeout,this,&OnlineResolver::openDouyuChat);
    m_chatHeartbeat.setInterval(45000);
    connect(&m_chatHeartbeat, &QTimer::timeout, this, [this] {
        m_douyuChat.sendBinaryMessage(douyuCommand("type@=mrkl/"));
    });
    connect(&m_douyuChat, &QWebSocket::connected, this, [this] {
        const QByteArray room = m_liveRoom.toLatin1();
        m_douyuChat.sendBinaryMessage(douyuCommand("type@=loginreq/roomid@=" + room + '/'));
        m_douyuChat.sendBinaryMessage(douyuCommand("type@=joingroup/rid@=" + room + "/gid@=-9999/"));
        m_douyuChat.sendBinaryMessage(douyuCommand("type@=mrkl/"));
        m_liveFailures = 0;
        m_chatHeartbeat.start();
    });
    connect(&m_douyuChat, &QWebSocket::binaryMessageReceived, this, &OnlineResolver::receiveDouyuData);
    auto retry = [this] {
        m_chatHeartbeat.stop();
        if (!m_douyuActive || m_reconnectChat.isActive()) return;
        m_douyuBuffer.clear();
        m_liveFailures = qMin(5, m_liveFailures + 1);
        m_reconnectChat.start(1000 * (1 << m_liveFailures));
    };
    connect(&m_douyuChat, &QWebSocket::disconnected, this, retry);
    connect(&m_douyuChat, &QWebSocket::errorOccurred, this, retry);
    m_douyuChat.setMaxAllowedIncomingMessageSize(512 * 1024);
}

QStringList OnlineResolver::episodeTitles() const
{
    QStringList titles;
    for (const auto &episode : m_episodes)
        titles.append(episode.title);
    return titles;
}

QStringList OnlineResolver::qualityTitles() const
{
    QStringList titles;
    for (const auto &quality : m_qualities)
        titles.append(quality.title);
    return titles;
}

QUrl OnlineResolver::normalizedSource(QString input)
{
    input = input.trimmed();
    static const QRegularExpression video(R"(^(BV[A-Za-z0-9]+|av[0-9]+)$)");
    if (video.match(input).hasMatch())
        return QUrl("https://www.bilibili.com/video/" + input);
    if (!input.contains("://") && input.contains('.'))
        input.prepend("https://");
    QUrl url(input, QUrl::StrictMode);
    url.setFragment({});
    return url;
}

bool OnlineResolver::sourceHost(const QUrl &url)
{
    if (!webUrl(url) || url.port(-1) != -1)
        return false;
    const auto host = url.host();
    return host == "b23.tv" || host == "bili2233.cn" || host == "bilibili.com"
        || host.endsWith(".bilibili.com") || host == "douyu.com" || host == "douyutv.com"
        || host.endsWith(".douyu.com") || host.endsWith(".douyutv.com");
}

OnlineResolver::Site OnlineResolver::siteFor(const QUrl &url)
{
    if (!sourceHost(url))
        return Site::Unknown;
    const auto host = url.host();
    const auto path = url.path();
    static const QRegularExpression video(R"(^/(?:video|s/video|shorts|story)/(?:BV[A-Za-z0-9]+|av[0-9]+)/?$)");
    static const QRegularExpression season(R"(^/bangumi/play/(?:ep|ss)[0-9]+/?$)");
    static const QRegularExpression live(R"(^/(?:blanc/)?[0-9]+/?$)");
    static const QRegularExpression douyu(R"(^/(?:[A-Za-z0-9]+|t/[A-Za-z0-9]+|topic/[A-Za-z0-9_]+)/?$)");
    if (host == "b23.tv" || host == "bili2233.cn")
        return path.size() > 1 ? Site::ShortLink : Site::Unknown;
    if (host == "live.bilibili.com")
        return live.match(path).hasMatch() ? Site::BiliLive : Site::Unknown;
    if (host == "bilibili.com" || host == "www.bilibili.com" || host == "m.bilibili.com") {
        if (video.match(path).hasMatch())
            return Site::BiliVideo;
        if (season.match(path).hasMatch())
            return Site::BiliSeason;
    }
    if (host == "douyu.com" || host == "www.douyu.com" || host == "m.douyu.com"
        || host == "douyutv.com" || host == "www.douyutv.com") {
        static const QSet<QString> nonRoomPaths = {"/directory", "/member", "/download", "/search"};
        if (douyu.match(path).hasMatch() && !nonRoomPaths.contains(path))
            return Site::Douyu;
    }
    return Site::Unknown;
}

bool OnlineResolver::supportsUrl(const QString &url) const
{
    return siteFor(normalizedSource(url)) != Site::Unknown;
}

void OnlineResolver::get(const QUrl &url, const QUrl &referrer, RequestType type, BodyHandler callback,
                         std::function<void(QUrl)> shortLinkResolved, QByteArray form)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, userAgent);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
    request.setMaximumRedirectsAllowed(5);
    request.setTransferTimeout(12000);
    if (!referrer.isEmpty())
        request.setRawHeader("Referer", referrer.toEncoded(QUrl::RemoveUserInfo));
    if (!form.isEmpty()) {
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
        request.setRawHeader("Origin", "https://www.douyu.com");
    }
    auto *reply = form.isEmpty() ? m_network.get(request) : m_network.post(request, form);
    m_requests.insert(reply, type);
    const bool restricted = sourceHost(url);
    connect(reply, &QNetworkReply::redirected, this, [this, reply, restricted, shortLinkResolved](const QUrl &to) {
        const auto target = reply->url().resolved(to);
        if (!webUrl(target) || (restricted && !sourceHost(target))
            || (reply->url().scheme() == "https" && target.scheme() != "https")) {
            reply->abort();
            return;
        }
        const auto redirectedSite = siteFor(target);
        if (shortLinkResolved && redirectedSite != Site::Unknown && redirectedSite != Site::ShortLink) {
            m_requests.remove(reply);
            reply->abort();
            shortLinkResolved(target);
            return;
        }
        emit reply->redirectAllowed();
    });
    connect(reply, &QIODevice::readyRead, this, [reply] {
        if (reply->bytesAvailable() > requestLimit)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, callback = std::move(callback)] {
        reply->deleteLater();
        if (!m_requests.remove(reply))
            return;
        if (reply->bytesAvailable() > requestLimit) {
            callback({}, tr("站点响应过大。"));
        } else if (reply->error() != QNetworkReply::NoError) {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            callback({}, status > 0 ? tr("站点请求失败（HTTP %1）。").arg(status)
                                    : tr("无法连接站点或请求已超时。"));
        } else {
            const auto body = reply->readAll();
            callback(body, {});
        }
    });
}

void OnlineResolver::getJson(const QUrl &url, const QUrl &referrer, RequestType type,
                             JsonHandler callback, QByteArray form)
{
    get(url, referrer, type, [this, callback = std::move(callback)](const QByteArray &body, QString error) {
        if (!error.isEmpty()) {
            callback({}, std::move(error));
            return;
        }
        const auto document = QJsonDocument::fromJson(body);
        if (!document.isObject()) {
            callback({}, tr("站点返回的数据格式有误。"));
            return;
        }
        callback(document.object(), {});
    }, {}, std::move(form));
}

void OnlineResolver::stopRequests(RequestType type)
{
    for (auto *reply : m_requests.keys(type)) {
        m_requests.remove(reply);
        reply->abort();
    }
}

void OnlineResolver::expandShortLink(QUrl url, RequestType type,
                                     std::function<void(QUrl, QString)> callback)
{
    get(url, biliHome, type, [this, callback](const QByteArray &, QString error) {
        callback({}, error.isEmpty() ? tr("短链没有指向支持的媒体页面。") : error);
    }, [callback](QUrl target) { callback(std::move(target), {}); });
}

void OnlineResolver::getMetadata(QUrl source, RequestType type, MetadataHandler callback)
{
    const bool season = siteFor(source) == Site::BiliSeason;
    const auto segments = source.path().split('/', Qt::SkipEmptyParts);
    const QString item = segments.isEmpty() ? QString() : segments.constLast();
    const bool episode = season && item.startsWith("ep");
    const auto endpoint = season
        ? apiUrl("https://api.bilibili.com/pgc/view/web/season",
                 {{episode ? "ep_id" : "season_id", item.mid(2)}})
        : apiUrl("https://api.bilibili.com/x/web-interface/view",
                 {{item.startsWith("BV") ? "bvid" : "aid", item.startsWith("BV") ? item : item.mid(2)}});
    getJson(endpoint, biliHome, type,
            [this, source, callback = std::move(callback), season, episode, item](const QJsonObject &object, QString error) {
        Metadata metadata;
        metadata.denied = accessDenied(object);
        if (!error.isEmpty() || object.value("code").toInt(-1) != 0) {
            metadata.error = error.isEmpty() ? biliError(object) : error;
            callback(metadata);
            return;
        }
        const auto data = object.value(season ? "result" : "data").toObject();
        metadata.title = data.value(season ? "season_title" : "title").toString(data.value("title").toString());
        if (season) {
            auto parts = data.value("episodes").toArray();
            for (const auto &section : data.value("section").toArray()) {
                for (const auto &part : section.toObject().value("episodes").toArray())
                    parts.append(part);
            }
            QSet<QString> ids;
            for (const auto &value : parts) {
                const auto part = value.toObject();
                const auto epid = idText(part.value("id"));
                if (epid.isEmpty() || ids.contains(epid))
                    continue;
                ids.insert(epid);
                const auto baseTitle = part.value("title").toString();
                const auto longTitle = part.value("long_title").toString();
                const auto title = longTitle.isEmpty() ? baseTitle : baseTitle + ' ' + longTitle;
                if (episode && epid == item.mid(2))
                    metadata.selected = int(metadata.episodes.size());
                metadata.episodes.append(Episode{
                    title.isEmpty() ? tr("第 %1 集").arg(metadata.episodes.size() + 1) : title,
                    idText(part.value("aid")), part.value("bvid").toString(),
                    idText(part.value("cid")), epid, QUrl("https://www.bilibili.com/bangumi/play/ep" + epid)
                });
            }
            if (episode && !ids.contains(item.mid(2))) {
                metadata.episodes.clear();
                metadata.error = tr("未找到链接指定的剧集。");
            }
        } else {
            const auto aid = idText(data.value("aid"));
            const auto bvid = data.value("bvid").toString();
            const QUrl canonical = QUrl("https://www.bilibili.com/video/"
                                        + (bvid.isEmpty() ? item : bvid));
            const int requested = qMax(1, QUrlQuery(source).queryItemValue("p").toInt());
            const auto pages = data.value("pages").toArray();
            for (const auto &value : pages) {
                const auto part = value.toObject();
                const auto cid = idText(part.value("cid"));
                if (cid.isEmpty())
                    continue;
                const auto index = part.value("page").toInt(int(metadata.episodes.size()) + 1);
                QUrl url = canonical;
                url.setQuery(QUrlQuery("p=" + QString::number(index)));
                if (index == requested)
                    metadata.selected = int(metadata.episodes.size());
                metadata.episodes.append(Episode{part.value("part").toString(tr("第 %1 P").arg(index)),
                                                  aid, bvid, cid, {}, url});
            }
            if (pages.isEmpty() && !idText(data.value("cid")).isEmpty()) {
                metadata.episodes.append(Episode{metadata.title, aid, bvid, idText(data.value("cid")),
                                                  {}, canonical});
            }
        }
        if (metadata.episodes.isEmpty() && metadata.error.isEmpty())
            metadata.error = tr("站点未提供可用的分集信息。");
        callback(metadata);
    });
}

void OnlineResolver::resolve(QString input)
{
    cancel();
    const auto source = normalizedSource(std::move(input));
    if (siteFor(source) == Site::Unknown) {
        reportError(tr("请输入哔哩哔哩视频、番剧、直播间或斗鱼直播间链接。"));
        return;
    }
    setState(true, tr("正在解析链接…"));
    resolveSource(source);
}

void OnlineResolver::resolveSource(QUrl source)
{
    const auto site = siteFor(source);
    if (site == Site::ShortLink) {
        expandShortLink(source, RequestType::Playback, [this](QUrl expanded, QString error) {
            if (error.isEmpty())
                resolveSource(std::move(expanded));
            else
                reportError(std::move(error));
        });
        return;
    }

    if (source.scheme() == "http")
        source.setScheme("https");
    m_source = source;
    if (site == Site::Douyu) {
        m_source.setHost("www.douyu.com");
        loadDouyu(m_source);
        return;
    }
    if (site == Site::BiliLive) {
        loadBiliLive(m_source);
        return;
    }

    getMetadata(m_source, RequestType::Playback, [this](const Metadata &metadata) {
        if (!metadata.error.isEmpty()) {
            if (metadata.denied)
                reportError(metadata.error);
            else
                resolveWithYtDlp(m_source, metadata.error);
            return;
        }
        m_title = metadata.title;
        m_episodes = metadata.episodes;
        m_episodeIndex = metadata.selected;
        emit choicesChanged();
        loadEpisode();
    });
}

void OnlineResolver::loadEpisode()
{
    const auto episode = m_episodes.at(m_episodeIndex);
    const auto url = episode.epid.isEmpty()
        ? apiUrl("https://api.bilibili.com/x/player/playurl", {
            {"bvid", episode.bvid}, {"avid", episode.bvid.isEmpty() ? episode.aid : QString()},
            {"cid", episode.cid}, {"qn", "80"}, {"fnval", "4048"}, {"fourk", "1"}, {"otype", "json"}
        })
        : apiUrl("https://api.bilibili.com/pgc/player/web/playurl", {
            {"ep_id", episode.epid}, {"cid", episode.cid}, {"qn", "80"},
            {"fnval", "4048"}, {"fourk", "1"}, {"otype", "json"}
        });
    getJson(url, episode.url, RequestType::Playback,
            [this, episode](const QJsonObject &object, QString error) {
        if (!error.isEmpty() || object.value("code").toInt(-1) != 0) {
            if (accessDenied(object))
                reportError(biliError(object));
            else
                resolveWithYtDlp(episode.url, error.isEmpty() ? biliError(object) : error);
            return;
        }
        auto data = object.value("data").toObject();
        if (data.isEmpty())
            data = object.value("result").toObject();
        if (protectedStream(data) || data.value("is_preview").toInt() == 1) {
            reportError(tr("此视频需要站点授权或使用受保护的播放方式。"));
            return;
        }
        const auto videoInfo = data.value("video_info").toObject();
        if (!videoInfo.isEmpty())
            data = videoInfo;
        if (protectedStream(data)) {
            reportError(tr("此视频使用受保护的播放方式。"));
            return;
        }

        QHash<int, QString> qualities;
        for (const auto &value : data.value("support_formats").toArray()) {
            const auto info = value.toObject();
            qualities.insert(info.value("quality").toInt(), info.value("new_description").toString(
                                 info.value("display_desc").toString()));
        }
        auto dash = data.value("dash").toObject();
        QUrl audio;
        int audioBandwidth = -1;
        for (const auto &value : dash.value("audio").toArray()) {
            const auto track = value.toObject();
            const auto candidate = mediaUrl(track);
            const int bandwidth = track.value("bandwidth").toInt();
            if (!protectedStream(track) && !candidate.isEmpty() && bandwidth > audioBandwidth) {
                audio = candidate;
                audioBandwidth = bandwidth;
            }
        }
        QList<Quality> streams;
        QMap<int, QJsonObject> videos;
        for (const auto &value : dash.value("video").toArray()) {
            const auto track = value.toObject();
            if (mediaUrl(track).isEmpty() || protectedStream(track))
                continue;
            const int quality = track.value("id").toInt();
            const auto previous = videos.value(quality);
            const bool avc = track.value("codecid").toInt() == 7;
            const bool previousAvc = previous.value("codecid").toInt() == 7;
            const bool moreBandwidth = track.value("bandwidth").toInt() > previous.value("bandwidth").toInt();
            if (previous.isEmpty() || (avc && !previousAvc) || (avc == previousAvc && moreBandwidth))
                videos.insert(quality, track);
        }
        for (auto i = videos.cend(); i != videos.cbegin();) {
            --i;
            const auto track = i.value();
            auto label = qualities.value(i.key());
            if (label.isEmpty())
                label = resolution(track, tr("清晰度 %1").arg(i.key()));
            streams.append(Quality{label, mediaUrl(track), audio, 0});
        }
        if (streams.isEmpty()) {
            const auto progressive = data.value("durl").toArray();
            if (progressive.size() == 1) {
                const auto track = progressive.first().toObject();
                const auto video = mediaUrl(track);
                if (!video.isEmpty() && !protectedStream(track)) {
                    const auto label = qualities.value(data.value("quality").toInt(), tr("默认清晰度"));
                    streams.append(Quality{label, video, {}, 0});
                }
            }
        }
        if (streams.isEmpty()) {
            resolveWithYtDlp(episode.url, tr("站点没有返回可连续播放的公开视频流。"));
            return;
        }
        QString title = m_title;
        if (m_episodes.size() > 1 && !episode.title.isEmpty())
            title += " · " + episode.title;
        commitStreams(std::move(streams), std::move(title), episode.url);
        if (!episode.cid.isEmpty())
            loadXml(apiUrl("https://api.bilibili.com/x/v1/dm/list.so", {{"oid", episode.cid}}), false);
    });
}

void OnlineResolver::loadBiliLive(QUrl source, int quality, bool allowFallback)
{
    const auto room = source.path().split('/', Qt::SkipEmptyParts).constLast();
    const auto url = apiUrl("https://api.live.bilibili.com/xlive/web-room/v2/index/getRoomPlayInfo", {
        {"room_id", room}, {"protocol", "0,1"}, {"format", "0,1,2"}, {"codec", "0,1"},
        {"qn", QString::number(quality)}, {"platform", "web"}, {"ptype", "8"}
    });
    getJson(url, source, RequestType::Playback,
            [this, source, room, quality, allowFallback](const QJsonObject &object, QString error) {
        if (!error.isEmpty() || object.value("code").toInt(-1) != 0) {
            const QString reason = error.isEmpty() ? biliError(object) : error;
            if (allowFallback && !accessDenied(object))
                resolveWithYtDlp(source, reason);
            else
                reportError(reason);
            return;
        }
        const auto data = object.value("data").toObject();
        if (data.value("live_status").toInt() != 1) {
            reportError(tr("该直播间当前未开播。"));
            return;
        }
        if (data.value("encrypted").toBool() || data.value("is_locked").toBool()
            || data.value("is_hidden").toBool()) {
            reportError(tr("该直播间需要站点授权。"));
            return;
        }
        const auto play = data.value("playurl_info").toObject().value("playurl").toObject();
        QUrl video;
        QJsonObject chosen;
        int bestRank = -1;
        for (const auto &stream : play.value("stream").toArray()) {
            for (const auto &format : stream.toObject().value("format").toArray()) {
                const auto formatObject = format.toObject();
                for (const auto &codec : formatObject.value("codec").toArray()) {
                    const auto track = codec.toObject();
                    if (protectedStream(track) || track.value("base_url").toString().isEmpty())
                        continue;
                    const auto codecName = track.value("codec_name").toString();
                    const auto formatName = formatObject.value("format_name").toString();
                    const int rank = (codecName == "avc" ? 2 : 0) + (formatName == "ts" ? 1 : 0);
                    if (rank <= bestRank)
                        continue;
                    for (const auto &entry : track.value("url_info").toArray()) {
                        const auto origin = entry.toObject();
                        const QUrl candidate(origin.value("host").toString() +
                                             track.value("base_url").toString() + origin.value("extra").toString());
                        if (webUrl(candidate)) {
                            video = candidate;
                            chosen = track;
                            bestRank = rank;
                            break;
                        }
                    }
                }
            }
        }
        if (video.isEmpty()) {
            const auto reason = tr("哔哩哔哩未返回可用的直播流。");
            if (allowFallback)
                resolveWithYtDlp(source, reason);
            else
                reportError(reason);
            return;
        }
        const int current = chosen.value("current_qn").toInt();
        if (!allowFallback && current != quality) {
            emit choicesChanged();
            reportError(tr("该直播间当前未提供所选清晰度。"));
            return;
        }
        QSet<int> accepted;
        accepted.insert(current);
        for (const auto &value : chosen.value("accept_qn").toArray())
            accepted.insert(value.toInt());
        QList<Quality> streams;
        int selected = 0;
        for (const auto &entry : play.value("g_qn_desc").toArray()) {
            const auto entryObject = entry.toObject();
            const int code = entryObject.value("qn").toInt();
            if (!accepted.contains(code) || code <= 0)
                continue;
            if (code == current)
                selected = int(streams.size());
            streams.append(Quality{entryObject.value("desc").toString(tr("清晰度 %1").arg(code)),
                                   code == current ? video : QUrl(), {}, code});
        }
        if (streams.isEmpty() || streams.at(selected).video.isEmpty()) {
            selected = int(streams.size());
            streams.append(Quality{tr("当前清晰度"), video, {}, current});
        }
        const auto canonicalRoom = idText(data.value("room_id"));
        const QString roomId = canonicalRoom.isEmpty() ? room : canonicalRoom;
        commitStreams(std::move(streams), tr("哔哩哔哩直播间 %1").arg(roomId), source, selected);
        if (m_liveRoom != roomId)
            startBiliChat(roomId);
    });
}

void OnlineResolver::loadDouyu(QUrl source)
{
    get(source, douyuHome, RequestType::Playback,
        [this, source](const QByteArray &body, QString error) {
        if (!error.isEmpty()) {
            resolveWithYtDlp(source, error);
            return;
        }
        QString page = QString::fromUtf8(body);
        page.replace("\\\"", "\"");
        static const QRegularExpression room(R"(\broom_id\s*(?:=|"\s*:)\s*([0-9]+))");
        static const QRegularExpression state(R"rx("show_status"\s*:\s*([0-9]+))rx");
        static const QRegularExpression replay(R"rx("videoLoop"\s*:\s*1)rx");
        static const QRegularExpression title(R"rx("room_name"\s*:\s*"([^"]+)")rx");
        const auto foundStatus = state.match(page).captured(1);
        if ((!foundStatus.isEmpty() && foundStatus != "1") || replay.match(page).hasMatch()) {
            reportError(tr("该斗鱼直播间当前未开播。"));
            return;
        }
        m_douyuRoom = room.match(page).captured(1);
        if (m_douyuRoom.isEmpty()) {
            resolveWithYtDlp(source, tr("无法识别斗鱼直播间号码。"));
            return;
        }
        m_douyuTitle = title.match(page).captured(1).trimmed().left(200);
        if (m_douyuTitle.isEmpty())
            m_douyuTitle = tr("斗鱼直播间 %1").arg(m_douyuRoom);
        m_douyuDevice = QUuid::createUuid().toString(QUuid::Id128);
        const auto api = apiUrl("https://www.douyu.com/swf_api/homeH5Enc", {{"rids", m_douyuRoom}});
        getJson(api, source, RequestType::Playback, [this, source](const QJsonObject &object, QString error) {
            m_douyuScript = object.value("data").toObject().value("room" + m_douyuRoom).toString();
            if (!error.isEmpty() || m_douyuScript.isEmpty() || m_douyuScript.size() > 128 * 1024) {
                resolveWithYtDlp(source, error.isEmpty() ? tr("斗鱼未提供网页播放参数。") : error);
                return;
            }
            loadDouyuRate(0);
        });
    });
}

void OnlineResolver::loadDouyuRate(int rate)
{
    auto form = douyuPlayForm(m_douyuScript, m_douyuRoom, m_douyuDevice, rate);
    if (form.isEmpty()) {
        const auto error = tr("无法生成斗鱼网页播放参数。");
        if (m_qualities.isEmpty())
            resolveWithYtDlp(m_source, error);
        else
            reportError(error);
        return;
    }
    const QUrl referrer("https://www.douyu.com/" + m_douyuRoom);
    const QUrl endpoint("https://www.douyu.com/lapi/live/getH5Play/" + m_douyuRoom);
    getJson(endpoint, referrer, RequestType::Playback,
            [this, referrer](const QJsonObject &object, QString error) {
        if (!error.isEmpty()) {
            if (m_qualities.isEmpty())
                resolveWithYtDlp(m_source, error);
            else
                reportError(error);
            return;
        }
        const auto data = object.value("data").toObject();
        if (object.value("error").toInt(-1) != 0 || data.value("isPassPlayer").toBool()
            || data.value("isPassPlayer").toInt() > 0) {
            const auto message = object.value("msg").toString();
            reportError(message.isEmpty() || message == "ok"
                            ? tr("该斗鱼直播间没有返回公开流。") : message.left(250));
            return;
        }
        const auto origin = data.value("rtmp_url").toString();
        const auto path = data.value("rtmp_live").toString();
        const QUrl video = webUrl(QUrl(path)) ? QUrl(path)
            : QUrl(origin + (origin.endsWith('/') || path.startsWith('/') ? "" : "/") + path);
        if (origin.isEmpty() || path.isEmpty() || !webUrl(video)) {
            reportError(tr("斗鱼没有返回可播放的公开流。"));
            return;
        }
        const int current = data.value("rate").toInt();
        QList<Quality> streams;
        int selected = -1;
        for (const auto &value : data.value("multirates").toArray()) {
            const auto entry = value.toObject();
            const int code = entry.value("rate").toInt(-1);
            if (code < 0)
                continue;
            if (code == current)
                selected = int(streams.size());
            streams.append(Quality{entry.value("name").toString(tr("清晰度 %1").arg(code)),
                                   code == current ? video : QUrl(), {}, code});
        }
        if (selected < 0) {
            selected = int(streams.size());
            streams.append(Quality{tr("当前清晰度"), video, {}, current});
        }
        commitStreams(std::move(streams), m_douyuTitle, referrer, selected);
        if (m_liveRoom != m_douyuRoom)
            startDouyuChat(m_douyuRoom);
    }, std::move(form));
}

void OnlineResolver::resolveWithYtDlp(QUrl source, QString reason)
{
    const QString executable = executablePath("yt-dlp");
    if (executable.isEmpty()) {
        if (siteFor(source) == Site::Douyu)
            reportError(tr("未找到 yt-dlp。斗鱼直播需安装 yt-dlp 及其斗鱼提取器所需的 JavaScript 运行环境。"));
        else
            reportError(reason + ' ' + tr("可安装 yt-dlp 作为备用解析器。"));
        return;
    }

    auto *process = new QProcess(this);
    m_process = process;
    auto *timeout = new QTimer(process);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, this, [this, process] {
        if (m_process != process)
            return;
        m_process.clear();
        process->kill();
        reportError(tr("yt-dlp 解析超时。"));
    });
    auto output = std::make_shared<QByteArray>();
    auto errors = std::make_shared<QByteArray>();
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, output] {
        output->append(process->readAllStandardOutput());
        if (output->size() > requestLimit && m_process == process) {
            m_process.clear();
            process->kill();
            reportError(tr("yt-dlp 返回的数据过大。"));
        }
    });
    connect(process, &QProcess::readyReadStandardError, this, [process, errors] {
        errors->append(process->readAllStandardError());
        if (errors->size() > 4096)
            errors->remove(0, errors->size() - 4096);
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        if (m_process == process) {
            m_process.clear();
            reportError(tr("无法启动 yt-dlp。"));
        }
        process->deleteLater();
    });
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, process, source, reason, output, errors](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        if (m_process != process)
            return;
        m_process.clear();
        output->append(process->readAllStandardOutput());
        errors->append(process->readAllStandardError());
        if (code != 0 || status != QProcess::NormalExit || output->size() > requestLimit) {
            if (errors->contains("PhantomJS") || errors->contains("phantomjs"))
                reportError(tr("当前 yt-dlp 的斗鱼提取器需要 PhantomJS，请先安装该运行环境。"));
            else if (errors->contains("DRM"))
                reportError(tr("站点提供的流使用受保护的播放方式。"));
            else
                reportError(tr("yt-dlp 未能获取可用的公开视频流。%1").arg(reason));
            return;
        }

        const auto info = QJsonDocument::fromJson(*output).object();
        const auto sourceSite = siteFor(source);
        if (protectedStream(info) || (sourceSite == Site::Douyu && !info.value("is_live").toBool())) {
            reportError(tr("站点没有提供可播放的公开流。"));
            return;
        }
        const auto entries = info.value("formats").toArray();
        const auto supportedFormat = [](const QJsonObject &format) {
            const auto protocol = format.value("protocol").toString();
            return !protectedStream(format) && !mediaUrl(format).isEmpty()
                && (protocol == "https" || protocol == "http" || protocol == "m3u8_native"
                    || protocol == "m3u8" || protocol.isEmpty());
        };
        QUrl audio;
        for (qsizetype index = entries.size(); index > 0; --index) {
            const auto value = entries.at(index - 1).toObject();
            if (value.value("vcodec").toString() == "none" && supportedFormat(value)) {
                audio = mediaUrl(value);
                break;
            }
        }
        QList<Quality> streams;
        QSet<QString> seenQualities;
        for (qsizetype index = entries.size(); index > 0; --index) {
            const auto value = entries.at(index - 1).toObject();
            if (!supportedFormat(value) || value.value("vcodec").toString() == "none")
                continue;
            auto label = value.value("format_note").toString();
            if (label.isEmpty())
                label = resolution(value, value.value("format").toString(tr("默认清晰度")));
            if (seenQualities.contains(label))
                continue;
            const bool separateAudio = value.value("acodec").toString() == "none";
            if (separateAudio && audio.isEmpty())
                continue;
            seenQualities.insert(label);
            streams.append(Quality{label, mediaUrl(value), separateAudio ? audio : QUrl(), 0});
        }
        if (streams.isEmpty() && supportedFormat(info))
            streams.append(Quality{tr("默认清晰度"), mediaUrl(info), {}, 0});
        if (streams.isEmpty()) {
            reportError(tr("yt-dlp 没有返回兼容的公开流。"));
            return;
        }

        const QUrl referrer(info.value("http_headers").toObject().value("Referer").toString());
        const QUrl safeReferrer = sourceHost(referrer) ? referrer : source;
        const auto title = info.value("title").toString(m_title.isEmpty() ? source.host() : m_title);
        commitStreams(std::move(streams), title, safeReferrer);
        if (m_episodeIndex >= 0) {
            const auto cid = m_episodes.at(m_episodeIndex).cid;
            if (!cid.isEmpty())
                loadXml(apiUrl("https://api.bilibili.com/x/v1/dm/list.so", {{"oid", cid}}), false);
        }
        const auto room = idText(info.value("id")).section('-', 0, 0);
        if (sourceSite == Site::BiliLive && !room.isEmpty())
            startBiliChat(room);
        if (sourceSite == Site::Douyu && !room.isEmpty())
            startDouyuChat(room);
    });
    timeout->start(45000);
    process->start(executable, {"--ignore-config", "--no-cache-dir", "--no-playlist", "--no-warnings",
                                "--no-progress", "--skip-download", "--dump-single-json", "--",
                                source.toString(QUrl::FullyEncoded)});
}

void OnlineResolver::commitStreams(QList<Quality> streams, QString title, QUrl referrer, int selected)
{
    m_qualities = std::move(streams);
    m_streamTitle = std::move(title);
    m_referrer = std::move(referrer);
    m_qualityIndex = selected;
    emit choicesChanged();
    setState(false, {});
    const auto quality = m_qualities.at(m_qualityIndex);
    emit streamReady(quality.video.toString(QUrl::FullyEncoded), quality.audio.toString(QUrl::FullyEncoded),
                     m_referrer.toString(QUrl::FullyEncoded), m_streamTitle);
}

void OnlineResolver::selectEpisode(int index)
{
    if (m_busy || index < 0 || index >= m_episodes.size() || index == m_episodeIndex)
        return;
    stopRequests(RequestType::Comments);
    m_episodeIndex = index;
    m_qualities.clear();
    m_qualityIndex = -1;
    emit choicesChanged();
    setState(true, tr("正在解析分集…"));
    loadEpisode();
}

void OnlineResolver::selectQuality(int index)
{
    if (m_busy || index < 0 || index >= m_qualities.size() || index == m_qualityIndex)
        return;
    const auto quality = m_qualities.at(index);
    if (quality.video.isEmpty() && quality.liveQuality >= 0) {
        setState(true, tr("正在切换直播清晰度…"));
        if (siteFor(m_source) == Site::Douyu)
            loadDouyuRate(quality.liveQuality);
        else
            loadBiliLive(m_source, quality.liveQuality, false);
        return;
    }
    m_qualityIndex = index;
    emit choicesChanged();
    emit streamReady(quality.video.toString(QUrl::FullyEncoded), quality.audio.toString(QUrl::FullyEncoded),
                     m_referrer.toString(QUrl::FullyEncoded), m_streamTitle);
}

void OnlineResolver::fetchComments(QString input)
{
    stopRequests(RequestType::Comments);
    const auto source = normalizedSource(std::move(input));
    const auto site = siteFor(source);
    if (!webUrl(source)) {
        emit failed(tr("请输入弹幕 XML 地址或哔哩哔哩视频链接。"));
        return;
    }
    if (site == Site::ShortLink) {
        expandShortLink(source, RequestType::Comments, [this](QUrl target, QString error) {
            if (error.isEmpty())
                fetchComments(target.toString(QUrl::FullyEncoded));
            else
                emit failed(std::move(error));
        });
        return;
    }
    if (site == Site::BiliVideo || site == Site::BiliSeason) {
        getMetadata(source, RequestType::Comments, [this](const Metadata &metadata) {
            if (!metadata.error.isEmpty()) {
                emit failed(metadata.error);
                return;
            }
            const auto cid = metadata.episodes.at(metadata.selected).cid;
            if (cid.isEmpty()) {
                emit failed(tr("未找到该分集的弹幕标识。"));
                return;
            }
            loadXml(apiUrl("https://api.bilibili.com/x/v1/dm/list.so", {{"oid", cid}}), true);
        });
        return;
    }
    if (site == Site::BiliLive || site == Site::Douyu) {
        emit failed(tr("直播间弹幕无法作为本地视频的时间轴弹幕。"));
        return;
    }
    loadXml(source, true);
}

void OnlineResolver::loadXml(QUrl url, bool manual)
{
    get(url, sourceHost(url) ? biliHome : QUrl(), RequestType::Comments,
        [this, manual](const QByteArray &body, QString error) {
        if (error.isEmpty()) {
            QXmlStreamReader reader(body);
            while (!reader.atEnd() && !reader.isStartElement()) {
                if (reader.readNext() == QXmlStreamReader::DTD) {
                    error = tr("弹幕 XML 包含不支持的文档类型声明。");
                    break;
                }
            }
            if (error.isEmpty() && (!reader.isStartElement() || reader.name() != u"i")) {
                error = tr("该地址没有返回哔哩哔哩弹幕 XML。");
            } else if (error.isEmpty()) {
                while (!reader.atEnd()) {
                    if (reader.readNext() == QXmlStreamReader::DTD) {
                        error = tr("弹幕 XML 包含不支持的文档类型声明。");
                        break;
                    }
                }
                if (reader.hasError())
                    error = tr("无法读取弹幕 XML。");
            }
        }
        if (error.isEmpty())
            emit xmlReady(QString::fromUtf8(body));
        else if (manual)
            emit failed(std::move(error));
    });
}

void OnlineResolver::startBiliChat(QString room)
{
    stopLiveChat();
    m_liveRoom = std::move(room);
    m_livePoll.start(0);
}

void OnlineResolver::pollBiliChat()
{
    if (m_liveRoom.isEmpty())
        return;
    getJson(apiUrl("https://api.live.bilibili.com/xlive/web-room/v1/dM/gethistory", {{"roomid", m_liveRoom}}),
            biliLiveHome, RequestType::LiveChat, [this](const QJsonObject &object, QString error) {
        if (!error.isEmpty() || object.value("code").toInt(-1) != 0) {
            m_liveFailures=qMin(6,m_liveFailures+1);
            if (!m_liveRoom.isEmpty()) m_livePoll.start(m_liveFailures * 5000);
            return;
        }
        m_liveFailures = 0;
        const auto comments = object.value("data").toObject().value("room").toArray();
        for (const auto &value : comments) {
            const auto item = value.toObject();
            const auto text = item.value("text").toString().trimmed().left(300);
            if (text.isEmpty())
                continue;
            const auto key = item.value("timeline").toString() + '|' + idText(item.value("uid"))
                + '|' + item.value("rnd").toString() + '|' + text;
            if (m_seenLive.contains(key))
                continue;
            m_seenLive.insert(key);
            m_recentLive.append(key);
            while (m_recentLive.size() > 500)
                m_seenLive.remove(m_recentLive.takeFirst());
            if (m_liveInitialized)
                emit liveComment(text);
        }
        m_liveInitialized = true;
        m_livePoll.start(2500);
    });
}

void OnlineResolver::startDouyuChat(QString room)
{
    static const QRegularExpression numeric(R"(^[0-9]+$)");
    if (!numeric.match(room).hasMatch())
        return;
    stopLiveChat();
    m_liveRoom = std::move(room);
    m_douyuActive = true;
    openDouyuChat();
}

void OnlineResolver::openDouyuChat()
{
    if (!m_douyuActive || m_liveRoom.isEmpty()) return;
    QNetworkRequest request(QUrl("wss://danmuproxy.douyu.com:8506/"));
    request.setHeader(QNetworkRequest::UserAgentHeader, userAgent);
    m_douyuChat.open(request);
}

void OnlineResolver::receiveDouyuData(const QByteArray &data)
{
    m_douyuBuffer.append(data);
    if (m_douyuBuffer.size() > 512 * 1024) {
        stopLiveChat();
        return;
    }
    while (m_douyuBuffer.size() >= 12) {
        const quint32 length = qFromLittleEndian<quint32>(m_douyuBuffer.constData());
        const quint32 repeated = qFromLittleEndian<quint32>(m_douyuBuffer.constData() + 4);
        if (length < 9 || length > 512 * 1024 || repeated != length) {
            stopLiveChat();
            return;
        }
        const auto frameSize = qsizetype(length) + 4;
        if (m_douyuBuffer.size() < frameSize)
            return;
        const auto frame = m_douyuBuffer.sliced(12, frameSize - 13);
        m_douyuBuffer.remove(0, frameSize);
        if (!frame.startsWith("type@=chatmsg/"))
            continue;
        for (const auto &field : frame.split('/')) {
            if (!field.startsWith("txt@="))
                continue;
            auto text = QString::fromUtf8(field.sliced(5));
            text.replace("@S", "/").replace("@A", "@");
            if (!text.trimmed().isEmpty())
                emit liveComment(text.trimmed().left(300));
            break;
        }
    }
}

void OnlineResolver::stopLiveChat()
{
    m_douyuActive = false;
    m_reconnectChat.stop();
    m_livePoll.stop();
    m_chatHeartbeat.stop();
    stopRequests(RequestType::LiveChat);
    m_douyuChat.abort();
    m_douyuBuffer.clear();
    m_liveRoom.clear();
    m_seenLive.clear();
    m_recentLive.clear();
    m_liveInitialized = false;
    m_liveFailures = 0;
}

void OnlineResolver::cancel()
{
    stopRequests(RequestType::Playback);
    stopRequests(RequestType::Comments);
    stopLiveChat();
    if (m_process) {
        auto *process = m_process.data();
        m_process.clear();
        process->kill();
    }
    m_source.clear();
    m_referrer.clear();
    m_episodes.clear();
    m_qualities.clear();
    m_title.clear();
    m_streamTitle.clear();
    m_douyuRoom.clear();
    m_douyuTitle.clear();
    m_douyuScript.clear();
    m_douyuDevice.clear();
    m_episodeIndex = -1;
    m_qualityIndex = -1;
    emit choicesChanged();
    setState(false, {});
}

void OnlineResolver::setState(bool busy, QString status)
{
    if (m_busy == busy && m_status == status)
        return;
    m_busy = busy;
    m_status = std::move(status);
    emit stateChanged();
}

void OnlineResolver::reportError(QString message)
{
    setState(false, message);
    emit failed(std::move(message));
}

#include "OnlineResolver.moc"
