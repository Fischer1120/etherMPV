// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QAbstractListModel>
#include <QColor>
#include <QFont>
#include <QFutureWatcher>
#include <QList>
#include <QPromise>
#include <QStringList>
#include <QUrl>

#include <functional>
#include <optional>

class QXmlStreamReader;

class DanmakuModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(QString errorString READ errorString NOTIFY errorStringChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString defaultFontFamily READ defaultFontFamily CONSTANT)

public:
    enum Role {
        TextRole = Qt::UserRole + 1,
        ColorRole,
        PixelSizeRole,
        YRole,
        StartRole,
        StartXRole,
        VelocityRole,
    };

    explicit DanmakuModel(QObject *parent = nullptr);
    ~DanmakuModel() override;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const;
    bool loading() const { return m_load != nullptr; }
    QString errorString() const { return m_error; }
    QString defaultFontFamily() const { return m_defaultFontFamily; }

    Q_INVOKABLE bool load(const QUrl &source);
    Q_INVOKABLE bool loadXml(const QString &xml);
    Q_INVOKABLE void loadAsync(const QUrl &source);
    Q_INVOKABLE void loadXmlAsync(const QByteArray &xml);
    Q_INVOKABLE QString importRules(const QUrl &source);
    Q_INVOKABLE bool exportRules(const QUrl &target, const QString &rules);
    Q_INVOKABLE QVariantList densityBins(qreal duration, int bins, qreal offset) const;
    Q_INVOKABLE bool pushLive(const QString &text);
    Q_INVOKABLE void queueLive(const QString &text);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void setPosition(qreal seconds);
    Q_INVOKABLE void resync();
    Q_INVOKABLE void configure(qreal width, qreal height, qreal fontSize, qreal density, qreal area,
                               const QString &blocked, bool avoidSubtitles,
                               const QString &fontFamily = {}, bool bold = true, qreal scrollSpeed = 1,
                               bool mergeEnabled = false, int mergeMinimum = 2, qreal mergeInterval = 5);

signals:
    void countChanged();
    void errorStringChanged();
    void loadingChanged();
    void loadFinished(const QUrl &source, bool success, const QString &error);
    void densityChanged();

private:
    enum class Mode { Scroll, Bottom, Top, Reverse };

    struct Comment {
        qint64 timeMs;
        QString text;
        Mode mode;
        QRgb color;
        int fontSize;
    };

    struct Displayed {
        QString text;
        QColor color;
        Mode mode;
        int pixelSize;
        qreal width;
        qreal height;
        qreal y;
        qreal start;
        qreal startX;
        qreal velocity;
        qreal end;
    };

    struct Filters {
        QStringList blocked;
        int minimum = 0;
        qint64 intervalMs = 0;
        bool operator==(const Filters &) const = default;
    };

    struct Document {
        QList<Comment> comments;
        QList<Comment> schedule;
        QString error;
    };
    using Job = QPromise<Document>;
    using Reader = std::function<Document(const Job *)>;
    static Document readFile(const QUrl &source, const Job *job);
    static Document readXml(const QString &xml, const Job *job);
    static Document parseXml(QXmlStreamReader &reader, const Job *job);
    static QList<Comment> schedule(const QList<Comment> &comments, const Filters &filters, const Job *job);
    void prepareAsync(const std::optional<QUrl> &source, Reader read);
    void cancelLoad();
    bool install(Document document);
    void refreshSchedule();
    bool applyLive(const QStringList &messages);
    void setError(const QString &message);
    void advance(qreal position, bool notify);
    void expire(qreal position, bool notify);
    void admit(const Comment &comment, bool notify);
    bool needsSeparateRow(const Displayed &previous, const Displayed &next) const;
    qreal availableY(const Displayed &next) const;

    QList<Comment> m_fileComments;
    QList<Comment> m_liveComments;
    QStringList m_pendingLive;
    QList<Comment> m_fileSchedule;
    QList<Comment> m_liveSchedule;
    QFutureWatcher<Document> *m_load = nullptr;
    QFutureWatcher<Document> *m_refresh = nullptr;
    QList<Displayed> m_displayed;
    qsizetype m_nextFile = 0;
    qsizetype m_nextLive = 0;
    QString m_error;
    Filters m_filters;
    QString m_ruleText;
    const QString m_defaultFontFamily;
    QFont m_font;
    qreal m_position = 0;
    qreal m_width = 0;
    qreal m_usableHeight = 0;
    qreal m_fontSize = 24;
    qreal m_density = 0.8;
    qreal m_scrollSpeed = 1;
    qreal m_nextExpiry = 0;
    qreal m_lastAdmission = -1000;
    qint64 m_attemptSecond = -1;
    int m_attempts = 0;
};

void registerDanmakuTypes();
