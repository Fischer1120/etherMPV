#include "account/BiliAccount.h"
#include "account/BiliLibrary.h"
#include "account/BiliSessionStore.h"
#include "BiliTestNetwork.h"

#include <QNetworkCookieJar>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

using namespace Qt::StringLiterals;

class SessionTest : public QObject
{
    Q_OBJECT
private slots:
    void login()
    {
        BiliTestNetwork network;
        network.expires = "; Max-Age=3600";
        BiliAccount account(network, BiliAccount::Storage::Platform);
        QVERIFY(!account.signedIn());
        account.startLogin();
        QTRY_VERIFY(account.signedIn());
        QVERIFY(account.status().contains(u"自动登录"));
        const auto record = QJsonDocument::fromJson(BiliSessionStore::load()).object();
        const auto expiry = record["expires"].toInteger();
        QVERIFY(qAbs(expiry - QDateTime::currentSecsSinceEpoch() - 3600) < 30);
        QCOMPARE(record["csrfExpires"].toInteger(), expiry);
        QFile file(QSettings().fileName());
        if (file.exists()) {
            QVERIFY(file.open(QIODevice::ReadOnly));
            const auto contents = file.readAll();
            QVERIFY(!contents.contains("test-session-only-12345"));
            QVERIFY(!contents.contains(network.csrf));
        }
    }

    void restore()
    {
        BiliTestNetwork network;
        BiliAccount account(network, BiliAccount::Storage::Platform);
        BiliLibrary library(account, network);
        QVERIFY(account.signedIn());
        QVERIFY(network.requests.isEmpty());
        const auto cookies = network.cookieJar()->cookiesForUrl(QUrl("https://api.bilibili.com/x/player/playurl"));
        QCOMPARE(cookies.size(), 1);
        QCOMPARE(cookies.first().toRawForm(QNetworkCookie::NameAndValueOnly), "SESSDATA=test-session-only-12345");
        QVERIFY(network.cookieJar()->cookiesForUrl(QUrl("https://i0.hdslb.com/bfs/cover.jpg")).isEmpty());
        const auto record = BiliSessionStore::load();
        network.nextResponse = "unavailable";
        account.refreshProfile();
        QTRY_VERIFY(!account.busy());
        QVERIFY(account.signedIn());
        QCOMPARE(BiliSessionStore::load(), record);
        account.refreshProfile();
        QTRY_COMPARE(account.userId(), "12345678901");
        library.loadFolders();
        QTRY_COMPARE(library.folders().size(), 2);
        library.loadRecommendations();
        QTRY_COMPARE(library.videos().size(), 2);
        library.addToWatchLater("3");
        QTRY_VERIFY(library.savedAids().contains("3"));
        QCOMPARE(network.posts, QList<QByteArray>{"aid=3&csrf=" + network.csrf});
        library.loadWatchLater();
        QTRY_VERIFY(!library.busy());
        QVERIFY(!library.videos().isEmpty());
        QCOMPARE(BiliSessionStore::load(), record);
        BiliAccount isolated(network, BiliAccount::Storage::Memory);
        QVERIFY(!isolated.signedIn());
        isolated.logout();
        QCOMPARE(BiliSessionStore::load(), record);
    }

    void logout()
    {
        BiliTestNetwork network;
        BiliAccount account(network, BiliAccount::Storage::Platform);
        QVERIFY(account.signedIn());
        account.refreshProfile();
        account.logout();
        QCoreApplication::processEvents();
        QVERIFY(!account.signedIn());
        QVERIFY(BiliSessionStore::load().isEmpty());
    }

    void empty()
    {
        BiliTestNetwork network;
        BiliAccount account(network, BiliAccount::Storage::Platform);
        QVERIFY(!account.signedIn());
        QVERIFY(!account.addToWatchLater("3"));
        QVERIFY(network.requests.isEmpty());
        QVERIFY(BiliSessionStore::load().isEmpty());
    }

    void sessionOnly()
    {
        BiliTestNetwork network;
        BiliAccount account(network, BiliAccount::Storage::Platform);
        account.startLogin();
        QTRY_VERIFY(account.signedIn());
        const auto record = QJsonDocument::fromJson(BiliSessionStore::load()).object();
        const auto until = record["expires"].toInteger();
        QVERIFY(qAbs(until - QDateTime::currentSecsSinceEpoch() - 30 * 86400) < 30);
        QCOMPARE(record["csrfExpires"].toInteger(), until);
    }

