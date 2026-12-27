#pragma once

#include <QObject>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
#include <QVariantMap>
#include <memory>

class QWindow;
struct mpv_handle;

// One rolling window per monitor session. Inputs are native mpv properties
// plus optional process counters. Missing measurements remain absent.
class PerformanceMetrics
{
public:
    QVariantMap sample(const QVariantMap &properties);
private:
    QVariantList videos, screens;
    QList<double> totals;
    QVariant playlist;
    double position = -1, speed = 0;
    qint64 dropped = -1, decoderDropped = -1;
};

class PerformanceMonitor final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY snapshotChanged)
public:
    explicit PerformanceMonitor(mpv_handle *handle, QObject *parent = nullptr);
    ~PerformanceMonitor() override;
    void setWindow(QWindow *window);
    bool active() const { return timer.isActive(); }
    void setActive(bool enabled);
    QVariantMap snapshot() const { return current; }

signals:
    void activeChanged();
    void snapshotChanged();

private:
    void request();
    struct Sampler;
    mpv_handle *core;
    QPointer<QWindow> window;
    QTimer timer;
    QThreadPool pool;
    std::shared_ptr<Sampler> sampler;
    QVariantMap current;
};
