#include "account/BiliAccount.h"
#include "account/BiliLibrary.h"
#include "account/BiliSessionStore.h"
#include "account/BiliUrl.h"
#include "danmaku/Danmaku.h"
#include "online/OnlineResolver.h"
#include "render/FramePacing.h"
#include "render/RenderProfiles.h"
#include "BiliTestNetwork.h"
#include "PlaybackHistory.h"
#include "SeekPreview.h"
#include "ShortcutMap.h"
#include "TestVideo.h"

#include <QNetworkCookieJar>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

using namespace Qt::StringLiterals;

static QQuickItem *visualChild(QQuickItem *parent, const QString &name)
{
    if (parent->objectName() == name) return parent;
    for (auto *child : parent->childItems())
        if (auto *found = visualChild(child, name)) return found;
    return nullptr;
}

class DesktopTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("etherMPVTests");
        QGuiApplication::setApplicationDisplayName("etherMPV");
        QQuickStyle::setStyle("Basic");
        registerDanmakuTypes();
        qmlRegisterType<QQuickItem>("Desktop", 1, 0, "VideoSurface");
        qmlRegisterType<SeekPreview>("Desktop", 1, 0, "SeekPreview");
    }

    void shortcutsPersistAndRejectDuplicates()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
        const auto reset = qScopeGuard([] { QSettings::setDefaultFormat(QSettings::NativeFormat); });
        ShortcutMap keys;
        QCOMPARE(keys.sequences("pause"), QStringList{"Space"});
        QVERIFY(!keys.assign("pause", -1, Qt::Key_F, 0).isEmpty());
        QVERIFY(keys.assign("pause", -1, Qt::Key_K, Qt::ControlModifier).isEmpty());
        QVERIFY(!keys.assign("pause", -1, Qt::Key_K, Qt::ControlModifier).isEmpty());
        QVERIFY(!keys.assign("next", -1, Qt::Key_K, Qt::ControlModifier).isEmpty());
        QVERIFY(keys.assign("pause", 0, Qt::Key_P, 0).isEmpty());
        QCOMPARE(ShortcutMap().sequences("pause"), QStringList({"P", "Ctrl+K"}));
        keys.remove("pause", 0);
        QCOMPARE(ShortcutMap().sequences("pause"), QStringList{"Ctrl+K"});
        keys.reset();
        QCOMPARE(ShortcutMap().sequences("pause"), QStringList{"Space"});
    }

    void framePacing()
    {
        FramePacing monitor;
        QVERIFY(!monitor.sample(780, 1, 12, 0)); // seek/startup baseline
        QVERIFY(!monitor.sample(781, 1, 14, 0));
        QVERIFY(!monitor.sample(782, 1, 14, 0)); // isolated drops
        QVERIFY(!monitor.sample(783, 1, 15, 0));
        QVERIFY(!monitor.sample(784, 1, 16, 1)); // decoder, not just renderer
        QVERIFY(!monitor.sample(785, 1, 18, 1));
        QVERIFY(!monitor.sample(785, 1, 20, 1)); // stall
        QVERIFY(!monitor.sample(786, 1, 25, 1));
        QVERIFY(!monitor.sample(801, 1, 26, 1)); // discontinuity
        QVERIFY(!monitor.sample(802, 1, 27, 1));
        QVERIFY(!monitor.sample(803, 1, -1, 1)); // missing telemetry
        QVERIFY(!monitor.sample(804, 1, 28, 1));
        QVERIFY(!monitor.sample(805, 1, 30, 1));
        QVERIFY(monitor.sample(806, 1, 31, 1));
        QVERIFY(!monitor.sample(807, 1, 33, 1)); // pipeline transition
        QVERIFY(!monitor.sample(808, 1, 34, 1));
        monitor.reset();
        QVERIFY(!monitor.sample(809, 2, 35, 1));
        QVERIFY(!monitor.sample(811, 2, 36, 1));
        QVERIFY(monitor.sample(813, 2, 39, 1));
    }

    void adaptiveProfile()
    {
        RenderProfiles profiles;
        QSignalSpy applied(&profiles, &RenderProfiles::applyRequested);
        profiles.resetDefaults();
        QVERIFY(applied.constLast().at(1).toBool());
        profiles.setComparing(true);
        QVERIFY(!applied.constLast().at(1).toBool());
        profiles.setComparing(false);
        QVERIFY(applied.constLast().at(1).toBool());
        profiles.setOption("deband-iterations", 1);
        QVERIFY(!applied.constLast().at(1).toBool());
        profiles.resetOption("deband-iterations");
        QVERIFY(applied.constLast().at(1).toBool());
        profiles.setOption("contrast", 1);
        QVERIFY(!applied.constLast().at(1).toBool());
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
        QNetworkAccessManager network;
        BiliAccount account(network, BiliAccount::Storage::Memory);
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

    void accountAndLibrary()
    {
        BiliTestNetwork network;
        BiliAccount account(network, BiliAccount::Storage::Memory);
        BiliLibrary library(account, network);
        library.loadFolders();
        QVERIFY(network.requests.isEmpty());
        account.startLogin();
        QTRY_VERIFY(account.signedIn());
        QCOMPARE(account.userId(), "12345678901");
        QCOMPARE(account.displayName(), u"测试账号"_s);
        QVERIFY(!account.busy() && account.qrImage().isEmpty());
        QCOMPARE(network.requests.size(), 3);
        QVERIFY(!network.requests.first().hasRawHeader("Cookie"));
        QVERIFY(network.requests.last().rawHeader("Cookie").startsWith("SESSDATA="));
        auto *jar = network.cookieJar();
        QCOMPARE(jar->cookiesForUrl(QUrl("https://api.bilibili.com/")).size(), 1);
        for (const char *url : {"https://i0.hdslb.com/bfs/a.jpg", "http://api.bilibili.com/",
                                "https://api.bilibili.com.example.test/", "https://passport.bilibili.com/"})
            QVERIFY(jar->cookiesForUrl(QUrl(url)).isEmpty());
        QVERIFY(BiliUrl::image("https://example.test/bfs/a.jpg").isEmpty());
        QVERIFY(BiliUrl::image("file:///bfs/test.jpg").isEmpty());
        QCOMPARE(BiliUrl::image("//i2.hdslb.com/bfs/demo/image.jpg?x=1").toString(),
                 "https://i2.hdslb.com/bfs/demo/image.jpg");
        library.loadRecommendations();
        QTRY_VERIFY(!library.busy());
        QCOMPARE(library.videos().size(), 2);
        QCOMPARE(library.videos().first().toMap()["url"].toString(), "https://www.bilibili.com/video/BV1234567890");
        QVERIFY(library.videos().first().toMap()["cover"].toUrl().isEmpty());
        QCOMPARE(library.videos().last().toMap()["url"].toString(), "https://www.bilibili.com/video/av3");
        library.loadFolders();
        QCOMPARE(QUrlQuery(network.requests.last().url()).queryItemValue("up_mid"), "12345678901");
        QTRY_VERIFY(!library.busy());
        QCOMPARE(library.folders().size(), 2);
        QCOMPARE(library.folderIndex(), 0);
        QCOMPARE(QUrlQuery(network.requests.last().url()).queryItemValue("media_id"), "98765432109");
        QCOMPARE(library.videos().size(), 1);
        QCOMPARE(library.videos().first().toMap()["author"].toString(), u"作者"_s);
        QCOMPARE(library.page(), 1);
        QVERIFY(library.hasNext());
        network.nextResponse = "invalid JSON";
        library.loadPage(2);
        QTRY_VERIFY(!library.busy());
        QVERIFY(!library.error().isEmpty());
        QCOMPARE(library.page(), 1);
        library.loadPage(2);
        QTRY_VERIFY(!library.busy());
        QCOMPARE(library.page(), 2);
        QVERIFY(!library.hasNext());
        QCOMPARE(library.videos().first().toMap()["url"].toString(), "https://www.bilibili.com/video/av42");
        library.loadPage(1);
        library.selectFolder(1);
        QTRY_VERIFY(!library.busy());
        QCOMPARE(library.folderIndex(), 1);
        QVERIFY(library.videos().isEmpty());
        network.nextResponse = R"({"code":-352})";
        account.refreshProfile();
        QTRY_VERIFY(!account.busy());
        QVERIFY(account.signedIn());
        library.selectFolder(0);
        QTRY_VERIFY(!library.busy());
        network.nextResponse = R"({"code":-101})";
        library.loadPage(2);
        QTRY_VERIFY(!account.signedIn());
        QVERIFY(account.userId().isEmpty() && account.displayName().isEmpty());
        QVERIFY(library.videos().isEmpty() && library.folders().isEmpty());
        QVERIFY(jar->cookiesForUrl(QUrl("https://api.bilibili.com/")).isEmpty());
    }

    void watchLater()
    {
        BiliTestNetwork network;
        BiliAccount account(network, BiliAccount::Storage::Memory);
        BiliLibrary library(account, network);
        QSignalSpy result(&library, &BiliLibrary::watchLaterResult);
        const QString aid = QStringLiteral("123456789012345");
        library.loadWatchLater();
        library.addToWatchLater(aid);
        QVERIFY(network.requests.isEmpty());
        account.startLogin();
        QTRY_VERIFY(account.signedIn());
        library.loadRecommendations();
        QTRY_VERIFY(!library.busy());
        QCOMPARE(library.videos().first().toMap()["aid"].toString(), aid);
        QVERIFY(!account.addToWatchLater("1&csrf=not-a-token"));
        QVERIFY(!account.addToWatchLater("0"));
        QVERIFY(!account.addToWatchLater("9999999999999999999"));
        library.addToWatchLater("1&csrf=not-a-token");
        library.addToWatchLater("42");
        QVERIFY(network.posts.isEmpty());
        library.addToWatchLater(aid);
        library.addToWatchLater(aid);
        QCOMPARE(network.posts.size(), 1);
        QCOMPARE(network.posts.constFirst(), "aid=123456789012345&csrf=" + network.csrf);
        const auto post = network.requests.constLast();
        QCOMPARE(post.url(), QUrl("https://api.bilibili.com/x/v2/history/toview/add"));
        QCOMPARE(post.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(), QNetworkRequest::ManualRedirectPolicy);
        QVERIFY(post.rawHeader("Cookie").contains("bili_jct=" + network.csrf));
        QVERIFY(post.rawHeader("Cookie").startsWith("SESSDATA="));
        QCOMPARE(post.attribute(QNetworkRequest::CookieLoadControlAttribute).toInt(), QNetworkRequest::Manual);
        QCOMPARE(post.attribute(QNetworkRequest::CookieSaveControlAttribute).toInt(), QNetworkRequest::Manual);
        auto *jar = network.cookieJar();
        jar->setCookiesFromUrl({QNetworkCookie("bili_jct", network.csrf)}, post.url());
        QCOMPARE(jar->cookiesForUrl(post.url()).size(), 1);
        QCOMPARE(jar->cookiesForUrl(post.url()).first().name(), "SESSDATA");
        QVERIFY(library.addingAids().contains(aid));
        QVERIFY(!library.busy());
        QTRY_COMPARE(result.size(), 1);
        QVERIFY(result.constLast().at(1).toBool());
        QVERIFY(library.addingAids().isEmpty());
        QVERIFY(library.savedAids().contains(aid));
        library.addToWatchLater(aid);
        QCOMPARE(network.posts.size(), 1);
        network.nextResponse = R"({"code":-111})";
        library.addToWatchLater("3");
        QTRY_COMPARE(result.size(), 2);
        QVERIFY(!result.constLast().at(1).toBool());
        QVERIFY(!library.savedAids().contains("3"));
        QVERIFY(account.signedIn());
        library.addToWatchLater("3");
        library.loadWatchLater();
        QTRY_VERIFY(!library.busy() && library.page() == 1 && library.addingAids().isEmpty());
        QVERIFY(library.savedAids().contains("3"));
        const auto list = network.requests.constLast();
        QCOMPARE(list.url().path(), "/x/v2/medialist/toview/web");
        QCOMPARE(QUrlQuery(list.url()).queryItemValue("use_pn"), "true");
        QVERIFY(!list.rawHeader("Cookie").contains("bili_jct"));
        QVERIFY(!list.url().toEncoded().contains(network.csrf));
        QCOMPARE(library.videos().size(), 2);
        const auto first = library.videos().first().toMap();
        QCOMPARE(first["url"].toString(), "https://www.bilibili.com/video/BV1234567890");
        QCOMPARE(first["duration"].toInt(), 99);
        QVERIFY(first["cover"].toUrl().isEmpty());
        QCOMPARE(library.videos().last().toMap()["url"].toString(), "https://www.bilibili.com/bangumi/play/ep42");
        QVERIFY(library.hasNext());
        library.loadPage(2);
        QTRY_COMPARE(library.page(), 2);
        QVERIFY(!library.hasNext());
        QCOMPARE(library.videos().first().toMap()["url"].toString(), "https://www.bilibili.com/video/av99");
        library.loadPage(1);
        library.loadRecommendations();
        QTRY_VERIFY(!library.busy());
        QCOMPARE(library.page(), 0);
        network.nextResponse = R"({"code":0,"data":{"list":"invalid"}})";
        library.loadWatchLater();
        QTRY_VERIFY(!library.busy());
        QVERIFY(!library.error().isEmpty() && library.savedAids().contains(aid));
        network.nextResponse = R"({"code":0,"data":{"list":null,"count":0}})";
        library.loadWatchLater();
        QTRY_VERIFY(!library.busy());
        QVERIFY(library.videos().isEmpty() && !library.hasNext() && library.error().isEmpty());
        QVERIFY(library.savedAids().isEmpty());
        network.nextResponse = R"({"code":-101})";
        library.loadWatchLater();
        QTRY_VERIFY(!account.signedIn());
        QVERIFY(library.savedAids().isEmpty() && library.videos().isEmpty());
        QVERIFY(!account.addToWatchLater(aid));
    }

    void watchLaterErrors()
    {
        BiliTestNetwork network;
        BiliAccount account(network, BiliAccount::Storage::Memory);
        BiliLibrary library(account, network);
        QSignalSpy result(&library, &BiliLibrary::watchLaterResult);
        account.startLogin();
        QTRY_VERIFY(account.signedIn());
        library.loadRecommendations();
        QTRY_VERIFY(!library.busy());
        const auto original = library.videos();
        for (const auto &bad : {QByteArray("not json"), QByteArray(70 * 1024, 'x'),
                                QByteArray(R"({"code":-352})")}) {
            result.clear();
            network.nextResponse = bad;
            library.addToWatchLater("3");
            QTRY_COMPARE(result.size(), 1);
            QVERIFY(!result.first().at(1).toBool());
            QVERIFY(library.addingAids().isEmpty() && library.savedAids().isEmpty());
            QCOMPARE(library.videos(), original);
            QVERIFY(account.signedIn());
        }
        network.nextResponse = R"({"code":-101})";
        library.addToWatchLater("3");
        QTRY_VERIFY(!account.signedIn());
        QCOMPARE(result.size(), 2);
        QVERIFY(!result.last().at(1).toBool());
        QVERIFY(library.videos().isEmpty() && library.addingAids().isEmpty());
    }

    void watchLaterSessionBoundary()
    {
        BiliTestNetwork network;
        BiliAccount account(network, BiliAccount::Storage::Memory);
        BiliLibrary library(account, network);
        QSignalSpy results(&library, &BiliLibrary::watchLaterResult);
        account.startLogin();
        QTRY_VERIFY(account.signedIn());
        library.loadRecommendations();
        QTRY_VERIFY(!library.busy());
        library.addToWatchLater("3");
        account.logout();
        QCoreApplication::processEvents();
        QVERIFY(library.savedAids().isEmpty() && library.addingAids().isEmpty());
        QVERIFY(library.videos().isEmpty() && results.isEmpty());
        network.csrf.clear();
        account.startLogin();
        QTRY_VERIFY(account.signedIn());
        library.loadRecommendations();
        QTRY_VERIFY(!library.busy());
        library.addToWatchLater("3");
        QCOMPARE(network.posts.size(), 1);
        QCOMPARE(results.size(), 1);
        QVERIFY(!results.first().at(1).toBool());
        QVERIFY(library.addingAids().isEmpty());
    }

    void window_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::newRow("controls") << "controls";
        QTest::newRow("subtitles") << "subtitles";
        QTest::newRow("timeline") << "timeline";
        QTest::newRow("customSpeed") << "customSpeed";
        QTest::newRow("recents") << "recents";
        QTest::newRow("onlineComments") << "onlineComments";
        QTest::newRow("shortcuts") << "shortcuts";
        QTest::newRow("monitor") << "monitor";
        QTest::newRow("groups") << "groups";
        QTest::newRow("commentClock") << "commentClock";
        QTest::newRow("hub") << "hub";
        QTest::newRow("watchLater") << "watchLater";
#ifdef Q_OS_WIN
        QTest::newRow("restored") << "restored";
#endif
        if (qEnvironmentVariableIsSet("ETHERMPV_TEST_BILIBILI"))
            QTest::newRow("feed") << "feed";
    }

    void window()
    {
        QFETCH(QString, scenario);
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop|Unable to assign|is not a function"));
        QTemporaryDir profileDir;
        QVERIFY(profileDir.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, profileDir.path());
        const auto resetFormat = qScopeGuard([] { QSettings::setDefaultFormat(QSettings::NativeFormat); });
        PlaybackHistory history;
        ShortcutMap shortcuts;
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("keymap", &shortcuts);
        engine.rootContext()->setContextProperty("mediaHistory", &history);
        engine.rootContext()->setContextProperty("performanceMonitor", static_cast<QObject *>(nullptr));
        RenderProfiles profiles;
        BiliTestNetwork mock;
        OnlineResolver resolver;
        auto *live = resolver.networkManager();
        if (scenario == "restored") {
            QVERIFY(BiliSessionStore::save(R"({"session":"test-session-only-12345","expires":4102444800})"));
        }
        BiliAccount account(mock, scenario == "restored" ? BiliAccount::Storage::Platform : BiliAccount::Storage::Memory);
        BiliLibrary library(account, scenario == "feed" ? *live : static_cast<QNetworkAccessManager &>(mock));
        QQmlComponent stub(&engine, QUrl::fromLocalFile(QFINDTESTDATA("PlaybackStub.qml")));
        QVERIFY2(stub.isReady(), qPrintable(stub.errorString()));
        std::unique_ptr<QObject> player(stub.create());
        QVERIFY(player);
        engine.rootContext()->setContextProperty("player", player.get());
        auto *online = scenario == "feed" || scenario == "onlineComments"
            ? static_cast<QObject *>(&resolver) : player->property("online").value<QObject *>();
        engine.rootContext()->setContextProperty("online", online);
        engine.rootContext()->setContextProperty("profiles", &profiles);
        engine.rootContext()->setContextProperty("account", &account);
        engine.rootContext()->setContextProperty("biliLibrary", &library);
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
        auto control = [&](const QString &name) {
            if (auto *item = window->findChild<QQuickItem *>(name)) return item;
            return visualChild(window->contentItem(), name);
        };
        auto layout = [&] {
            QSignalSpy frame(window.get(), &QQuickWindow::frameSwapped);
            window->update();
            QVERIFY(!frame.isEmpty() || frame.wait(3000));
        };
        auto shot = [&](const QString &name) {
            const auto dir = qEnvironmentVariable("ETHERMPV_TEST_SHOTS");
            if (dir.isEmpty()) return;
            QDir().mkpath(dir);
            QTest::qWait(150);
            QVERIFY(window->grabWindow().save(dir + "/" + name + ".png"));
        };
        if (scenario == "onlineComments") {
            auto *model = window->findChild<DanmakuModel *>();
            QVERIFY(model);
            const auto open = [&](const QString &url) {
                return QMetaObject::invokeMethod(window.get(), "openSource", Q_ARG(QVariant, QVariant(url)));
            };
            QFile local(profileDir.filePath("comments.xml"));
            QVERIFY(local.open(QIODevice::WriteOnly));
            local.write(R"(<i><d p="20,1,25,1">local</d></i>)");
            local.close();
            QVERIFY(open(local.fileName()));
            QTRY_COMPARE(model->count(), 1);
            // A late automatic response must not replace the user's file.
            emit resolver.xmlReady("<i/>", false);
            QVERIFY(!model->loading());
            QCOMPARE(model->count(), 1);
            QByteArray body = R"(<i><d p="20,1,25,1">甲</d><d p="21,1,25,2">乙</d></i>)";
            QTcpServer server;
            QVERIFY(server.listen(QHostAddress::LocalHost));
            connect(&server, &QTcpServer::newConnection, &server, [&] {
                auto *socket = server.nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                    if (!socket->peek(8192).contains("\r\n\r\n")) return;
                    socket->readAll();
                    socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "
                                  + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            });
            QSignalSpy done(model, &DanmakuModel::loadFinished);
            const QString url = QString("http://127.0.0.1:%1/comments.xml?part=2").arg(server.serverPort());
            QVERIFY(open(url));
            QVERIFY(window->property("currentSource").toString().isEmpty());
            QTRY_COMPARE(done.size(), 1);
            QVERIFY(done.takeFirst().at(1).toBool());
            QCOMPARE(model->count(), 2);
            QVERIFY(window->setProperty("clockTime", 20.0));
            QTRY_COMPARE(model->rowCount(), 1);
            QCOMPARE(model->index(0).data(DanmakuModel::TextRole).toString(), QStringLiteral("甲"));
            // A late automatic response should not displace a manually selected URL either.
            emit resolver.xmlReady("<i/>", false);
            QVERIFY(!model->loading());
            body = "<i><d>truncated";
            QVERIFY(open(url));
            QTRY_COMPARE(done.size(), 1);
            QVERIFY(!done.takeFirst().at(1).toBool());
            QCOMPARE(model->count(), 2);
            QCOMPARE(model->index(0).data(DanmakuModel::TextRole).toString(), QStringLiteral("甲"));
            QVERIFY(QMetaObject::invokeMethod(window.get(), "clearComments"));
            emit resolver.xmlReady("<i/>", false);
            emit resolver.xmlReady("<i/>", true);
            QVERIFY(!model->loading());
            QCOMPARE(model->count(), 0);
            return;
        }
        if (scenario == "recents") {
            player->setProperty("title", "");
            for (const auto &name : {"clip10.mkv", "clip1.mp4", "clip2.mp4", "other.txt"}) {
                QFile file(profileDir.filePath(name));
                QVERIFY(file.open(QIODevice::WriteOnly));
                history.record(file.fileName());
            }
            const auto source = profileDir.filePath("clip2.mp4");
            history.record(source);
            history.record("https://www.bilibili.com/video/BV1234567890", "在线播放");
            QFile comments(profileDir.filePath("测试 #1.xml"));
            QVERIFY(comments.open(QIODevice::WriteOnly));
            comments.write(R"(<i><d p="1,1,25,16777215">comment</d></i>)");
            comments.close();
            history.rememberDanmaku(source, QUrl::fromLocalFile(comments.fileName()));
            layout();
            auto *local = control("recentFilesHeader");
            auto *links = control("recentLinksHeader");
            QVERIFY(local && links && local->isVisible() && links->isVisible());
            shot("recent-groups");
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(local));
            QTRY_VERIFY(!local->property("expanded").toBool());
            QVERIFY(links->property("expanded").toBool());
            layout();
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(local));
            QTRY_VERIFY(local->property("expanded").toBool());
            layout();
            auto *row = control("recentFile0");
            QVERIFY(row && row->isVisible());
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(row));
            QTRY_COMPARE(window->property("currentSource").toString(), source);
            QTRY_COMPARE(window->property("current").toInt(), 1);
            QCOMPARE(window->property("queue").value<QJSValue>().toVariant().toStringList(),
                     QStringList({profileDir.filePath("clip1.mp4"), source, profileDir.filePath("clip10.mkv")}));
            auto *model = window->findChild<DanmakuModel *>();
            QVERIFY(model);
            QTRY_COMPARE(model->count(), 1);
            QVERIFY(QMetaObject::invokeMethod(window.get(), "step", Q_ARG(QVariant, QVariant(1))));
            QTRY_COMPARE(window->property("currentSource").toString(), profileDir.filePath("clip10.mkv"));
            QCOMPARE(model->count(), 0);
            return;
        }
        if (scenario == "shortcuts") {
            auto *open = control("shortcutsButton");
            QVERIFY(open && open->isVisible());
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(open));
            auto *editor = window->findChild<QObject *>("shortcutEditor");
            QVERIFY(editor);
            QTRY_VERIFY(editor->property("opened").toBool());
            // Popup.opened precedes the first layout of the scroll view on some backends.
            layout();
            shot("shortcuts");
            auto *add = control("addShortcut_pause");
            QVERIFY(add && add->isVisible());
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(add));
            QCOMPARE(editor->property("action").toString(), "pause");
            QTest::keyClick(window.get(), Qt::Key_F);
            QTRY_VERIFY(!editor->property("conflict").toString().isEmpty());
            QTest::keyClick(window.get(), Qt::Key_K);
            QTRY_VERIFY(editor->property("conflict").toString().isEmpty());
            QCOMPARE(shortcuts.sequences("pause"), QStringList({"Space", "K"}));
            QVERIFY(!player->property("playing").toBool());
            QTest::keyClick(window.get(), Qt::Key_Escape);
            QTRY_VERIFY(!editor->property("visible").toBool());
            QTest::keyClick(window.get(), Qt::Key_K);
            QTRY_VERIFY(player->property("playing").toBool());
            QTest::keyClick(window.get(), Qt::Key_Space);
            QTRY_VERIFY(!player->property("playing").toBool());
            return;
        }
        if (scenario == "monitor") {
            auto *panel = window->findChild<QQuickWindow *>("performanceWindow");
            auto *button = control("performanceButton");
            QVERIFY(panel && button && !panel->isVisible());
            auto *view = panel->findChild<QQuickItem *>("performancePanel");
            QVERIFY(view && !view->property("sampling").toBool());
            QTest::keyClick(window.get(), Qt::Key_F3);
            QTRY_VERIFY(panel->isVisible());
            QTRY_VERIFY(view->property("sampling").toBool());
            window->showMinimized();
            QTRY_VERIFY(!view->property("sampling").toBool());
            window->showNormal();
            QTRY_VERIFY(view->property("sampling").toBool());
            panel->requestActivate();
            QVERIFY(QTest::qWaitForWindowActive(panel));
            QTest::keyClick(panel, Qt::Key_Escape);
            QTRY_VERIFY(!panel->isVisible() && !view->property("sampling").toBool());
            return;
        }
        if (scenario == "groups") {
            window->setProperty("panel", "list");
            layout();
            auto *audio = control("audioHeader");
            auto *sub = control("subtitleHeader");
            QVERIFY(audio && sub && audio->isVisible() && sub->isVisible());
            QCOMPARE(audio->property("count").toInt(), 1);
            QCOMPARE(sub->property("count").toInt(), 2);
            shot("playlist");
            auto *english = control("subtitleTrack3");
            QVERIFY(english && english->isVisible());
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(english));
            QTRY_COMPARE(player->property("selectedSubtitle").toInt(), 3);
            layout();
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(sub));
            QTRY_VERIFY(!sub->property("expanded").toBool());
            QVERIFY(audio->property("expanded").toBool());
            window->setProperty("panel", "comments");
            layout();
            shot("comments");
            auto *keywords = control("blockFilter");
            QVERIFY(keywords && keywords->isVisible());
            keywords->forceActiveFocus();
            QTRY_VERIFY(!window->property("playbackKeys").toBool());
            QTest::keyClick(window.get(), Qt::Key_Space);
            QCOMPARE(player->property("playing").toBool(), false);
            window->setProperty("panel", "");
            QTRY_VERIFY(window->property("playbackKeys").toBool());
            return;
        }
        if (scenario == "subtitles") {
            auto *viewport = control("videoViewport");
            QVERIFY2(viewport, "Video needs its own space above the controls");
            auto *surface = control("videoSurface");
            QVERIFY2(surface, "Keep the decoder's render target independent of the playback bar");
            player->setProperty("playing", true);
            for (const QSize size : {QSize(1060, 670), QSize(680, 440)}) {
                window->resize(size);
                layout();
                QTRY_VERIFY(viewport->height() > 0 && bar->isVisible());
                QVERIFY(viewport->mapToScene(QPointF(0, viewport->height())).y() <= bar->mapToScene({}).y());
                const auto image = surface->mapRectToScene(surface->boundingRect());
                QVERIFY(image.top() >= -0.5 && image.bottom() <= bar->mapToScene({}).y());
                const auto texture = surface->size();
                window->setProperty("controls", false);
                QTRY_VERIFY(!bar->isVisible());
                QCOMPARE(surface->size(), texture);
                QCOMPARE(surface->scale(), 1.);
                window->setProperty("controls", true);
                QTRY_VERIFY(bar->isVisible());
                QCOMPARE(surface->size(), texture);
            }
            auto *subtitles = control("subtitlesButton");
            QVERIFY(subtitles && subtitles->isVisible());
            QVERIFY(QRect(QPoint(), window->size()).contains(center(subtitles)));
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(subtitles));
            auto *popup = window->findChild<QObject *>("subtitleMenu");
            QVERIFY(popup);
            QTRY_VERIFY(popup->property("opened").toBool());
            layout();
            shot("subtitle-menu");
            QVERIFY(!window->property("canHideControls").toBool());
            auto *hide = control("hideSubtitles");
            QVERIFY(hide && hide->isVisible());
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(hide));
            QTRY_COMPARE(player->property("selectedSubtitle").toInt(), 0);
            QTRY_VERIFY(!popup->property("visible").toBool());
            return;
        }
        if (scenario == "timeline") {
            player->setProperty("duration", 125.5);
            QTest::mouseMove(window.get(), center(slider));
            auto *preview = control("previewTime");
            QVERIFY(preview);
            QTRY_VERIFY(preview->isVisible());
            player->setProperty("playing", true);
            QVERIFY(!window->property("canHideControls").toBool());
            shot("timeline");
            QVERIFY(preview->property("text").toString().startsWith("01:02."));
            QCOMPARE(player->property("position").toDouble(), 20.0);
            QTest::mouseMove(window.get(), slider->mapToScene(QPointF(1, 10)).toPoint());
            QTRY_COMPARE(preview->property("text").toString(), "00:00.000");
            QTest::mouseMove(window.get(), slider->mapToScene(QPointF(slider->width()-1, 10)).toPoint());
            QTRY_COMPARE(preview->property("text").toString(), "02:05.500");
            auto *model = window->findChild<DanmakuModel *>();
            QVERIFY(model);
            QVERIFY(model->loadXml(uR"(<i><d p="0.5,1,25,16777215">One</d>
                <d p="1,1,25,16777215">Two</d><d p="1,1,25,16777215">Three</d></i>)"_s));
            auto *wave = control("commentDensity");
            QVERIFY(wave && wave->isVisible());
            const auto clip = profileDir.filePath("preview.y4m");
            QVERIFY(writeTestVideo(clip));
            player->setProperty("duration", 4.);
            player->setProperty("position", 1.);
            player->setProperty("previewSource", clip);
            QTest::mouseMove(window.get(), center(slider));
            auto *frame = control("seekFrame");
            QVERIFY(frame);
            QTRY_VERIFY_WITH_TIMEOUT(frame->isVisible() && frame->property("hasFrame").toBool(), 5000);
            QCOMPARE(player->property("position").toDouble(), 1.);
            shot("preview-frame");
            QTest::mouseMove(window.get(), QPoint(50, 60));
            QTRY_VERIFY(!frame->isVisible() && !frame->property("active").toBool());
            QTRY_VERIFY(window->property("canHideControls").toBool());
            player->setProperty("duration", 0.0);
            QTRY_VERIFY(!preview->isVisible());
            return;
        }
        if (scenario == "customSpeed") {
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(button));
            QTRY_VERIFY(menu->property("opened").toBool());
            layout();
            auto *custom = control("openCustomSpeed");
            QVERIFY(custom && custom->isVisible());
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(custom));
            auto *field = control("speedInput");
            QVERIFY(field);
            QTRY_VERIFY(field->isVisible());
            layout();
            shot("custom-speed");
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(field));
            QTest::keySequence(window.get(), QKeySequence::SelectAll);
            for (const auto key : {Qt::Key_1, Qt::Key_Period, Qt::Key_1, Qt::Key_5, Qt::Key_Return})
                QTest::keyClick(window.get(), key);
            QTRY_COMPARE(player->property("speed").toDouble(), 1.15);
            return;
        }
        if (scenario == "commentClock") {
            auto *model = window->findChild<DanmakuModel *>();
            auto *animation = window->findChild<QObject *>("commentInterpolation");
            auto *layer = window->findChild<QQuickItem *>("danmakuLayer");
            QVERIFY(model && animation && layer);
            const auto running = [animation] { return animation->property("running").toBool(); };
            QVERIFY(model->loadXml(uR"(<i><d p="780,1,25,16777215">Scroll</d>
                <d p="800,5,25,16777215">Top</d><d p="810,6,25,16777215">Reverse</d></i>)"_s));
            player->setProperty("playing", true);
            player->setProperty("position", 781.0);
            QTRY_VERIFY(layer->property("hasScrolling").toBool());
            QVERIFY(!running());
            player->setProperty("position", 781.016);
            QCOMPARE(window->property("clockTime").toDouble(), 781.016);
            player->setProperty("frameRate", 30.0);
            QTRY_VERIFY(running());
            QTRY_VERIFY(window->property("clockTime").toDouble() > 781.016);
            QVERIFY(window->property("clockTime").toDouble() <= 781.016 + 0.12);
            player->setProperty("playing", false);
            QVERIFY(!running());
            player->setProperty("playing", true);
            QTRY_VERIFY(running());
            player->setProperty("speed", 2.0);
            QVERIFY(!running());
            player->setProperty("speed", 1.0);
            player->setProperty("position", 801.0);
            QCOMPARE(model->rowCount(), 1);
            QVERIFY(!running()); // fixed comment
            player->setProperty("position", 809.0);
            QCOMPARE(model->rowCount(), 0);
            QVERIFY(!running());
            player->setProperty("position", 810.0);
            QTRY_VERIFY(running());
            player->setProperty("position", 781.0);
            QTRY_VERIFY(running());
            model->clear();
            QTRY_VERIFY(!running());
            layer->setProperty("mergeEnabled", true);
            layout();
            QSignalSpy resets(model, &QAbstractItemModel::modelReset);
            QSignalSpy counts(model, &DanmakuModel::countChanged);
            const auto send = [&] {
                return QMetaObject::invokeMethod(online, "liveComment", Q_ARG(QString, "burst"));
            };
            for (int i = 0; i < 200; ++i) QVERIFY(send());
            QTRY_COMPARE(model->count(), 200);
            QCOMPARE(model->rowCount(), 1);
            QCOMPARE(model->index(0).data(DanmakuModel::TextRole).toString(), "burst ×200");
            QVERIFY(resets.size() <= 1);
            QCOMPARE(counts.size(), 1);
            QVERIFY(send());
            model->clear();
            QTest::qWait(60);
            QCOMPARE(model->count(), 0);
            return;
        }
        if (scenario != "controls") {
            auto *hub = window->findChild<QObject *>("biliHub");
            QVERIFY(hub);
            auto click = [&](const QString &name) {
                // Model signals run before Qt Quick lays out the newly visible controls.
                QSignalSpy rendered(window.get(), &QQuickWindow::frameSwapped);
                window->update();
                QVERIFY(!rendered.isEmpty() || rendered.wait(3000));
                auto *item = window->findChild<QQuickItem *>(name);
                QVERIFY2(item && item->isVisible() && item->isEnabled() && item->width() > 0, qPrintable(name));
                QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(item));
            };
            auto capture = [&](const QString &name) {
                const auto dir = qEnvironmentVariable("ETHERMPV_TEST_SHOTS");
                if (dir.isEmpty())
                    return;
                QDir().mkpath(dir);
                QTest::qWait(250);
                QVERIFY(window->grabWindow().save(dir + "/" + name + ".png"));
            };
            player->setProperty("title", "");
            QTest::qWait(100);
            capture("home");
            click("biliHome");
            QTRY_VERIFY(hub->property("opened").toBool());
            if (scenario == "restored") {
                QTRY_COMPARE(account.displayName(), u"测试账号"_s);
                QTRY_COMPARE(library.videos().size(), 2);
                QCOMPARE(mock.requests.size(), 2);
                QVERIFY(mock.requests.first().url().path().endsWith("/nav"));
                QVERIFY(mock.requests.last().url().path().endsWith("/rcmd"));
                click("accountTab");
                auto *status = window->findChild<QQuickItem *>("profileStatus");
                QVERIFY(status && status->property("text").toString().contains(u"自动登录"));
                capture("restored");
                click("logoutButton");
                QVERIFY(BiliSessionStore::load().isEmpty());
                return;
            }
            QTRY_VERIFY_WITH_TIMEOUT(!library.busy(), 15000);
            QVERIFY2(!library.videos().isEmpty(), qPrintable(library.error()));
            QVERIFY(!window->property("playbackKeys").toBool());
            auto *grid = window->findChild<QQuickItem *>("biliGrid");
            QVERIFY(grid);
            QTRY_VERIFY(grid->property("count").toInt() > 0);
            QTRY_VERIFY(grid->property("currentItem").value<QQuickItem *>());
            if (scenario == "feed") {
                auto *first = grid->property("currentItem").value<QQuickItem *>();
                auto *poster = first->findChild<QQuickItem *>("poster");
                QVERIFY(poster);
                QTRY_COMPARE_WITH_TIMEOUT(poster->property("status").toInt(), 1, 12000);
                if (qEnvironmentVariableIsSet("ETHERMPV_TEST_SHOTS"))
                    QTest::qWait(2200);
                capture("recommendations");
                window->resize(680, 440);
                capture("recommendations-small");
                click("reloadLibrary");
                QVERIFY(library.busy());
                QTRY_VERIFY_WITH_TIMEOUT(!library.busy(), 15000);
                QVERIFY(library.error().isEmpty() && !library.videos().isEmpty());
                QSignalSpy ready(&resolver, &OnlineResolver::streamReady);
                QSignalSpy failed(&resolver, &OnlineResolver::failed);
                QTRY_VERIFY(grid->property("currentItem").value<QQuickItem *>());
                auto *selected = grid->property("currentItem").value<QQuickItem *>();
                QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(selected));
                QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty() || !failed.isEmpty(), 30000);
                QVERIFY2(!ready.isEmpty(), "Could not resolve recommended video");
                QVERIFY(QUrl(ready.first().first().toString()).isValid());
                QVERIFY(!resolver.qualityTitles().isEmpty());
                QVERIFY(!player->property("title").toString().isEmpty());
                resolver.cancel();
                return;
            }
            window->resize(680, 440);
            QTest::qWait(100);
            if (scenario == "watchLater") {
                auto clickLater = [&] {
                    auto *card = grid->property("currentItem").value<QQuickItem *>();
                    QVERIFY(card);
                    auto *add = card->findChild<QQuickItem *>("addWatchLater");
                    QVERIFY(add && add->isVisible() && add->width() > 0);
                    QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(add));
                };
                clickLater();
                QTRY_COMPARE(hub->property("page").toString(), "account");
                QVERIFY(mock.posts.isEmpty());
                click("watchLaterTab");
                click("libraryAction");
                click("scanButton");
                QTRY_VERIFY(account.signedIn());
                click("feedTab");
                QTRY_VERIFY(!library.busy() && grid->property("currentItem").value<QQuickItem *>());
                QTest::qWait(100);
                clickLater();
                QTRY_COMPARE(library.savedAids().size(), 1);
                clickLater();
                QCOMPARE(mock.posts.size(), 1);
                QVERIFY(hub->property("opened").toBool());
                QVERIFY(window->property("currentSource").toString().isEmpty());
                capture("added");
                click("watchLaterTab");
                QTRY_COMPARE(library.page(), 1);
                capture("watch-later");
                click("nextPage");
                QTRY_COMPARE(library.page(), 2);
                click("previousPage");
                QTRY_COMPARE(library.page(), 1);
                click("reloadLibrary");
                QTRY_VERIFY(!library.busy() && grid->property("currentItem").value<QQuickItem *>());
                QTest::qWait(100);
                auto *card = grid->property("currentItem").value<QQuickItem *>();
                QVERIFY(!card->findChild<QQuickItem *>("addWatchLater")->isVisible());
                QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(card));
                QTRY_VERIFY(!hub->property("visible").toBool());
                QCOMPARE(window->property("currentSource").toString(), "https://www.bilibili.com/video/BV1234567890");
                return;
            }
            click("favoritesTab");
            click("libraryAction");
            QTRY_COMPARE(hub->property("page").toString(), "account");
            capture("login");
            click("scanButton");
            QTRY_VERIFY(!account.qrImage().isEmpty());
            auto *image = window->findChild<QQuickItem *>("loginQr");
            QVERIFY(image);
            QTRY_COMPARE(image->property("status").toInt(), 1);
            capture("test-qr");
            QTRY_VERIFY(account.signedIn());
            capture("profile");
            click("favoritesTab");
            QTRY_VERIFY(!library.busy() && library.page() == 1);
            capture("favorites");
            auto *picker = window->findChild<QQuickItem *>("folderPicker");
            QVERIFY(picker);
            auto *popup = picker->property("popup").value<QObject *>();
            QVERIFY(popup);
            click("folderPicker");
            QTRY_VERIFY(popup->property("opened").toBool());
            QTest::keyClick(window.get(), Qt::Key_Down);
            QTest::keyClick(window.get(), Qt::Key_Return);
            QTRY_VERIFY(!library.busy() && library.folderIndex() == 1);
            QVERIFY(library.videos().isEmpty());
            click("folderPicker");
            QTRY_VERIFY(popup->property("opened").toBool());
            QTest::keyClick(window.get(), Qt::Key_Up);
            QTest::keyClick(window.get(), Qt::Key_Return);
            QTRY_VERIFY(!library.busy() && library.folderIndex() == 0);
            click("nextPage");
            QTRY_COMPARE(library.page(), 2);
            click("accountTab");
            click("logoutButton");
            QVERIFY(!account.signedIn());
            QVERIFY(library.videos().isEmpty() && library.folders().isEmpty());
            click("scanButton");
            QTRY_VERIFY(!account.qrImage().isEmpty());
            click("feedTab");
            QVERIFY(!account.busy() && account.qrImage().isEmpty());
            QTRY_COMPARE(grid->property("count").toInt(), 2);
            auto *card = grid->property("currentItem").value<QQuickItem *>();
            QVERIFY(card);
            QTest::mouseClick(window.get(), Qt::LeftButton, {}, center(card));
            QTRY_VERIFY(!hub->property("visible").toBool());
            QCOMPARE(window->property("currentSource").toString(), "https://www.bilibili.com/video/BV1234567890");
            QCOMPARE(player->property("online").value<QObject *>()->property("resolved").toString(),
                     window->property("currentSource").toString());
            return;
        }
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
        QTest::mouseMove(window.get(), QPoint(50, 60));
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