    void revoked()
    {
        BiliTestNetwork network;
        BiliAccount account(network, BiliAccount::Storage::Platform);
        QVERIFY(account.signedIn());
        network.nextResponse = R"({"code":-101})";
        account.refreshProfile();
        QTRY_VERIFY(!account.signedIn());
        QVERIFY(BiliSessionStore::load().isEmpty());
    }

#ifdef Q_OS_WIN
    void unavailable()
    {
        // Make the isolated settings path unwritable without changing filesystem permissions.
        QCoreApplication::setApplicationName(QCoreApplication::applicationName() + "-blocked");
        QVERIFY(QDir().mkpath(QSettings().fileName()));
        BiliTestNetwork network;
        BiliAccount account(network, BiliAccount::Storage::Platform);
        account.startLogin();
        QTRY_VERIFY(account.signedIn());
        QVERIFY(account.status().contains(u"仅在本次运行中有效"));
    }
#endif

    void invalidRecords()
    {
        BiliTestNetwork network;
        for (const auto *bad : {"not JSON", R"({"session":"test-session-only-12345","expires":1})",
                                R"({"session":"test-session-only-12345"})",
                                R"({"session":"test-session-only-12345; blocked","expires":4102444800})"}) {
            QVERIFY(BiliSessionStore::save(bad));
            BiliAccount account(network, BiliAccount::Storage::Platform);
            QVERIFY(!account.signedIn());
            QVERIFY(BiliSessionStore::load().isEmpty());
        }
        // Older Keychain records may not contain the write token.
        QVERIFY(BiliSessionStore::save(R"({"session":"test-session-only-12345","expires":4102444800})"));
        {
            BiliAccount account(network, BiliAccount::Storage::Platform);
            QVERIFY(account.signedIn());
            QVERIFY(!account.addToWatchLater("3"));
            account.logout();
        }
        QVERIFY(BiliSessionStore::save(R"({"session":"test-session-only-12345","expires":4102444800,"csrf":"0123456789abcdef0123456789abcdef","csrfExpires":1})"));
        QSettings().setValue("bilibili/session-storage-disabled", true);
        QVERIFY(BiliSessionStore::load().isEmpty());
        QSettings().remove("bilibili/session-storage-disabled");
        BiliAccount account(network, BiliAccount::Storage::Platform);
        QVERIFY(account.signedIn());
        QVERIFY(!account.addToWatchLater("3"));
        QVERIFY(network.requests.isEmpty());
        account.logout();
        QVERIFY(!BiliSessionStore::save(QByteArray(2049, 'x')));
#ifdef Q_OS_WIN
        QSettings().setValue("bilibili/protected-session", QByteArray("invalid ciphertext"));
        QVERIFY(BiliSessionStore::load().isEmpty());
        QVERIFY(BiliSessionStore::clear());
#endif
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("etherMPVTests");
    if (argc == 4 && app.arguments().at(1) == u"--phase") {
        const auto dir = app.arguments().at(2);
        QCoreApplication::setApplicationName("SessionTest-" + QFileInfo(dir).fileName());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir);
        SessionTest test;
        return QTest::qExec(&test, QStringList{"session_test", app.arguments().at(3)});
    }
#ifndef Q_OS_WIN
    // Use a disposable desktop wallet in CI, never prompt for access to a developer's keychain.
    if (!qEnvironmentVariableIsSet("ETHERMPV_TEST_KEYRING"))
        return 77;
#endif
    QTemporaryDir temp;
    if (!temp.isValid())
        return 1;
    for (const auto *phase : {"login", "restore", "logout", "empty", "sessionOnly",
                              "restore", "revoked", "empty", "invalidRecords", "empty"
#ifdef Q_OS_WIN
                              , "unavailable", "empty"
#endif
                              }) {
        QProcess child;
        child.setProcessChannelMode(QProcess::ForwardedChannels);
        child.start(QCoreApplication::applicationFilePath(), {"--phase", temp.path(), phase});
        if (!child.waitForFinished(20000) || child.exitStatus() != QProcess::NormalExit || child.exitCode() != 0)
            return 1;
    }
    return 0;
}

#include "session_test.moc"
