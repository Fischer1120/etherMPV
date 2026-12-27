#include "render/PerformanceMonitor.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QtTest>
#include <clocale>
#include <memory>
#include <mpv/client.h>

namespace {
QVariant pass(const QString &name, qint64 ns, int count = 1)
{
    return QVariantMap{{"desc", name}, {"last", ns}, {"count", count}, {"peak", ns * 2}};
}

QVariantMap playback()
{
    return {
        {"video-params", QVariantMap{{"w", 1920}, {"h", 1080}, {"pixelformat", "nv12"},
                                    {"gamma", "bt.1886"}, {"primaries", "bt.709"}}},
        {"video-target-params", QVariantMap{{"gamma", "pq"}, {"primaries", "bt.2020"}}},
        {"osd-dimensions", QVariantMap{{"w", 1600}, {"h", 720}, {"ml", 160}, {"mr", 160},
                                      {"mb", 0}, {"mt", 0}}},
        {"video-format", "h264"}, {"hwdec-current", "d3d11va-copy"},
        {"container-fps", 25.0}, {"estimated-vf-fps", 24.8}, {"speed", 1.0},
        {"display-fps", 165.0}, {"estimated-display-fps", 162.0}, {"avsync", -0.025},
        {"video-sync", "display-resample"}, {"display-sync-active", true},
        {"frame-drop-count", 6}, {"decoder-frame-drop-count", 2},
        {"vo-delayed-frame-count", 1}, {"mistimed-frame-count", 0},
        {"time-pos", 41.0}, {"core-idle", false}, {"playlist-pos", 0},
        {"vo-passes", QVariantMap{
            {"fresh", QVariantList{pass("upload", 2000000), pass("deband", 1000000),
                                   pass("user shader", 1500000), pass("scale x", 500000),
                                   pass("scale y", 500000), pass("color mapping", 500000)}},
            {"redraw", QVariantList{pass("redraw", 60000000)}}
        }}
    };
}

class PanelData : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap snapshot MEMBER snapshot NOTIFY changed)
    Q_PROPERTY(bool active MEMBER active NOTIFY changed)
public:
    bool active = false;
    QVariantMap snapshot;
signals:
    void changed();
};
}

