#include "account/BiliAccount.h"
#include "account/BiliUrl.h"
#include "danmaku/Danmaku.h"
#include "render/RenderProfiles.h"

#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QtTest>
#include <memory>

using namespace Qt::StringLiterals;

class DesktopTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("etherMPVTests");
        QQuickStyle::setStyle("Basic");
        registerDanmakuTypes();
        qmlRegisterType<QQuickItem>("Desktop", 1, 0, "VideoSurface");
    }

    void scanUrl()
    {
        const auto key = u"abcdef0123456789abcdef0123456789"_s;
        const auto current = u"https://account.bilibili.com/h5/account-h5/auth/scan-web"_s;
        const auto legacy = u"https://passport.bilibili.com/h5-app/passport/login/scan"_s;
        const auto query = u"?navhide=1&callback=close&qrcode_key="_s + key + u"&from=main-fe-header"_s;
        QVERIFY(BiliUrl::validScanUrl(QUrl(current + query), key));
        QVERIFY(BiliUrl::validScanUrl(QUrl(legacy + u"?qrcode_key="_s + key), key));
        QVERIFY(!BiliUrl::validScanUrl(QUrl(current + query), key + u'x'));
        QVERIFY(!BiliUrl::validScanUrl(QUrl(current + query + u"&qrcode_key="_s + key), key));
        QVERIFY(!BiliUrl::validScanUrl(QUrl(current + query + u"#fragment"_s), key));
        QVERIFY(!BiliUrl::validScanUrl(QUrl(current + u"?qrcode_key=abc"_s), u"abc"_s));
        QVERIFY(!BiliUrl::validScanUrl(QUrl(current + query + u"&callback=other"_s), key));
        for (const auto &bad : {u"http://account.bilibili.com/h5/account-h5/auth/scan-web"_s,
                                u"https://account.bilibili.com.evil.test/h5/account-h5/auth/scan-web"_s,
                                u"https://user@account.bilibili.com/h5/account-h5/auth/scan-web"_s,
                                u"https://account.bilibili.com:8080/h5/account-h5/auth/scan-web"_s,
                                u"https://account.bilibili.com/h5/account-h5/auth/other"_s,
                                u"https://passport.bilibili.com/h5/account-h5/auth/scan-web"_s})
            QVERIFY(!BiliUrl::validScanUrl(QUrl(bad + query), key));
    }

    void liveQr()
    {
        if (!qEnvironmentVariableIsSet("ETHERMPV_TEST_BILIBILI"))
            QSKIP("Set ETHERMPV_TEST_BILIBILI to exercise the live QR endpoint");
        BiliAccount account;
        if (account.signedIn())
            QSKIP("A local session already exists");
        account.startLogin();
        QTRY_VERIFY_WITH_TIMEOUT(!account.busy() || !account.qrImage().isEmpty(), 12000);
        QVERIFY2(!account.qrImage().isEmpty(), qPrintable(account.status()));
        const auto data = account.qrImage().toEncoded();
        QVERIFY(data.startsWith("data:image/png;base64,"));
        const auto image = QImage::fromData(QByteArray::fromBase64(data.mid(data.indexOf(',') + 1)));
        QVERIFY(!image.isNull() && image.width() == image.height());
        QSignalSpy poll(&account, &BiliAccount::changed);
        QVERIFY(poll.wait(13000));
        QCOMPARE(account.status(), u"等待扫码"_s);
        account.cancelLogin();
        QVERIFY(!account.busy() && account.qrImage().isEmpty());
    }

    void controls()
    {
        QQmlEngine engine;
        RenderProfiles profiles;
        BiliAccount account;
        QQmlComponent stub(&engine, QUrl::fromLocalFile(QFINDTESTDATA("PlaybackStub.qml")));
        QVERIFY2(stub.isReady(), qPrintable(stub.errorString()));
        std::unique_ptr<QObject> player(stub.create());
        QVERIFY(player);
        engine.rootContext()->setContextProperty("player", player.get());
        engine.rootContext()->setContextProperty("online", player->property("online").value<QObject *>());
        engine.rootContext()->setContextProperty("profiles", &profiles);
        engine.rootContext()->setContextProperty("account", &account);
        QQmlComponent main(&engine, QUrl::fromLocalFile(QFINDTESTDATA("../src/Main.qml")));
        QVERIFY2(main.isReady(), qPrintable(main.errorString()));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow *>(main.create()));
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        auto *bar = window->findChild<QQuickItem *>("playbackBar");
        auto *button = window->findChild<QQuickItem *>("speedButton");
        auto *menu = window->findChild<QObject *>("speedMenu");
        auto *slider = window->findChild<QQuickItem *>("progress");
        QVERIFY(bar && button && menu && slider);
        const auto center = [](QQuickItem *item) {
            return item->mapToScene(item->boundingRect().center()).toPoint();
        };
        const auto clickSpeed = [&] { QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(button)); };
        player->setProperty("playing", true);
        QTest::mouseMove(window.get(), center(button));
        QTest::qWait(2550);
        QVERIFY(bar->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 1600);
        QTest::mouseMove(window.get(), center(button) + QPoint(2, 0));
        QTRY_VERIFY(bar->isVisible());
        clickSpeed();
        QTRY_VERIFY(menu->property("visible").toBool());
        QVERIFY(!window->property("canHideControls").toBool());
        clickSpeed();
        QTRY_VERIFY(!menu->property("visible").toBool());
        QCOMPARE(player->property("speed").toDouble(), 1.0);
        QVERIFY(window->property("canHideControls").toBool());
        clickSpeed();
        QTRY_VERIFY(menu->property("visible").toBool());
        QTest::keyClick(window.get(), Qt::Key_Escape);
        QTRY_VERIFY(!menu->property("visible").toBool());
        clickSpeed();
        QTRY_VERIFY(menu->property("opened").toBool());
        QQuickItem *choice = nullptr;
        QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, choice), Q_ARG(int, 4)));
        QVERIFY(choice);
        QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(choice));
        QTRY_COMPARE(player->property("speed").toDouble(), 1.5);
        QTRY_VERIFY(!menu->property("visible").toBool());
        clickSpeed();
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(choice->property("checked").toBool());
        QTest::mousePress(window.get(), Qt::LeftButton, {}, center(slider));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(slider->property("pressed").toBool());
        QVERIFY(!window->property("canHideControls").toBool());
        QTest::mouseRelease(window.get(), Qt::LeftButton, {}, center(slider));
        QVERIFY(window->property("canHideControls").toBool());
        player->setProperty("playing", false);
        QVERIFY(!window->property("canHideControls").toBool());
        player->setProperty("playing", true);
        QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 4500);
        player->setProperty("playing", false);
        QTRY_VERIFY(bar->isVisible());
    }
};

QTEST_MAIN(DesktopTest)
#include "desktop_test.moc"
