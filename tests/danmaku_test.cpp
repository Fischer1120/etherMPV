// SPDX-License-Identifier: GPL-3.0-only
#include "danmaku/Danmaku.h"

#include <QAbstractItemModelTester>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QTemporaryFile>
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
}

QTEST_MAIN(DanmakuTest)
#include "danmaku_test.moc"
