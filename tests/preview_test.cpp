// SPDX-License-Identifier: GPL-3.0-only
#include "SeekPreview.h"

#include "TestVideo.h"
#include <QPainter>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include <clocale>
#include <limits>

namespace {
QColor sample(SeekPreview &preview, QPoint point = QPoint(80, 80))
{
    QImage canvas(160, 160, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    preview.setSize(canvas.size());
    QPainter painter(&canvas);
    preview.paint(&painter);
    painter.end();
    return canvas.pixelColor(point);
}
}

class PreviewTest : public QObject
{
    Q_OBJECT

    QTemporaryDir directory;
    const QString first = directory.filePath(QStringLiteral("clip \u4e00.y4m"));
    const QString second = directory.filePath("inverted.y4m");

private slots:
    void initTestCase()
    {
        std::setlocale(LC_NUMERIC, "C");
        QVERIFY(directory.isValid());
        QVERIFY(writeTestVideo(first, true));
        QVERIFY(writeTestVideo(second, false));
    }

    void paintsTheRequestedFrame()
    {
        SeekPreview preview;
        preview.setSource(first);
        preview.setSeconds(2.25);
        QVERIFY(!preview.hasFrame());
        preview.setActive(true);
        QTRY_VERIFY_WITH_TIMEOUT(preview.hasFrame(), 5000);
        QVERIFY(sample(preview).blue() > 200);
        QCOMPARE(sample(preview, QPoint(80, 3)).alpha(), 0); // preserve 16:9

        preview.setSeconds(1.75);
        QVERIFY(!preview.hasFrame());
        QTRY_VERIFY_WITH_TIMEOUT(preview.hasFrame(), 5000);
        QVERIFY(sample(preview).red() > 200);

        preview.setSeconds(4.0);
        QTRY_VERIFY_WITH_TIMEOUT(preview.hasFrame(), 5000);
        QVERIFY(sample(preview).blue() > 200);
    }

    void dropsStaleRequests()
    {
        SeekPreview preview;
        preview.setSource(first);
        preview.setActive(true);
        QTRY_VERIFY_WITH_TIMEOUT(preview.hasFrame(), 5000);
        QVERIFY(sample(preview).red() > 200);

        QSignalSpy changes(&preview, &SeekPreview::hasFrameChanged);
        for (int i = 0; i < 80; ++i)
            preview.setSeconds(i / 25.0);
        preview.setSource(second);
        QVERIFY(!preview.hasFrame());
        QCOMPARE(sample(preview).alpha(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(preview.hasFrame(), 5000);
        QVERIFY(sample(preview).red() > 200);
        QCOMPARE(changes.size(), 2);

        preview.setSeconds(0);
        preview.setActive(false);
        QTest::qWait(200);
        QVERIFY(!preview.hasFrame());
        preview.setActive(true);
        QTRY_VERIFY_WITH_TIMEOUT(preview.hasFrame(), 5000);
        QVERIFY(sample(preview).blue() > 200);
        preview.setSource({});
        QVERIFY(!preview.hasFrame());
    }

    void previewsSeekableHttpVideo()
    {
        QFile video(first);
        QVERIFY(video.open(QIODevice::ReadOnly));
        const auto body = video.readAll();
        QByteArray requests;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                if (!socket->peek(8192).contains("\r\n\r\n"))
                    return;
                const auto headers = socket->readAll().toLower();
                requests += headers;
                const auto range = headers.indexOf("range: bytes=");
                const auto offset = range < 0 ? 0 : headers.mid(range + 13).split('-').first().toInt();
                const auto size = QByteArray::number(body.size());
                QByteArray reply = range < 0 ? "HTTP/1.1 200 OK\r\n"
                    : "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes " + QByteArray::number(offset)
                        + "-" + QByteArray::number(body.size() - 1) + "/" + size + "\r\n";
                reply += "Connection: close\r\nAccept-Ranges: bytes\r\nContent-Length: "
                    + QByteArray::number(body.size() - offset) + "\r\n\r\n";
                socket->write(reply + body.mid(offset));
                socket->disconnectFromHost();
            });
        });
        SeekPreview preview;
        preview.setSource(QString("http://127.0.0.1:%1/video.y4m?token=test").arg(server.serverPort()));
        preview.setReferrer("https://example.test/watch?private=1#fragment");
        preview.setSeconds(2.25);
        preview.setActive(true);
        QTRY_VERIFY_WITH_TIMEOUT(preview.hasFrame(), 5000);
        QVERIFY(sample(preview).blue() > 200);
        QVERIFY(requests.contains("referer: https://example.test/watch\r\n"));
        QVERIFY(!requests.contains("private=1"));
    }

    void cancelsAnOpeningStream()
    {
        // Accept the TCP request but never answer it.
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        auto preview = std::make_unique<SeekPreview>();
        const auto stalled = QString("http://127.0.0.1:%1/stalled.y4m").arg(server.serverPort());
        preview->setSource(stalled);
        preview->setActive(true);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 3000);
        server.nextPendingConnection();
        preview->setSource(second);
        QTRY_VERIFY_WITH_TIMEOUT(preview->hasFrame(), 3000);
        QVERIFY(sample(*preview).blue() > 200);

        preview->setSource(stalled);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 3000);
        QElapsedTimer timer;
        timer.start();
        preview.reset();
        QVERIFY(timer.elapsed() < 1000);
    }

    void skipsPlaylistsAndInvalidTimes()
    {
        QFile playlist(directory.filePath("indirect.m3u"));
        QVERIFY(playlist.open(QIODevice::WriteOnly));
        playlist.write("#EXTM3U\n" + first.toUtf8() + '\n');
        playlist.close();
        SeekPreview preview;
        preview.setSource(playlist.fileName());
        preview.setActive(true);
        QTest::qWait(300);
        QVERIFY(!preview.hasFrame());
        preview.setSeconds(std::numeric_limits<double>::quiet_NaN());
        preview.setSource(first);
        QTest::qWait(200);
        QVERIFY(!preview.hasFrame());
        preview.setSeconds(0);
        QTRY_VERIFY_WITH_TIMEOUT(preview.hasFrame(), 5000);
        QVERIFY(sample(preview).red() > 200);
    }
};

QTEST_MAIN(PreviewTest)
#include "preview_test.moc"
