// SPDX-License-Identifier: GPL-3.0-only
#include "danmaku/Danmaku.h"

#include <QAbstractItemModelTester>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QThreadPool>
#include <QtTest>

#include <memory>

class DanmakuTest : public QObject
{
    Q_OBJECT

private slots:
    void importsModesAndDeduplicates();
    void rejectsBadXmlWithoutReplacingComments();
    void replaysAndExpiresComments();
    void keepsFasterCommentsFromCatchingUp();
    void filtersAndReservesSubtitleArea();
    void acceptsLiveText();
    void changesScrollingSpeedOnly();
    void mergesRepeatedCommentsInTimeWindows();
    void roundTripsKeywordFiles();
    void countsDensityAtMediaTime();
    void loadsAsynchronouslyAndIgnoresSupersededWork();
    void skipsCrowdedIntervals();
    void replaysCrowdedTimeline();
    void loadsQmlLayer();
};

void DanmakuTest::importsModesAndDeduplicates()
{
    DanmakuModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    model.configure(640, 480, 24, 1, 1, {}, false);
    QTemporaryFile file;
    QVERIFY(file.open());
    const QByteArray xml = R"(<i><chatserver>test</chatserver>
        <d p="3,6,25,16777215,0">Reverse</d>
        <d p="2,5,36,16711680,0">Top &amp; red</d>
        <d p="2,5,36,16711689,0">Top &amp; red</d>
        <d p="2,4,18,0,0">Bottom</d>
        <d p="1,1,25,16777215,0">Scroll</d>
        <d p="1,7,25,16777215,0">Advanced</d>
        <d p="oops,1,25,16777215,0">Bad time</d>
    </i>)";
    QCOMPARE(file.write(xml), xml.size());
    file.flush();
    QVERIFY(model.load(QUrl::fromLocalFile(file.fileName())));
    QCOMPARE(model.count(), 4);

    model.setPosition(3.25);
    QCOMPARE(model.rowCount(), 4);
    QCOMPARE(model.index(0).data(DanmakuModel::TextRole).toString(), QStringLiteral("Scroll"));
    QVERIFY(model.index(0).data(DanmakuModel::VelocityRole).toDouble() < 0);
    QCOMPARE(model.index(1).data(DanmakuModel::TextRole).toString(), QStringLiteral("Top & red"));
    QCOMPARE(model.index(1).data(DanmakuModel::ColorRole).value<QColor>(), QColor(Qt::red));
    QVERIFY(model.index(1).data(DanmakuModel::PixelSizeRole).toInt()
            > model.index(2).data(DanmakuModel::PixelSizeRole).toInt());
    QCOMPARE(model.index(2).data(DanmakuModel::VelocityRole).toDouble(), 0.0);
    QCOMPARE(model.index(2).data(DanmakuModel::ColorRole).value<QColor>(), QColor(Qt::black));
    QVERIFY(model.index(3).data(DanmakuModel::VelocityRole).toDouble() > 0);
}

void DanmakuTest::rejectsBadXmlWithoutReplacingComments()
{
    DanmakuModel model;
    QVERIFY(model.loadXml(QStringLiteral(R"(<i><d p="0,1,25,16777215">Retained</d></i>)")));
    QVERIFY(!model.loadXml(QStringLiteral(R"(<i><d p="0,1,25,1">Unclosed</i>)")));
    QCOMPARE(model.count(), 1);
    QVERIFY(!model.errorString().isEmpty());
    QVERIFY(!model.loadXml(QStringLiteral("<unexpected/>")));
    QCOMPARE(model.count(), 1);
    QVERIFY(!model.loadXml(QStringLiteral(R"(<!DOCTYPE i [<!ENTITY x "text">]><i>&x;</i>)")));
    QVERIFY(!model.load(QUrl(QStringLiteral("https://example.test/comments.xml"))));
    QVERIFY(model.loadXml(QStringLiteral("<i/>")));
    QCOMPARE(model.count(), 0);
    QVERIFY(model.errorString().isEmpty());
}

void DanmakuTest::replaysAndExpiresComments()
{
    DanmakuModel model;
    model.configure(640, 480, 24, 1, 1, {}, false);
    QVERIFY(model.loadXml(QStringLiteral(R"(<i><d p="2,5,25,16777215">Timed</d></i>)")));
    model.setPosition(1.9);
    QCOMPARE(model.rowCount(), 0);
    model.setPosition(2);
    QCOMPARE(model.rowCount(), 1);
    model.setPosition(7);
    QCOMPARE(model.rowCount(), 0);
    model.setPosition(5.5);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.index(0).data(DanmakuModel::StartRole).toDouble(), 2.0);
    model.resync();
    QCOMPARE(model.rowCount(), 1);
    model.setPosition(0);
    QCOMPARE(model.rowCount(), 0);
    model.setPosition(2.5);
    QCOMPARE(model.rowCount(), 1);
    model.clear();
    QCOMPARE(model.rowCount(), 0);
    QCOMPARE(model.count(), 0);
}

