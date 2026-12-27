#pragma once

#include <QObject>
#include <QStringList>
#include <QUrl>

class PlaybackHistory final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QStringList localFiles READ localFiles NOTIFY changed)
    Q_PROPERTY(QStringList links READ links NOTIFY changed)

public:
    struct Subtitle {
        int id = -1; // -1 means auto, 0 means explicitly disabled
        QString file;
    };

    explicit PlaybackHistory(bool enabled = true);
    QStringList localFiles() const { return files; }
    QStringList links() const { return pages; }
    void record(const QString &source, const QString &title = {});
    Subtitle subtitle(const QString &source) const;
    void rememberSubtitle(const QString &source, int id, const QString &file);
    double position(const QString &file) const;
    void savePosition(const QString &file, double seconds);

    Q_INVOKABLE QString displayName(const QString &source) const;
    Q_INVOKABLE QString normalize(const QString &source) const;
    Q_INVOKABLE QUrl localUrl(const QString &source) const;
    Q_INVOKABLE void scanFolder(const QString &source);
    Q_INVOKABLE void cancelScan() { ++scanId; }
    Q_INVOKABLE QUrl danmakuFile(const QString &source) const;
    Q_INVOKABLE void rememberDanmaku(const QString &source, const QUrl &url);
    Q_INVOKABLE void clearRecent(bool local);

signals:
    void changed();
    void folderReady(const QString &source, const QStringList &siblings);

private:
    QString identity(const QString &source) const;
    const bool enabled;
    quint64 scanId = 0;
    QStringList files, pages;
};
