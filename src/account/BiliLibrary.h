#pragma once

#include <QObject>
#include <QUrl>
#include <QVariantList>

#include <functional>

class BiliAccount;
class QJsonObject;
class QNetworkAccessManager;
class QNetworkReply;

class BiliLibrary final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList videos READ videos NOTIFY changed)
    Q_PROPERTY(QStringList folders READ folders NOTIFY changed)
    Q_PROPERTY(int folderIndex READ folderIndex NOTIFY changed)
    Q_PROPERTY(int page READ page NOTIFY changed)
    Q_PROPERTY(bool hasNext READ hasNext NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    BiliLibrary(BiliAccount &account, QNetworkAccessManager &network, QObject *parent = nullptr);

    QVariantList videos() const { return videos_; }
    QStringList folders() const { return folders_; }
    int folderIndex() const { return folderIndex_; }
    int page() const { return page_; }
    bool hasNext() const { return hasNext_; }
    bool busy() const { return pending_ != nullptr; }
    QString error() const { return error_; }

    Q_INVOKABLE void loadRecommendations();
    Q_INVOKABLE void loadFolders();
    Q_INVOKABLE void selectFolder(int index);
    Q_INVOKABLE void loadPage(int page);
    Q_INVOKABLE void clear();

signals:
    void changed();

private:
    void cancel();
    void request(const QUrl &url, std::function<void(const QJsonObject &)> receive);
    void resetPage();

    BiliAccount &account_;
    QNetworkAccessManager &network_;
    QNetworkReply *pending_ = nullptr;
    QVariantList videos_;
    QStringList folders_;
    QStringList folderIds_;
    QString error_;
    int folderIndex_ = -1;
    int page_ = 0;
    int batch_ = 0;
    bool hasNext_ = false;
};
