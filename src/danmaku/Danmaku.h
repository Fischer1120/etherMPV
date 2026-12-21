// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QAbstractListModel>
#include <QColor>
#include <QFont>
#include <QList>
#include <QStringList>
#include <QUrl>

class QXmlStreamReader;

class DanmakuModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(QString errorString READ errorString NOTIFY errorStringChanged)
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

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const;
    QString errorString() const { return m_error; }
    QString defaultFontFamily() const { return m_defaultFontFamily; }

    Q_INVOKABLE bool load(const QUrl &source);
    Q_INVOKABLE bool loadXml(const QString &xml);
    Q_INVOKABLE bool pushLive(const QString &text);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void setPosition(qreal seconds);
    Q_INVOKABLE void resync();
    Q_INVOKABLE void configure(qreal width, qreal height, qreal fontSize, qreal density, qreal area,
                               const QString &blocked, bool avoidSubtitles,
                               const QString &fontFamily = {}, bool bold = true);

signals:
    void countChanged();
    void errorStringChanged();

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

    bool parseXml(QXmlStreamReader &reader);
    void setError(const QString &message);
    void advance(qreal position, bool notify);
    void expire(qreal position, bool notify);
    void admit(const Comment &comment, bool notify);
    bool needsSeparateRow(const Displayed &previous, const Displayed &next) const;
    qreal availableY(const Displayed &next) const;

    QList<Comment> m_fileComments;
    QList<Comment> m_liveComments;
    QList<Displayed> m_displayed;
    qsizetype m_nextFile = 0;
    qsizetype m_nextLive = 0;
    QString m_error;
    QStringList m_blocked;
    const QString m_defaultFontFamily;
    QFont m_font;
    qreal m_position = 0;
    qreal m_width = 0;
    qreal m_usableHeight = 0;
    qreal m_fontSize = 24;
    qreal m_density = 0.8;
    qreal m_lastAdmission = -1000;
    qint64 m_attemptSecond = -1;
    int m_attempts = 0;
};

void registerDanmakuTypes();
