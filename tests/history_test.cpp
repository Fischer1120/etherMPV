#include "PlaybackHistory.h"

#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

class HistoryTest : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;

    QString touch(const QString &name)
    {
        QFile file(dir.filePath(name));
        if (!file.open(QIODevice::WriteOnly))
            return {};
        return file.fileName();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(dir.isValid());
        QCoreApplication::setOrganizationName("etherMPVTests");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    }
    void init() { QSettings().clear(); }

    void folderOrderAndFileUrls()
    {
        const auto ten = touch("第10集.MKV");
        const auto two = touch("第2集 # %20.mp4");
        const auto one = touch("第1集.webm");
        QVERIFY(!one.isEmpty() && !two.isEmpty() && !ten.isEmpty());
        touch("第3集.srt");
        touch("第5集.xml");
        const auto audio = touch("第9集.mp3");
        QVERIFY(dir.path().size() && QDir(dir.path()).mkdir("第4集.mp4"));
        const auto url = QUrl::fromLocalFile(two).toString(QUrl::FullyEncoded);
        PlaybackHistory history;
        QCOMPARE(history.normalize(url), two);
        QCOMPARE(history.normalize(two), two);
        QSignalSpy ready(&history, &PlaybackHistory::folderReady);
        history.scanFolder(url);
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.first().at(0).toString(), two);
        QCOMPARE(ready.takeFirst().at(1).toStringList(), QStringList({one, two, ten}));
        history.scanFolder(audio);
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.takeFirst().at(1).toStringList(), QStringList{audio});
        for (const auto &source : {dir.filePath("deleted.mp4"), QString("https://video.example/e2.mp4")}) {
            history.scanFolder(source);
            QTRY_COMPARE(ready.size(), 1);
            QVERIFY(ready.takeFirst().at(1).toStringList().isEmpty());
        }
    }

    void newerSelectionWins()
    {
        PlaybackHistory history;
        QSignalSpy ready(&history, &PlaybackHistory::folderReady);
        const auto a = touch("other1.mp4");
        const auto b = touch("other2.mp4");
        history.scanFolder(a);
        history.scanFolder(b);
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.takeFirst().at(0).toString(), b);
        history.scanFolder(a);
        history.cancelScan();
        QVERIFY(!ready.wait(150));
    }

    void keepsSourcePagesSeparateFromFiles()
    {
        const auto path = touch("recent.mkv");
        QSettings().setValue("recent", QStringList{path});
        PlaybackHistory history;
        QCOMPARE(history.localFiles(), QStringList{path});
        history.record(QUrl::fromLocalFile(path).toString());
        history.record("https://www.bilibili.com/video/BV1234567890?p=2&token=private#hint", "第二集");
        history.record("https://video.example/signed?signature=private");
        history.record("https://user:private@video.example/stream");
        history.record("https://video.example/clip.mp4");
        history.record("https://video.example/clip.mp4");
        PlaybackHistory reopened;
        QCOMPARE(reopened.localFiles(), QStringList{path});
        QCOMPARE(reopened.links(), QStringList({"https://video.example/clip.mp4",
                                                "https://www.bilibili.com/video/BV1234567890?p=2"}));
        QCOMPARE(reopened.displayName(reopened.links().last()), "第二集");
        for (const auto &key : QSettings().allKeys())
            QVERIFY(!QSettings().value(key).toStringList().join(',').contains("private"));
    }

    void restoresOnlyMatchingAttachments()
    {
        const auto a = touch("film A.mp4");
        const auto b = touch("film B.mp4");
        const auto xml = touch("comments #2.xml");
        const auto sub = touch("字幕 #2.srt");
        {
            PlaybackHistory history;
            history.record(a);
            history.rememberSubtitle(a, 3, sub);
            history.rememberDanmaku(a, QUrl::fromLocalFile(xml));
            history.rememberSubtitle(b, 0, {});
        }
        PlaybackHistory reopened;
        QCOMPARE(reopened.danmakuFile(a), QUrl::fromLocalFile(xml));
        QVERIFY(reopened.danmakuFile(b).isEmpty());
        QCOMPARE(reopened.subtitle(a).file, sub);
        QCOMPARE(reopened.subtitle(b).id, 0); // explicitly hidden
        QVERIFY(QFile::remove(sub));
        QVERIFY(QFile::remove(xml));
        QVERIFY(reopened.danmakuFile(a).isEmpty());
        QCOMPARE(reopened.subtitle(a).id, -1); // a missing external id must never select an unrelated track
        reopened.rememberSubtitle(a, 2, {});
        QCOMPARE(PlaybackHistory().subtitle(a).id, 2);
        QVERIFY(PlaybackHistory().subtitle(a).file.isEmpty());
        const auto replacement = touch("replacement.xml");
        reopened.rememberDanmaku(a, QUrl::fromLocalFile(replacement));
        reopened.rememberDanmaku(a, {});
        QVERIFY(PlaybackHistory().danmakuFile(a).isEmpty());
    }

    void benchmarkDoesNotReadOrWriteHistory()
    {
        PlaybackHistory normal;
        const auto path = touch("normal.mp4");
        normal.record(path);
        normal.rememberSubtitle(path, 1, {});
        PlaybackHistory isolated(false);
        QVERIFY(isolated.localFiles().isEmpty());
        QCOMPARE(isolated.subtitle(path).id, -1);
        isolated.record(touch("other.mp4"));
        isolated.rememberSubtitle(path, 0, {});
        QCOMPARE(PlaybackHistory().localFiles(), QStringList{path});
        QCOMPARE(PlaybackHistory().subtitle(path).id, 1);
    }
};

QTEST_GUILESS_MAIN(HistoryTest)
#include "history_test.moc"
