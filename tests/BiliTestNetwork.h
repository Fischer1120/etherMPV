#pragma once

#include <QHttpHeaders>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QUrlQuery>
#include <cstring>
#include <utility>

// Synthetic requests never leave the test process, even for login and logout.
class TestReply final : public QNetworkReply
{
public:
    TestReply(const QNetworkRequest &request, QByteArray body, QObject *parent,
              QNetworkAccessManager::Operation operation, const QByteArray &csrf, const QByteArray &expires)
        : QNetworkReply(parent), body_(std::move(body))
    {
        setUrl(request.url());
        setRequest(request);
        setOperation(operation);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, 200);
        if (url().path().endsWith("/poll")) {
            QHttpHeaders headers;
            headers.append("Set-Cookie", "SESSDATA=test-session-only-12345; Path=/; Domain=.bilibili.com; Secure; HttpOnly" + expires);
            if (!csrf.isEmpty())
                headers.append("Set-Cookie", "bili_jct=" + csrf + "; Path=/; Domain=.bilibili.com; Secure" + expires);
            setHeaders(headers);
        }
        open(QIODevice::ReadOnly);
        QTimer::singleShot(0, this, [this] {
            if (isFinished())
                return;
            emit readyRead();
            if (isFinished())
                return;
            setFinished(true);
            emit finished();
        });
    }

    void abort() override
    {
        if (isFinished())
            return;
        setError(OperationCanceledError, "Canceled");
        setFinished(true);
        emit finished();
    }

    qint64 bytesAvailable() const override { return QNetworkReply::bytesAvailable() + body_.size(); }

protected:
    qint64 readData(char *out, qint64 max) override
    {
        if (body_.isEmpty())
            return -1;
        const qint64 count = qMin<qint64>(max, body_.size());
        std::memcpy(out, body_.constData(), count);
        body_.remove(0, count);
        return count;
    }

private:
    QByteArray body_;
};

class BiliTestNetwork final : public QNetworkAccessManager
{
public:
    QList<QNetworkRequest> requests;
    QByteArray nextResponse;
    QByteArray csrf = "0123456789abcdef0123456789abcdef";
    QByteArray expires;
    QList<QByteArray> posts;

protected:
    QNetworkReply *createRequest(Operation operation, const QNetworkRequest &req, QIODevice *body) override
    {
        requests.append(req);
        if (operation == PostOperation && body)
            posts.append(body->readAll());
        return new TestReply(req, nextResponse.isEmpty() ? response(req.url()) : std::exchange(nextResponse, {}),
                             this, operation, csrf, expires);
    }

private:
    static QByteArray response(const QUrl &url)
    {
        const auto path = url.path();
        if (path.endsWith("/generate"))
            return R"({"code":0,"data":{"url":"https://account.bilibili.com/h5/account-h5/auth/scan-web?callback=close&qrcode_key=0123456789abcdef","qrcode_key":"0123456789abcdef"}})";
        if (path.endsWith("/poll"))
            return R"({"code":0,"data":{"code":0}})";
        if (path.endsWith("/nav"))
            return R"({"code":0,"data":{"isLogin":true,"mid":12345678901,"uname":"测试账号"}})";
        if (path.endsWith("/rcmd"))
            return R"({"code":0,"data":{"item":[
                {"goto":"av","bvid":"BV1234567890","id":123456789012345,"title":"测试视频","owner":{"name":"作者"},"duration":99,"uri":"file:///test","pic":"file:///test"},
                {"goto":"av","bvid":"BV1234567890","title":"duplicate"},
                {"goto":"av","bvid":"BV1?redirect","title":"invalid"},
                {"goto":"ad","id":1,"title":"ad"},
                {"goto":"live","id":2,"title":"live"},
                {"goto":"av","id":3,"title":"AV ID"}
            ]}})";
        if (path.endsWith("/history/toview/add"))
            return R"({"code":0,"message":"0","data":null})";
        if (path.endsWith("/medialist/toview/web")) {
            if (QUrlQuery(url).queryItemValue("pn") == "2")
                return R"({"code":0,"data":{"list":[{"arc_info":{"aid":99,"title":"第二页视频","state":0}}],"has_more":false}})";
            return R"({"code":0,"data":{"count":21,"has_more":true,"list":[
                {"bvid":"BV1234567890","arc_info":{"aid":123456789012345,"title":"稍后再看的视频","owner":{"name":"作者"},"pages":[{"duration":80},{"duration":19}],"pic":"file:///test","state":0}},
                {"bvid":"BV1234567890","arc_info":{"aid":123456789012345,"title":"重复视频"}},
                {"bvid":"BV0987654321","arc_info":{"title":"已失效","state":-1}},
                {"bvid":"file:///test","arc_info":{"aid":8,"title":"错误的链接"}},
                {"is_pgc":true,"bangumi_info":{"ep_id":42},"arc_info":{"title":"剧集","state":0}}
            ]}})";
        }
        if (path.endsWith("/list-all"))
            return R"({"code":0,"data":{"list":[
                {"id":98765432109,"title":"默认收藏夹","media_count":21},
                {"id":2,"title":"另一个收藏夹","media_count":0}
            ]}})";
        if (path.endsWith("/resource/list")) {
            const QUrlQuery query(url);
            if (query.queryItemValue("media_id") == "2")
                return R"({"code":0,"data":{"medias":null,"has_more":false}})";
            if (query.queryItemValue("pn") == "2")
                return R"({"code":0,"data":{"medias":[{"type":2,"id":42,"title":"第二页"}],"has_more":false}})";
            return R"({"code":0,"data":{"medias":[
                {"type":2,"bv_id":"BV0987654321","title":"收藏的视频","upper":{"name":"作者"},"duration":230},
                {"type":2,"id":123,"title":"deleted","attr":1},
                {"type":12,"id":321,"title":"audio"}
            ],"has_more":true}})";
        }
        return R"({"code":-1})";
    }
};
