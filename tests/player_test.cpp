#include "Player.h"
#include "TestVideo.h"

#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <clocale>

class PlayerTest : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;

    void createFile(const QString &name, const QByteArray &data)
    {
        QFile file(dir.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(data), data.size());
    }

private slots:
    void initTestCase()
    {
        // smoke-mac.sh runs CTest under the playback benchmark environment.
        // These tests need history enabled, isolated in the temporary settings below.
        qunsetenv("MPVDESKTOP_BENCH");
        std::setlocale(LC_NUMERIC, "C");
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("etherMPVTests");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QVERIFY(dir.isValid());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        QVERIFY(writeTestVideo(dir.filePath("视频 #1.y4m"), true, 30));
        QVERIFY(writeTestVideo(dir.filePath("next.y4m"), false, 30));
        createFile("English.srt", "1\n00:00:00,000 --> 00:00:15,000\nSubtitle\n");
        createFile("中文.srt", "1\n00:00:00,000 --> 00:00:15,000\n字幕\n");
    }

    void embeddedTracksSurviveReopen()
    {
        const auto ffmpeg = QStandardPaths::findExecutable("ffmpeg");
        if (ffmpeg.isEmpty()) QSKIP("Install ffmpeg to run the embedded track test");
        const auto video = dir.filePath("two tracks.mkv");
        QCOMPARE(QProcess::execute(ffmpeg, {
            "-nostdin", "-v", "error", "-i", dir.filePath("视频 #1.y4m"),
            "-f", "lavfi", "-i", "anullsrc=r=8000:cl=mono:d=30",
            "-i", dir.filePath("English.srt"), "-i", dir.filePath("中文.srt"),
            "-map", "0:v", "-map", "1:a", "-map", "1:a", "-map", "2:s", "-map", "3:s",
            "-c:v", "ffv1", "-c:a", "pcm_s16le", "-c:s", "srt",
            "-metadata:s:s:0", "language=eng", "-metadata:s:s:1", "language=zho",
            "-disposition:s:0", "default", "-disposition:a:0", "default", video
        }), 0);
        const auto next = dir.filePath("next.y4m");
        for (int expected : {-1, 2, 0}) {
            Player player(true);
            QVERIFY(mpv_set_property_string(player.handle(), "vo", "null") >= 0);
            QVERIFY(mpv_set_property_string(player.handle(), "ao", "null") >= 0);
            QVERIFY(mpv_set_property_string(player.handle(), "hwdec", "no") >= 0);
            QVERIFY(mpv_set_property_string(player.handle(), "sub-auto", "no") >= 0);
            QVERIFY(mpv_set_property_string(player.handle(), "slang", "eng") >= 0);
            player.renderReady("sw", false, false);
            player.open(video);
            QTRY_COMPARE(player.audioTracks().size(), 2);
            QTRY_COMPARE(player.subtitleTracks().size(), 2);
            QTRY_COMPARE(player.selectedSubtitle(), expected < 0 ? 1 : expected);
            QTRY_COMPARE(player.selectedAudio(), 1);
            if (expected < 0) {
                player.selectAudio(2);
                QTRY_COMPARE(player.selectedAudio(), 2);
                QCOMPARE(player.selectedSubtitle(), 1);
                player.selectSubtitle(2);
                QTRY_COMPARE(player.selectedSubtitle(), 2);
                QCOMPARE(player.selectedAudio(), 2);
                player.open(next);
                QTRY_VERIFY(player.playing());
                QVERIFY(player.audioTracks().isEmpty() && player.subtitleTracks().isEmpty());
            } else if (expected == 2) {
                player.selectSubtitle(0);
                QTRY_COMPARE(player.selectedSubtitle(), 0);
            }
        }
    }

    void resumeAndSwitchTracks()
    {
        Player player(true);
        // Keep the real demuxer, decoder and track selection without opening a window.
        QVERIFY(mpv_set_property_string(player.handle(), "vo", "null") >= 0);
        QVERIFY(mpv_set_property_string(player.handle(), "hwdec", "no") >= 0);
        QVERIFY(mpv_set_property_string(player.handle(), "sub-auto", "no") >= 0);
        const auto first = dir.filePath("视频 #1.y4m");
        const auto next = dir.filePath("next.y4m");
        const auto en = QUrl::fromLocalFile(dir.filePath("English.srt"));
        const auto zh = QUrl::fromLocalFile(dir.filePath("中文.srt"));
        player.open(QUrl::fromLocalFile(first).toString(QUrl::FullyEncoded));
        player.addSubtitle(en);
        player.renderReady("sw", false, false);
        QTRY_VERIFY(player.playing());
        QTRY_COMPARE(player.displayAspect(), 16.0 / 9.0);
        QTRY_COMPARE(player.subtitleTracks().size(), 1);
        QVERIFY(player.audioTracks().isEmpty());
        QTRY_COMPARE(player.selectedSubtitle(), 1);
        player.addSubtitle(zh);
        QTRY_COMPARE(player.selectedSubtitle(), 2);
        QTRY_COMPARE(player.history()->subtitle(first).file, zh.toLocalFile());
        player.selectSubtitle(1);
        QCOMPARE(player.history()->subtitle(first).file, en.toLocalFile());
        QTRY_COMPARE(player.selectedSubtitle(), 1);
        QCOMPARE(player.history()->subtitle(first).file, en.toLocalFile());
        player.setSpeed(1.15);
        QTRY_COMPARE(player.speed(), 1.15);
        player.seek(9);
        QTRY_VERIFY(player.position() >= 8.9);
        player.open(next);
        QTRY_VERIFY(player.playing());
        QCOMPARE(player.selectedSubtitle(), 0);
        QVERIFY(player.subtitleTracks().isEmpty());
        player.open(first);
        QTRY_VERIFY(player.playing() && player.position() >= 8.9);
        QTRY_COMPARE(player.selectedSubtitle(), 1);
        QCOMPARE(player.subtitleTracks().first().toMap().value("file").toString(), en.toLocalFile());
        player.selectSubtitle(0);
        QTRY_COMPARE(player.selectedSubtitle(), 0);
        player.open(next);
        player.open(first);
        QTRY_VERIFY(player.playing());
        QTRY_COMPARE(player.history()->localFiles().first(), first);
        QCOMPARE(player.history()->subtitle(first).id, 0);
        QCOMPARE(player.selectedSubtitle(), 0);
        QSignalSpy closed(&player, &Player::stoppedForClose);
        QVERIFY(!player.prepareClose());
        QTRY_COMPARE(closed.size(), 1);
    }
};

QTEST_GUILESS_MAIN(PlayerTest)
#include "player_test.moc"