class PerformanceTest : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        std::setlocale(LC_NUMERIC, "C");
        QQuickStyle::setStyle("Basic");
    }

    void missingData()
    {
        PerformanceMetrics metrics;
        auto sample = metrics.sample({});
        for (auto key : {"totalMs", "budgetMs", "peakMs", "missedPct", "renderPct",
                         "interpolationPct", "videoLive", "screenLive", "dropDelta", "avMs"})
            QVERIFY2(!sample.contains(key), key);
        auto raw = playback();
        raw["vo-passes"] = QVariantMap{{"fresh", QVariantList{pass("deband", 0, 0), pass("bad", -1)}}};
        raw["estimated-display-fps"] = 0.0;
        raw["estimated-vf-fps"] = qQNaN();
        raw["avsync"] = qInf();
        raw["container-fps"] = 0;
        raw["display-sync-active"] = false;
        sample = metrics.sample(raw);
        for (auto key : {"totalMs", "budgetMs", "peakMs", "missedPct", "renderPct", "delayed",
                         "mistimed", "avMs", "videoLive", "screenLive"})
            QVERIFY2(!sample.contains(key), key);
    }

    void measurements()
    {
        PerformanceMetrics metrics;
        auto raw = playback();
        auto sample = metrics.sample(raw);
        QCOMPARE(sample["input"].toString(), "1920×1080 · 25 · h264");
        QCOMPARE(sample["decode"].toString(), "d3d11va-copy · nv12");
        QCOMPARE(sample["picture"].toString(), "1280×720 (窗口 1600×720)");
        QCOMPARE(sample["color"].toString(), "SDR bt.709 → HDR bt.2020");
        QCOMPARE(sample["videoNominal"].toDouble(), 25.0);
        QCOMPARE(sample["videoLive"].toDouble(), 24.8);
        QCOMPARE(sample["screenNominal"].toDouble(), 165.0);
        QCOMPARE(sample["screenLive"].toDouble(), 162.0);
        QCOMPARE(sample["missedPct"].toDouble(), 100.0 * 3 / 165);
        QCOMPARE(sample["avMs"].toDouble(), -25.0);
        QCOMPARE(sample["totalMs"].toDouble(), 6.0);
        QCOMPARE(sample["budgetMs"].toDouble(), 40.0);
        QCOMPARE(sample["peakMs"].toDouble(), 6.0);
        QCOMPARE(sample["renderPct"].toDouble(), 15.0);
        QCOMPARE(sample["groups"].toMap()["scale"].toMap()["ms"].toDouble(), 1.0);
        QCOMPARE(sample["groups"].toMap()["scale"].toMap()["passes"].toList().size(), 2);
        QVERIFY(!sample.contains("interpolationPct"));
        QVERIFY(!sample.contains("dropDelta"));

        raw["time-pos"] = 42.0;
        raw["frame-drop-count"] = 7;
        raw["decoder-frame-drop-count"] = 3;
        raw["interpolation"] = true;
        raw["vo-passes"] = QVariantMap{{"fresh", QVariantList{pass("frame mixing", 1000000)}}};
        sample = metrics.sample(raw);
        QCOMPARE(sample["dropDelta"].toInt(), 2);
        QCOMPARE(sample["peakMs"].toDouble(), 6.0);
        QCOMPARE(sample["totalMs"].toDouble(), 1.0);
        QCOMPARE(sample["interpolationPct"].toDouble(), 2.5);
        QCOMPARE(sample["videoHistory"].toList().size(), 2);
    }

    void combinedGpuNextPasses()
    {
        auto raw = playback();
        raw["vo-passes"] = QVariantMap{{"fresh", QVariantList{
            pass("map frame (hwdec)", 100000),
            pass("ortho (vert) upscaling (lanczos)", 200000),
            pass("ortho (horiz) downscaling (hermite), color encoding, dithering (8 bits)", 300000)
        }}};
        const auto sample = PerformanceMetrics().sample(raw);
        const auto groups = sample.value("groups").toMap();
        QCOMPARE(groups.value("input").toMap().value("ms").toDouble(), 0.1);
        QCOMPARE(groups.value("scale").toMap().value("ms").toDouble(), 0.5);
        QVERIFY(!groups.contains("color")); // Fused work contributes to the total only once.
        QCOMPARE(sample.value("totalMs").toDouble(), 0.6);
    }

    void discontinuities()
    {
        PerformanceMetrics metrics;
        auto raw = playback();
        metrics.sample(raw);
        for (int i = 1; i <= 90; ++i) {
            raw["time-pos"] = 41 + i;
            metrics.sample(raw);
        }
        auto sample = metrics.sample(raw);
        QVERIFY(sample["videoHistory"].toList().size() <= 60);
        raw["core-idle"] = true;
        sample = metrics.sample(raw);
        for (auto key : {"videoLive", "dropDelta", "renderPct", "missedPct"})
            QVERIFY2(!sample.contains(key), key);
        raw["core-idle"] = false;
        raw["time-pos"] = 2;
        raw["frame-drop-count"] = 0;
        raw["speed"] = 2;
        sample = metrics.sample(raw);
        QVERIFY(!sample.contains("dropDelta"));
        QCOMPARE(sample["budgetMs"].toDouble(), 20.0);
        QCOMPARE(sample["videoHistory"].toList().size(), 1);
        raw["time-pos"] = 100;
        raw["frame-drop-count"] = 7;
        QVERIFY(!metrics.sample(raw).contains("dropDelta"));
        raw["playlist/0/id"] = 2045;
        raw["time-pos"] = 101;
        QVERIFY(!metrics.sample(raw).contains("dropDelta"));
        raw["playlist/0/id"] = 2046;
        raw["time-pos"] = 102;
        QVERIFY(!metrics.sample(raw).contains("dropDelta"));
    }

    void sampler()
    {
        std::unique_ptr<mpv_handle, decltype(&mpv_terminate_destroy)> mpv(mpv_create(), mpv_terminate_destroy);
        QVERIFY(mpv);
        mpv_set_option_string(mpv.get(), "config", "no");
        mpv_set_option_string(mpv.get(), "load-scripts", "no");
        mpv_set_option_string(mpv.get(), "idle", "yes");
        QVERIFY(mpv_initialize(mpv.get()) >= 0);
        PerformanceMonitor monitor(mpv.get());
        QVERIFY(!monitor.active());
        QVERIFY(monitor.snapshot().isEmpty());
        QSignalSpy samples(&monitor, &PerformanceMonitor::snapshotChanged);
        monitor.setActive(true);
        QTRY_VERIFY_WITH_TIMEOUT(!samples.isEmpty(), 5000);
        QVERIFY(!monitor.snapshot().contains("videoLive"));
        monitor.setActive(false);
        QVERIFY(monitor.snapshot().isEmpty());
        const auto before = samples.size();
        QTest::qWait(1100);
        QCOMPARE(samples.size(), before);
        monitor.setActive(true);
        monitor.setActive(false);
        monitor.setActive(true);
        QTRY_VERIFY_WITH_TIMEOUT(!monitor.snapshot().isEmpty(), 5000);
    }

    void liveVideo()
    {
        // A tiny Y4M stream exercises mpv's native map, flag and numeric types
        // without a graphics device, external network or decoder dependencies.
        QTemporaryDir dir("performance-test-XXXXXX");
        QVERIFY(dir.isValid());
        QFile video(dir.filePath("test.y4m"));
        QVERIFY(video.open(QIODevice::WriteOnly));
        video.write("YUV4MPEG2 W64 H48 F25:1 Ip A1:1 C420jpeg\n");
        for (int i = 0; i < 250; ++i) {
            video.write("FRAME\n");
            video.write(QByteArray(64 * 48 * 3 / 2, char(128)));
        }
        video.close();
        std::unique_ptr<mpv_handle, decltype(&mpv_terminate_destroy)> mpv(mpv_create(), mpv_terminate_destroy);
        QVERIFY(mpv);
        mpv_set_option_string(mpv.get(), "config", "no");
        mpv_set_option_string(mpv.get(), "load-scripts", "no");
        mpv_set_option_string(mpv.get(), "vo", "null");
        mpv_set_option_string(mpv.get(), "ao", "null");
        QVERIFY(mpv_initialize(mpv.get()) >= 0);
        const QByteArray path = QFileInfo(video).absoluteFilePath().toUtf8();
        const char *args[] = {"loadfile", path.constData(), nullptr};
        QVERIFY(mpv_command(mpv.get(), args) >= 0);
        PerformanceMonitor monitor(mpv.get());
        monitor.setActive(true);
        QTRY_VERIFY_WITH_TIMEOUT(monitor.snapshot().contains("videoLive"), 5000);
        const auto sample = monitor.snapshot();
        qDebug() << sample;
        QVERIFY(sample["input"].toString().startsWith("64×48 · 25"));
        QCOMPARE(sample["videoNominal"].toDouble(), 25.0);
        QCOMPARE(sample["budgetMs"].toDouble(), 40.0);
        QVERIFY(!sample.contains("avMs"));
        QVERIFY(!sample.contains("totalMs"));
        QTRY_VERIFY_WITH_TIMEOUT(monitor.snapshot().contains("cpuPct"), 4000);
        const double cpu = monitor.snapshot()["cpuPct"].toDouble();
        QVERIFY(cpu >= 0 && cpu <= 100);
        QVERIFY(mpv_set_property_string(mpv.get(), "pause", "yes") >= 0);
        QTRY_VERIFY_WITH_TIMEOUT(!monitor.snapshot().contains("videoLive"), 4000);
        QVERIFY(monitor.snapshot().contains("videoNominal"));
    }

    void panel()
    {
        PanelData data;
        QQuickWindow window;
        QQmlEngine engine;
        const auto source = QFINDTESTDATA("../src/render/PerformancePanel.qml");
        QQmlComponent component(&engine, QUrl::fromLocalFile(source));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.createWithInitialProperties({{"monitor", QVariant::fromValue(&data)}}));
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *panel = qobject_cast<QQuickItem *>(object.get());
        QVERIFY(panel);
        panel->setParentItem(window.contentItem());
        panel->setSize({1416, 348});
        window.resize(1416, 348);
        QVERIFY(!data.active);
        window.show();
        QTRY_VERIFY(data.active);
        QCOMPARE(panel->property("columns").toInt(), 4);
        auto *summary = panel->findChild<QQuickItem *>("performanceSummary");
        QVERIFY(summary);
        QTRY_COMPARE(summary->property("text").toString(), "暂无数据");
        auto capture = [&](const QString &name) {
            if (!qEnvironmentVariableIsSet("ETHERMPV_TEST_CAPTURE")) return;
            window.resize(panel->width(), panel->height());
            QTest::qWait(200);
            QVERIFY(window.grabWindow().save(QCoreApplication::applicationDirPath() + "/" + name + ".png"));
        };
        capture("perf-empty");
        PerformanceMetrics metrics;
        auto raw = playback();
        raw["cache-speed"] = 1330000;
        raw["demuxer-cache-duration"] = 2.35;
        raw["audio-codec-name"] = "dts";
        raw["audio-params"] = QVariantMap{{"channels", "5.1(side)"}};
        raw["audio-out-params"] = QVariantMap{{"channels", "stereo"}};
        raw["current-ao"] = "wasapi";
        raw["cpuPct"] = 12;
        raw["gpuPct"] = 32;
        for (int i = 0; i < 25; i++) {
            raw["time-pos"] = 16 + i;
            raw["estimated-vf-fps"] = 24.9 + 0.3 * std::sin(i);
            raw["estimated-display-fps"] = 162 - 1.75 * std::sin(i * 0.5);
            metrics.sample(raw);
        }
        raw["time-pos"] = 41;
        data.snapshot = metrics.sample(raw);
        emit data.changed();
        QTRY_COMPARE(summary->property("text").toString(), "运行正常");
        capture("perf-wide");
        auto *scale = panel->findChild<QQuickItem *>("performanceScale");
        QVERIFY(scale);
        QTRY_VERIFY(scale->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(scale, "click"));
        QTRY_VERIFY(scale->property("checked").toBool());
        capture("perf-expanded");
        raw["time-pos"] = 42;
        raw["frame-drop-count"] = 12;
        data.snapshot = metrics.sample(raw);
        emit data.changed();
        QVERIFY(scale->property("checked").toBool());
        QTRY_VERIFY(summary->property("text").toString().contains("丢帧"));
        QVERIFY(QMetaObject::invokeMethod(scale, "click"));
        QTRY_VERIFY(!scale->property("checked").toBool());
        panel->setWidth(780);
        panel->setHeight(700);
        QCOMPARE(panel->property("columns").toInt(), 2);
        capture("perf-medium");
        panel->setWidth(344);
        panel->setHeight(1360);
        QCOMPARE(panel->property("columns").toInt(), 1);
        capture("perf-narrow");
        window.showMinimized();
        QTRY_VERIFY(!data.active);
        window.showNormal();
        QTRY_VERIFY(data.active);
        window.hide();
        QTRY_VERIFY(!data.active);
    }
};

QTEST_MAIN(PerformanceTest)
#include "performance_test.moc"
