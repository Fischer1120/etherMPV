#pragma once

#include <QHash>
#include <QList>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QWebSocket>

#include <functional>

class QJsonObject;
class QNetworkReply;

class OnlineResolver final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QStringList episodeTitles READ episodeTitles NOTIFY choicesChanged)
    Q_PROPERTY(QStringList qualityTitles READ qualityTitles NOTIFY choicesChanged)
    Q_PROPERTY(int episodeIndex READ episodeIndex NOTIFY choicesChanged)
    Q_PROPERTY(int qualityIndex READ qualityIndex NOTIFY choicesChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)

public:
    explicit OnlineResolver(QObject *parent = nullptr);

    QNetworkAccessManager *networkManager() { return &m_network; }
    QStringList episodeTitles() const;
    QStringList qualityTitles() const;
    int episodeIndex() const { return m_episodeIndex; }
    int qualityIndex() const { return m_qualityIndex; }
    bool busy() const { return m_busy; }
    QString status() const { return m_status; }

    Q_INVOKABLE void resolve(QString url);
    Q_INVOKABLE void fetchComments(QString url);
    Q_INVOKABLE bool supportsUrl(const QString &url) const;
    Q_INVOKABLE void selectEpisode(int index);
    Q_INVOKABLE void selectQuality(int index);
    Q_INVOKABLE void cancel();

signals:
    void streamReady(QString url, QString audio, QString referrer, QString title);
    void xmlReady(QByteArray xml, bool manual);
    void liveComment(QString text);
    void failed(QString message);
    void choicesChanged();
    void stateChanged();

private:
    enum class Site { Unknown, ShortLink, BiliVideo, BiliSeason, BiliLive, Douyu };
    enum class RequestType { Playback, Comments, LiveChat };
    struct Episode {
        QString title;
        QString aid;
        QString bvid;
        QString cid;
        QString epid;
        QUrl url;
    };
    struct Quality {
        QString title;
        QUrl video;
        QUrl audio;
        int liveQuality = -1;
    };
    struct Metadata {
        QList<Episode> episodes;
        int selected = 0;
        QString title;
        QString error;
        bool denied = false;
    };
    using BodyHandler = std::function<void(const QByteArray &, QString)>;
    using JsonHandler = std::function<void(const QJsonObject &, QString)>;
    using MetadataHandler = std::function<void(const Metadata &)>;

    static QUrl normalizedSource(QString input);
    static Site siteFor(const QUrl &url);
    static bool sourceHost(const QUrl &url);
    void get(const QUrl &url, const QUrl &referrer, RequestType type, BodyHandler callback,
             std::function<void(QUrl)> shortLinkResolved = {}, QByteArray form = {});
    void getJson(const QUrl &url, const QUrl &referrer, RequestType type, JsonHandler callback,
                 QByteArray form = {});
    void stopRequests(RequestType type);
    void expandShortLink(QUrl url, RequestType type, std::function<void(QUrl, QString)> callback);
    void getMetadata(QUrl source, RequestType type, MetadataHandler callback);
    void resolveSource(QUrl source);
    void loadEpisode();
    void loadBiliLive(QUrl source, int quality = 10000, bool allowFallback = true);
    void loadDouyu(QUrl source);
    void loadDouyuRate(int rate);
    void resolveWithYtDlp(QUrl source, QString reason);
    void commitStreams(QList<Quality> streams, QString title, QUrl referrer, int selected = 0);
    void loadXml(QUrl url, bool manual);
    void startBiliChat(QString room);
    void pollBiliChat();
    void startDouyuChat(QString room);
    void receiveDouyuData(const QByteArray &data);
    void stopLiveChat();
    void setState(bool busy, QString status);
    void reportError(QString message);

    QNetworkAccessManager m_network;
    QHash<QNetworkReply *, RequestType> m_requests;
    QPointer<QProcess> m_process;
    QTimer m_livePoll;
    QTimer m_reconnectChat;
    bool m_douyuActive = false;
    void openDouyuChat();
    QTimer m_chatHeartbeat;
    QWebSocket m_douyuChat;
    QString m_liveRoom;
    QString m_douyuRoom;
    QString m_douyuTitle;
    QString m_douyuScript;
    QString m_douyuDevice;
    QByteArray m_douyuBuffer;
    QSet<QString> m_seenLive;
    QStringList m_recentLive;
    int m_liveFailures = 0;
    bool m_liveInitialized = false;
    QUrl m_source;
    QUrl m_referrer;
    QList<Episode> m_episodes;
    QList<Quality> m_qualities;
    QString m_title;
    QString m_streamTitle;
    int m_episodeIndex = -1;
    int m_qualityIndex = -1;
    bool m_busy = false;
    QString m_status;
};
