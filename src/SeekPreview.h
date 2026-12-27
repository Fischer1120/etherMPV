// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QImage>
#include <QQuickPaintedItem>
#include <QTimer>

#include <memory>

class SeekPreview : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(QString referrer READ referrer WRITE setReferrer NOTIFY referrerChanged)
    Q_PROPERTY(double seconds READ seconds WRITE setSeconds NOTIFY secondsChanged)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY hasFrameChanged)

public:
    explicit SeekPreview(QQuickItem *parent = nullptr);
    ~SeekPreview() override;
    void paint(QPainter *painter) override;

    QString source() const { return m_source; }
    QString referrer() const { return m_referrer; }
    double seconds() const { return m_seconds; }
    bool active() const { return m_active; }
    bool hasFrame() const { return !m_frame.isNull(); }
    void setSource(const QString &source);
    void setReferrer(const QString &referrer);
    void setSeconds(double seconds);
    void setActive(bool active);

signals:
    void sourceChanged();
    void referrerChanged();
    void secondsChanged();
    void activeChanged();
    void hasFrameChanged();

private:
    void schedule(bool reset);
    void requestFrame();

    struct Decoder;
    std::unique_ptr<Decoder> m_decoder;
    QTimer m_debounce;
    QImage m_frame;
    QString m_source;
    QString m_referrer;
    double m_seconds = 0;
    bool m_active = false;
};