void DanmakuTest::keepsFasterCommentsFromCatchingUp()
{
    DanmakuModel model;
    model.configure(650, 44, 20, 1, 1, {}, false);
    QVERIFY(model.loadXml(QStringLiteral(R"(<i>
        <d p="0,1,25,16777215">A</d>
        <d p="0.6,1,25,16777215">This wide comment would catch up with the one already on screen.</d>
        <d p="1.4,1,25,16777215">A</d>
    </i>)")));
    QCOMPARE(model.rowCount(), 1);
    model.setPosition(0.6);
    QCOMPARE(model.rowCount(), 1);
    model.setPosition(1.4);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.index(0).data(DanmakuModel::YRole), model.index(1).data(DanmakuModel::YRole));
}

void DanmakuTest::filtersAndReservesSubtitleArea()
{
    DanmakuModel model;
    model.configure(650, 300, 24, 1, 1, QStringLiteral("spoilers；广告"), true);
    QVERIFY(model.loadXml(QStringLiteral(R"(<i>
        <d p="0,5,25,16777215">SPOILERS ahead</d>
        <d p="0,5,25,16777215">一条广告</d>
        <d p="0,4,25,16777215">Bottom</d>
    </i>)")));
    QCOMPARE(model.count(), 3);
    QCOMPARE(model.rowCount(), 1);
    const double protectedY = model.index(0).data(DanmakuModel::YRole).toDouble();
    model.configure(650, 300, 24, 1, 1, QStringLiteral("spoilers；广告"), false);
    QCOMPARE(model.index(0).data(DanmakuModel::YRole).toDouble() - protectedY, 72.0);
    model.configure(650, 300, 24, 0, 1, {}, false);
    QCOMPARE(model.rowCount(), 0);
    model.configure(650, 300, 24, 1, 1, {}, false);
    QCOMPARE(model.rowCount(), 3);
}

void DanmakuTest::acceptsLiveText()
{
    DanmakuModel model;
    model.configure(650, 480, 24, 1, 1, {}, false);
    model.setPosition(11.23456);
    QVERIFY(model.pushLive(QStringLiteral("  <b>live</b>  ")));
    QVERIFY(!model.pushLive(QStringLiteral("<b>live</b>")));
    QVERIFY(!model.pushLive(QStringLiteral(" \n   ")));
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.index(0).data(DanmakuModel::TextRole).toString(), QStringLiteral("<b>live</b>"));
    model.setPosition(10);
    QCOMPARE(model.rowCount(), 0);
    model.setPosition(11.3);
    QCOMPARE(model.rowCount(), 1);
    model.setPosition(19);
    QCOMPARE(model.rowCount(), 0);
}

void DanmakuTest::changesScrollingSpeedOnly()
{
    DanmakuModel model;
    const auto changeSpeed = [&](qreal speed) {
        model.configure(1920, 1080, 24, 1, 1, {}, false, {}, true, speed);
    };
    changeSpeed(1);
    QVERIFY(model.loadXml(QStringLiteral(R"(<i>
        <d p="0,1,25,1">Left</d><d p="0,6,25,1">Right</d><d p="0,5,25,1">Fixed</d>
    </i>)")));
    const auto velocity = [&](int row) { return model.index(row).data(DanmakuModel::VelocityRole).toDouble(); };
    const auto left = velocity(0);
    const auto right = velocity(1);
    QVERIFY(left < 0 && right > 0);
    changeSpeed(2);
    QCOMPARE(velocity(0), left * 2);
    QCOMPARE(velocity(1), right * 2);
    QCOMPARE(velocity(2), 0.0);
    model.setPosition(4);
    QCOMPARE(model.rowCount(), 1);
    model.setPosition(5);
    QCOMPARE(model.rowCount(), 0);
    model.setPosition(20);
    changeSpeed(0.25);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(velocity(0), left / 4);
    model.setPosition(31);
    QCOMPARE(model.rowCount(), 0);
}

void DanmakuTest::mergesRepeatedCommentsInTimeWindows()
{
    DanmakuModel model;
    const auto configureMerge = [&](bool enabled, int minimum, qreal seconds) {
        model.configure(1280, 720, 24, 1, 1, {}, false, {}, true, 1, enabled, minimum, seconds);
    };
    configureMerge(true, 3, 1);
    QVERIFY(model.loadXml(QStringLiteral(R"(<i>
        <d p="1,1,25,1">Hi</d><d p="0,1,25,1">Hi</d><d p="0.5,1,25,99">Hi</d>
        <d p="1.1,1,25,1">Hi</d><d p="1.2,1,25,1">Hi</d><d p="0.1,1,25,1">Other</d>
    </i>)")));
    model.setPosition(1.5);
    QCOMPARE(model.count(), 6);
    QCOMPARE(model.rowCount(), 4);
    const auto text = [&](int row) { return model.index(row).data(DanmakuModel::TextRole).toString(); };
    QCOMPARE(text(0), QStringLiteral("Hi ×3"));
    QCOMPARE(text(1), QStringLiteral("Other"));
    QCOMPARE(text(2), QStringLiteral("Hi"));
    configureMerge(true, 2, 1);
    QCOMPARE(model.rowCount(), 3);
    QCOMPARE(text(2), QStringLiteral("Hi ×2"));
    configureMerge(true, 2, 2);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(text(0), QStringLiteral("Hi ×5"));
    configureMerge(false, 2, 2);
    QCOMPARE(model.rowCount(), 6);
    QCOMPARE(text(0), QStringLiteral("Hi"));
    model.clear();
    configureMerge(true, 2, 2);
    QVERIFY(model.pushLive(QStringLiteral("Hello")));
    model.setPosition(2.1);
    QVERIFY(model.pushLive(QStringLiteral("Hello")));
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(text(0), QStringLiteral("Hello ×2"));
}

void DanmakuTest::roundTripsKeywordFiles()
{
    DanmakuModel model;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = QUrl::fromLocalFile(dir.filePath(QStringLiteral("弹幕.txt")));
    QVERIFY(model.exportRules(path, QStringLiteral(" Spoiler； 广告,spoiler\n  迷因、 广告 ")));
    QFile file(path.toLocalFile());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QStringLiteral("Spoiler\n广告\n迷因\n").toUtf8());
    file.close();
    QCOMPARE(model.importRules(path), QStringLiteral("Spoiler,广告,迷因"));
    QVERIFY(model.errorString().isEmpty());
    QVERIFY(!model.exportRules(QUrl("https://example.test/rules"), "no"));
    for (const auto &invalid : {QByteArray("\xFF\xFF"), QByteArray("abc\0def", 7), QByteArray(1024 * 1024, 'a')}) {
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(invalid), invalid.size());
        file.close();
        QVERIFY(model.importRules(path).isEmpty());
        QVERIFY(!model.errorString().isEmpty());
    }
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("\xEF\xBB\xBF" " foo\r\nBAR; foo\r\n");
    file.close();
    QCOMPARE(model.importRules(path), QStringLiteral("foo,BAR"));
    QVERIFY(model.errorString().isEmpty());
}

void DanmakuTest::countsDensityAtMediaTime()
{
    DanmakuModel model;
    QSignalSpy changed(&model, &DanmakuModel::densityChanged);
    QVERIFY(model.loadXml(QStringLiteral(R"(<i>
        <d p="0,1,25,1">A</d><d p="1,1,25,1">A</d><d p="1.5,1,25,1">A</d>
        <d p="2,1,25,1">B</d><d p="4,5,25,1">C</d><d p="5,6,25,1">D</d>
    </i>)")));
    model.configure(640, 480, 24, 0, 1, "B", false, {}, true, 1, true, 2, 3);
    QCOMPARE(model.densityBins(4, 4, 0), QVariantList({1, 2, 1, 1}));
    QCOMPARE(model.densityBins(4, 4, 1), QVariantList({0, 1, 2, 1}));
    QCOMPARE(model.densityBins(4, 4, -1), QVariantList({2, 1, 0, 2}));
    QVERIFY(model.densityBins(0, 4, 0).isEmpty());
    QVERIFY(model.densityBins(4, 0, 0).isEmpty());
    model.setPosition(30);
    QVERIFY(model.pushLive("live"));
    QCOMPARE(changed.count(), 1);
    model.clear();
    QCOMPARE(changed.count(), 2);
    QVERIFY(model.densityBins(4, 4, 0).isEmpty());
}

void DanmakuTest::loadsAsynchronouslyAndIgnoresSupersededWork()
{
    DanmakuModel model;
    model.configure(640, 480, 24, 1, 1, {}, false);
    QSignalSpy completed(&model, &DanmakuModel::loadFinished);
    QTemporaryFile file;
    QVERIFY(file.open());
    file.write("<i><d p=\"1,1,25,1\">File</d></i>");
    file.flush();
    const auto source = QUrl::fromLocalFile(file.fileName());
    model.loadAsync(source);
    QVERIFY(model.loading());
    QCOMPARE(completed.count(), 0);
    model.setPosition(1);
    QTRY_COMPARE(completed.count(), 1);
    QVERIFY(!model.loading());
    QCOMPARE(completed.takeFirst(), QVariantList({source, true, QString()}));
    QCOMPARE(model.rowCount(), 1);
    model.loadXmlAsync(QStringLiteral("<invalid/>").toUtf8());
    QTRY_COMPARE(completed.count(), 1);
    QCOMPARE(completed.takeFirst(), QVariantList({QUrl(), false, model.errorString()}));
    QVERIFY(!model.errorString().isEmpty());
    QCOMPARE(model.count(), 1);
    model.loadXmlAsync(QByteArrayLiteral("<!DOCTYPE i><i/>"));
    QTRY_COMPARE(completed.count(), 1);
    QCOMPARE(completed.takeFirst(), QVariantList({QUrl(), false, model.errorString()}));
    QVERIFY(!model.errorString().isEmpty());
    QCOMPARE(model.count(), 1);

    const auto large = QStringLiteral("<i>")
        + QStringLiteral(R"(<d p="1,1,25,1">Old</d>)").repeated(50000) + QStringLiteral("</i>");
    model.loadXmlAsync(large.toUtf8());
    model.clear();
    QVERIFY(!model.loading());
    model.loadXmlAsync(large.toUtf8());
    model.loadXmlAsync(QStringLiteral(R"(<i><d p="1,1,25,1">New</d><d p="1.1,1,25,1">New</d></i>)").toUtf8());
    model.configure(640, 480, 24, 1, 1, {}, false, {}, true, 1, true, 2, 2);
    QTRY_COMPARE(completed.count(), 1);
    QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
    QCoreApplication::processEvents();
    QCOMPARE(completed.count(), 1);
    QCOMPARE(model.count(), 2);
    QCOMPARE(model.index(0).data(DanmakuModel::TextRole).toString(), QStringLiteral("New ×2"));
    QVERIFY(model.errorString().isEmpty());
    model.loadAsync(source);
    QVERIFY(model.loadXml(QStringLiteral("<i/>")));
    QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
    QCoreApplication::processEvents();
    QCOMPARE(model.count(), 0);
    QCOMPARE(completed.count(), 1);
}

void DanmakuTest::skipsCrowdedIntervals()
{
    DanmakuModel model;
    model.configure(640, 360, 24, 1, 1, "ignore", false);
    QString xml = QStringLiteral("<i>");
    for (int i = 0; i < 18000; ++i)
        xml += QStringLiteral("<d p=\"1,1,25,1\">%1%2</d>").arg(i < 9000 ? "ignore" : "show").arg(i);
    xml += QStringLiteral("<d p=\"9,1,25,1\">Tail</d></i>");
    model.loadXmlAsync(xml.toUtf8());
    model.setPosition(1);
    QTRY_VERIFY_WITH_TIMEOUT(!model.loading(), 5000);
    QCOMPARE(model.count(), 18001);
    QVERIFY(model.rowCount() > 0 && model.rowCount() <= 96);
    QCOMPARE(model.index(0).data(DanmakuModel::TextRole).toString(), QStringLiteral("show9000"));
    model.setPosition(9);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.index(0).data(DanmakuModel::TextRole).toString(), QStringLiteral("Tail"));
    model.setPosition(1);
    QVERIFY(model.rowCount() > 0);
    model.configure(640, 360, 24, 1, 1, "show", false);
    QTRY_COMPARE(model.index(0).data(DanmakuModel::TextRole).toString(), QStringLiteral("ignore0"));
    model.configure(640, 360, 24, 1, 1, "ignore", false);
    model.clear();
    QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
    QCoreApplication::processEvents();
    QCOMPARE(model.rowCount(), 0);
    QCOMPARE(model.count(), 0);
}

void DanmakuTest::replaysCrowdedTimeline()
{
    DanmakuModel model;
    model.configure(1280, 720, 24, 1, 1, {}, false, {}, true, 0.25);
    QString xml = QStringLiteral("<i>");
    const QString longText = QStringLiteral("密集弹幕测试").repeated(40);
    for (int i = 0; i < 12000; ++i) {
        xml += QStringLiteral("<d p=\"%1,1,25,1\">%2 %3</d>").arg(i * 0.005).arg(i).arg(longText);
    }
    xml += QStringLiteral("</i>");
    model.loadXmlAsync(xml.toUtf8());
    QTRY_VERIFY_WITH_TIMEOUT(!model.loading(), 10000);
    QCOMPARE(model.count(), 12000);
    for (int i = 0; i < 3; ++i) {
        model.setPosition(0);
        QElapsedTimer timer;
        timer.start();
        model.setPosition(60);
        qInfo() << "60 s dense replay" << timer.nsecsElapsed() / 1e6 << "ms";
        QVERIFY(model.rowCount() > 0 && model.rowCount() <= 96);
    }
}

void DanmakuTest::loadsQmlLayer()
{
    registerDanmakuTypes();
    QQmlEngine engine;
    const QString qmlPath = QFINDTESTDATA("../src/danmaku/DanmakuLayer.qml");
    QVERIFY(!qmlPath.isEmpty());
    QQmlComponent component(&engine, QUrl::fromLocalFile(qmlPath));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> layer(component.createWithInitialProperties({{"width", 640}, {"height", 480}}));
    QVERIFY2(layer, qPrintable(component.errorString()));
    auto *model = layer->findChild<DanmakuModel *>();
    QVERIFY(model);
    QVERIFY(model->loadXml(QStringLiteral(R"(<i><d p="2,1,25,16777215">Offset</d></i>)")));
    QCOMPARE(layer->property("count").toInt(), 1);
    QVERIFY(layer->setProperty("offset", 1.0));
    QVERIFY(layer->setProperty("position", 2.9));
    QCOMPARE(model->rowCount(), 0);
    QVERIFY(layer->setProperty("position", 3.0));
    QCOMPARE(model->rowCount(), 1);
    const auto *root = qobject_cast<QQuickItem *>(layer.get());
    QVERIFY(root);
    QQuickItem *comment = nullptr;
    for (auto *child : root->childItems()) {
        if (child->property("text").toString() == QStringLiteral("Offset"))
            comment = child;
    }
    QVERIFY(comment);
    QCOMPARE(comment->x(), 640.0);
    QVERIFY(layer->setProperty("position", 3.5));
    QVERIFY(comment->x() < 640.0);
    const qreal pausedX = comment->x();
    QVERIFY(layer->setProperty("playing", false));
    QVERIFY(layer->setProperty("speed", 2.0));
    QCOMPARE(model->rowCount(), 1);
    QCOMPARE(comment->x(), pausedX);
    QVERIFY(layer->setProperty("position", 0));
    QCOMPARE(model->rowCount(), 0);

    const int revision = layer->property("densityRevision").toInt();
    QVERIFY(layer->setProperty("offset", 0.5));
    QCOMPARE(layer->property("densityRevision").toInt(), revision + 1);
    QVERIFY(layer->setProperty("scrollSpeed", 2.0));
    QVERIFY(layer->setProperty("mergeEnabled", true));
    QVERIFY(layer->setProperty("mergeMinimum", 2));
    QVERIFY(layer->setProperty("mergeInterval", 0.5));
    QSignalSpy loaded(layer.get(), SIGNAL(loadFinished(QUrl,bool,QString)));
    const auto xml = QStringLiteral(R"(<i><d p="1,1,25,1">Hi</d><d p="1.3,1,25,1">Hi</d></i>)");
    QVERIFY(QMetaObject::invokeMethod(layer.get(), "loadXmlAsync", Q_ARG(QVariant, QVariant(xml.toUtf8()))));
    QVERIFY(layer->property("loading").toBool());
    QTRY_COMPARE(loaded.count(), 1);
    QCOMPARE(loaded.takeFirst(), QVariantList({QUrl(), true, QString()}));
    QVERIFY(!layer->property("loading").toBool());
    QCOMPARE(layer->property("densityRevision").toInt(), revision + 2);
    QVERIFY(layer->setProperty("position", 1.9));
    QTRY_COMPARE(model->rowCount(), 1);
    QCOMPARE(model->index(0).data(DanmakuModel::TextRole).toString(), QStringLiteral("Hi ×2"));
    QVariant bins;
    QVERIFY(QMetaObject::invokeMethod(layer.get(), "densityBins", Q_RETURN_ARG(QVariant, bins),
                                      Q_ARG(double, 2.0), Q_ARG(int, 4)));
    QCOMPARE(bins.toList(), QVariantList({0, 0, 0, 2}));
}

QTEST_MAIN(DanmakuTest)
#include "danmaku_test.moc"
