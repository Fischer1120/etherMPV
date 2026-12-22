#pragma once

#include <QDateTime>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QNetworkCookie>
#include <QObject>
#include <QTimer>
#include <QUrl>

#include <functional>

class QNetworkReply;

class BiliAccount final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QUrl qrImage READ qrImage NOTIFY changed)
    Q_PROPERTY(QString userId READ userId NOTIFY changed)
    Q_PROPERTY(QString displayName READ displayName NOTIFY changed)
    Q_PROPERTY(QUrl avatar READ avatar NOTIFY changed)

public:
    enum class Storage { Platform, Memory };
    BiliAccount(QNetworkAccessManager &network, Storage storage, QObject *parent = nullptr);

    bool signedIn() const;
    bool busy() const { return busy_; }
    QString status() const { return status_; }
    QUrl qrImage() const { return qrImage_; }
    QString userId() const { return userId_; }
    QString displayName() const { return displayName_; }
    QUrl avatar() const { return avatar_; }

    Q_INVOKABLE void startLogin();
    Q_INVOKABLE void cancelLogin();
    Q_INVOKABLE void refreshProfile();
    Q_INVOKABLE void logout();

    void expire();
    void attach(QNetworkAccessManager *manager);
    QNetworkReply *addToWatchLater(const QString &aid);

signals:
    void changed();
    void sessionChanged();

private:
    void get(const QUrl &url, std::function<void(QNetworkReply *)> done, const QByteArray &cookie = {});
    void poll();
    void exchange(const QUrl &url, int redirects);
    void verify(const QNetworkCookie &candidate, const QNetworkCookie &csrf);
    void watchExpiry();
    void clearSession(const QString &status);
    void finish(const QString &status);
    void clearPending();

    QNetworkAccessManager &network_;
    const Storage storage_;
    QTimer pollTimer_;
    QTimer expiryTimer_;
    QElapsedTimer deadline_;
    QNetworkReply *pending_ = nullptr;
    QNetworkCookie session_;
    QNetworkCookie csrf_;
    QString qrKey_;
    QUrl qrImage_;
    QString status_;
    QString userId_;
    QString displayName_;
    QUrl avatar_;
    bool stored_ = false;
    int pollErrors_ = 0;
    bool busy_ = false;
};
