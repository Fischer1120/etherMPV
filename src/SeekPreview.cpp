// SPDX-License-Identifier: GPL-3.0-only
#include "SeekPreview.h"

#include <QDeadlineTimer>
#include <QFileInfo>
#include <QPainter>
#include <QThreadPool>
#include <QUrl>
#include <mpv/client.h>

#include <atomic>
#include <cmath>

namespace {
using PreviewHandle = std::unique_ptr<mpv_handle, decltype(&mpv_terminate_destroy)>;

bool webUrl(const QUrl &url)
{
    return url.isValid() && (url.scheme() == "https" || url.scheme() == "http")
        && !url.host().isEmpty() && url.userInfo().isEmpty();
}

PreviewHandle openVideo(const QString &source, const QString &referrer)
{
    PreviewHandle player(nullptr, mpv_terminate_destroy);
    const QUrl url(source, QUrl::StrictMode);
    const bool remote = webUrl(url);
    const QFileInfo file(source);
    if (source.contains(QChar::Null) || (!remote && (!file.isAbsolute() || !file.isFile())))
        return player;
    static const QStringList playlists{"m3u", "m3u8", "pls", "asx", "xspf", "mpd", "cue", "edl"};
    if (playlists.contains(QFileInfo(remote ? url.path() : source).suffix(), Qt::CaseInsensitive))
        return player;

    player.reset(mpv_create());
    if (!player)
        return player;
    auto option = [&](const char *name, const char *value) {
        return mpv_set_option_string(player.get(), name, value) >= 0;
    };
    for (const char *name : {"config", "terminal", "load-scripts", "osc", "ytdl", "load-auto-profiles",
                             "load-console", "load-commands", "load-stats-overlay", "load-positioning",
                             "load-select", "load-context-menu", "input-default-bindings", "input-media-keys",
                             "input-vo-keyboard", "input-terminal", "input-app-events",
                             "audio", "audio-display", "sid", "hwdec", "cache", "cache-on-disk",
                             "resume-playback", "save-position-on-quit", "save-watch-history"})
        option(name, "no");
    option("network-timeout", "2");
    option("vd-lavc-threads", "2");
    option("demuxer-readahead-secs", "0");
    option("demuxer-max-bytes", "8MiB");
    option("demuxer-max-back-bytes", "0");
    option("keep-open", "yes");
    if (remote) {
        const QUrl origin(referrer, QUrl::StrictMode);
        if (webUrl(origin)) {
            option("referrer", origin.toEncoded(QUrl::RemoveQuery | QUrl::RemoveFragment));
            option("user-agent", "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) "
                                 "AppleWebKit/537.36 Chrome/131.0.0.0 Safari/537.36");
        } else {
            option("user-agent", "etherMPV");
        }
    }
    // Only the requested media may be opened. Never expand playlists or load sidecars.
    if (!option("access-references", "no") || !option("autoload-files", "no")
        || !option("pause", "yes") || !option("vo", "null")
        || !option("vf", "lavfi=[scale=320:180:force_original_aspect_ratio=decrease:"
                         "force_divisible_by=2:flags=fast_bilinear:threads=1]")
        || mpv_initialize(player.get()) < 0) {
        player.reset();
        return player;
    }
    const auto path = source.toUtf8();
    const char *load[] = {"loadfile", path.constData(), "replace", nullptr};
    if (mpv_command(player.get(), load) < 0)
        player.reset();
    return player;
}

QImage screenshot(mpv_handle *player)
{
    const char *args[] = {"screenshot-raw", "video", "rgba", nullptr};
    mpv_node result{};
    if (mpv_command_ret(player, args, &result) < 0)
        return {};
    QImage frame;
    if (result.format == MPV_FORMAT_NODE_MAP) {
        const mpv_node_list &map = *result.u.list;
        qint64 w = 0, h = 0, stride = 0;
        const mpv_byte_array *pixels = nullptr;
        for (int i = 0; i < map.num; ++i) {
            const QByteArrayView key(map.keys[i]);
            const auto &value = map.values[i];
            if (key == "data" && value.format == MPV_FORMAT_BYTE_ARRAY)
                pixels = value.u.ba;
            if (value.format == MPV_FORMAT_INT64) {
                if (key == "w") w = value.u.int64;
                if (key == "h") h = value.u.int64;
                if (key == "stride") stride = value.u.int64;
            }
        }
        if (pixels && w > 0 && h > 0 && w <= 320 && h <= 320 && stride >= w * 4
            && size_t(stride) <= pixels->size / size_t(h)) {
            frame = QImage(static_cast<const uchar *>(pixels->data), int(w), int(h), stride,
                           QImage::Format_RGBA8888).copy();
        }
    }
    mpv_free_node_contents(&result);
    return frame;
}
}

// One queue owns the paused player. It is reused across seeks until the pointer
// leaves the timeline or the source changes. No playback handle is shared.
struct SeekPreview::Decoder
{
    Decoder() { queue.setMaxThreadCount(1); }
    QThreadPool queue;
    std::atomic<quint64> request{0};
    std::atomic<quint64> clip{0};
    PreviewHandle player{nullptr, mpv_terminate_destroy};
    bool unavailable = false;

    void reset()
    {
        ++clip;
        queue.start([this] {
            player.reset();
            unavailable = false;
        });
    }

    bool waitForFrame(quint64 currentClip)
    {
        QDeadlineTimer deadline(5000);
        while (clip == currentClip && !deadline.hasExpired()) {
            switch (mpv_wait_event(player.get(), 0.025)->event_id) {
            case MPV_EVENT_PLAYBACK_RESTART:
                return true;
            case MPV_EVENT_END_FILE:
            case MPV_EVENT_SHUTDOWN:
                return false;
            default:
                break;
            }
        }
        return false;
    }

    QImage decode(const QString &source, const QString &referrer, double seconds,
                  quint64 currentClip, quint64 id)
    {
        if (unavailable)
            return {};
        if (!player) {
            player = openVideo(source, referrer);
            int seekable = 0;
            if (!player || !waitForFrame(currentClip)
                || mpv_get_property(player.get(), "seekable", MPV_FORMAT_FLAG, &seekable) < 0
                || !seekable) {
                player.reset();
                // Avoid repeatedly opening a failed URL during one hover.
                unavailable = true;
                return {};
            }
        }
        if (id != request)
            return {};
        const auto time = QByteArray::number(seconds, 'f', 3);
        const char *seek[] = {"seek", time.constData(), "absolute+exact", nullptr};
        if (mpv_command(player.get(), seek) < 0 || !waitForFrame(currentClip)) {
            player.reset();
            return {};
        }
        return id == request ? screenshot(player.get()) : QImage{};
    }
};

SeekPreview::SeekPreview(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_debounce, &QTimer::timeout, this, &SeekPreview::requestFrame);
}

SeekPreview::~SeekPreview()
{
    if (m_decoder) {
        ++m_decoder->request;
        m_decoder->reset();
        m_decoder->queue.waitForDone();
    }
}

void SeekPreview::schedule(bool reset)
{
    m_debounce.stop();
    if (m_decoder) {
        ++m_decoder->request;
        if (reset)
            m_decoder->reset();
    }
    if (hasFrame()) {
        m_frame = {};
        update();
        emit hasFrameChanged();
    }
    if (m_active && !m_source.isEmpty() && std::isfinite(m_seconds) && m_seconds >= 0)
        m_debounce.start();
}

void SeekPreview::requestFrame()
{
    if (!m_decoder)
        m_decoder = std::make_unique<Decoder>();
    auto *decoder = m_decoder.get();
    const auto id = decoder->request.load();
    const auto clip = decoder->clip.load();
    decoder->queue.start([this, decoder, id, clip, source = m_source, referrer = m_referrer, seconds = m_seconds] {
        if (decoder->request != id)
            return;
        const QImage frame = decoder->decode(source, referrer, seconds, clip, id);
        if (frame.isNull())
            return;
        QMetaObject::invokeMethod(this, [this, id, frame] {
            if (m_decoder->request == id) {
                m_frame = frame;
                update();
                emit hasFrameChanged();
            }
        }, Qt::QueuedConnection);
    });
}

void SeekPreview::paint(QPainter *painter)
{
    if (!hasFrame())
        return;
    QRectF target(QPointF(), QSizeF(m_frame.size()).scaled(boundingRect().size(), Qt::KeepAspectRatio));
    target.moveCenter(boundingRect().center());
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawImage(target, m_frame);
}

void SeekPreview::setSource(const QString &source)
{
    if (m_source == source)
        return;
    m_source = source;
    schedule(true);
    emit sourceChanged();
}

void SeekPreview::setReferrer(const QString &referrer)
{
    if (m_referrer == referrer)
        return;
    m_referrer = referrer;
    schedule(true);
    emit referrerChanged();
}

void SeekPreview::setSeconds(double seconds)
{
    if (m_seconds == seconds)
        return;
    m_seconds = seconds;
    schedule(false);
    emit secondsChanged();
}

void SeekPreview::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    schedule(true);
    emit activeChanged();
}
