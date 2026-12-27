#include "PerformanceMonitor.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QScreen>
#include <QWindow>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <ctime>
#include <mpv/client.h>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#include <dxgi1_6.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <wrl/client.h>
#endif

namespace {
constexpr int historySize = 60;

QVariant fromNode(const mpv_node &node)
{
    switch (node.format) {
    case MPV_FORMAT_STRING: return QString::fromUtf8(node.u.string);
    case MPV_FORMAT_INT64: return qlonglong(node.u.int64);
    case MPV_FORMAT_DOUBLE: return node.u.double_;
    case MPV_FORMAT_FLAG: return bool(node.u.flag);
    case MPV_FORMAT_NODE_ARRAY: {
        QVariantList entries;
        for (int i = 0; i < node.u.list->num; ++i)
            entries.append(fromNode(node.u.list->values[i]));
        return entries;
    }
    case MPV_FORMAT_NODE_MAP: {
        QVariantMap entries;
        for (int i = 0; i < node.u.list->num; ++i) {
            const auto key = QString::fromUtf8(node.u.list->keys[i]);
            // vo-passes includes a potentially large raw history per pass.
            if (key != "samples")
                entries.insert(key, fromNode(node.u.list->values[i]));
        }
        return entries;
    }
    default: return {};
    }
}

double number(const QVariant &value, double fallback = -1)
{
    bool ok;
    const double result = value.toDouble(&ok);
    return ok && std::isfinite(result) ? result : fallback;
}

QString joined(QStringList parts, const QString &separator = QStringLiteral(" · "))
{
    parts.removeAll({});
    return parts.join(separator);
}

QString dimensions(int w, int h)
{
    return w > 0 && h > 0 ? QStringLiteral("%1×%2").arg(w).arg(h) : QString();
}

QString colorSpace(const QVariantMap &video)
{
    const auto transfer = video.value("gamma").toString();
    QString range;
    if (transfer == "pq" || transfer == "hlg")
        range = "HDR";
    else if (!transfer.isEmpty() && transfer != "auto" && transfer != "unknown" && transfer != "linear")
        range = "SDR";
    return joined({range, video.value("primaries").toString()}, " ");
}

void signalDetails(const QVariantMap &p, QVariantMap &out)
{
    const auto input = p.value("video-params").toMap();
    const auto target = p.value("video-target-params").toMap();
    const auto dims = p.value("osd-dimensions").toMap();
    const auto width = dims.value("w").toInt(), height = dims.value("h").toInt();
    const double fps = number(p.value("container-fps"));
    const double display = number(p.value("display-fps"));
    if (fps > 0) out["videoNominal"] = fps;
    if (display > 0) out["screenNominal"] = display;
    out["input"] = joined({dimensions(input.value("w").toInt(), input.value("h").toInt()),
                           fps > 0 ? QString::number(fps, 'g', 6) : QString(),
                           p.value("video-format").toString()});
    auto decoder = p.value("hwdec-current").toString();
    if (decoder == "no") decoder = QStringLiteral("软件解码");
    out["decode"] = joined({decoder, input.value("hw-pixelformat", input.value("pixelformat")).toString()});
    const auto canvas = dimensions(width, height);
    if (!canvas.isEmpty()) {
        auto picture = dimensions(width - dims.value("ml").toInt() - dims.value("mr").toInt(),
                                  height - dims.value("mt").toInt() - dims.value("mb").toInt());
        if (picture != canvas)
            picture += QStringLiteral(" (窗口 %1)").arg(canvas);
        out["picture"] = picture.trimmed();
    }
    out["color"] = joined({colorSpace(input), colorSpace(target)}, QStringLiteral(" → "));
    const int bits = p.value("displayBits").toInt();
    out["display"] = joined({display > 0 ? QString::number(display, 'f', 2) + " Hz" : QString(),
                             bits > 0 ? QString::number(bits) + " bit" : QString()});
    if (!input.isEmpty()) out["sync"] = p.value("video-sync");
    const double duration = number(p.value("demuxer-cache-duration"));
    const double speed = number(p.value("cache-speed"));
    out["cache"] = joined({duration >= 0 ? QString::number(duration, 'f', 1) + " s" : QString(),
                           speed >= 0 ? QString::number(speed / 1e6, 'f', 1) + " MB/s" : QString()});
    const auto audio = p.value("audio-params").toMap();
    const auto audioOut = p.value("audio-out-params").toMap();
    out["audio"] = joined({joined({p.value("audio-codec-name").toString(), audio.value("channels").toString()}, " "),
                           joined({audioOut.value("channels").toString(), p.value("current-ao").toString()}, " ")},
                          QStringLiteral(" → "));
}

// Backends provide localized/custom pass descriptions, not stable IDs. Keep
// unknown passes inspectable in the filter group instead of discarding time.
QString passGroup(const QString &desc)
{
    if (desc.contains("deband")) return "deband";
    if (desc.contains("scal") || desc.contains("resampl") || desc.contains("resize")) return "scale";
    if (desc.contains("upload") || desc.contains("input") || desc.contains("read image")
        || desc.contains("merge") || desc.contains("unpack") || desc.contains("map frame")) return "input";
    if (desc.contains("color") || desc.contains("colour") || desc.contains("tone map")
        || desc.contains("dither") || desc.contains("gamma") || desc.contains("lineariz")
        || desc.contains("gamut") || desc.contains("output")) return "color";
    return "filter";
}

void renderPasses(const QVariantMap &p, QVariantMap &out)
{
    const auto passes = p.value("vo-passes").toMap();
    const bool interpolation = p.value("interpolation").toBool();
    const double budget = number(out.value("budgetMs"));
    QVariantMap groups;
    double total = 0, motion = 0;
    bool haveMotion = false;
    // A redraw is a different frame. Never add it to the fresh frame cost.
    for (const auto &type : {"fresh", "motion"}) {
        const bool isMotion = qstrcmp(type, "motion") == 0;
        if (isMotion && !interpolation) continue;
        const auto entries = passes.value(type).toList();
        for (const auto &entry : entries) {
            const auto pass = entry.toMap();
            const double ms = number(pass.value("last")) / 1e6;
            if (ms < 0 || pass.value("count", 1).toInt() <= 0) continue;
            const auto name = pass.value("desc").toString();
            const auto lower = name.toLower();
            const auto key = isMotion ? QStringLiteral("filter") : passGroup(lower);
            auto group = groups.value(key).toMap();
            auto details = group.value("passes").toList();
            details.append(QVariantMap{{"name", name}, {"ms", ms}});
            group["passes"] = details;
            group["ms"] = group.value("ms").toDouble() + ms;
            groups[key] = group;
            total += ms;
            if (interpolation && (isMotion || lower.contains("interpolat") || lower.contains("frame mix")
                                  || lower.contains("blend frames") || lower.contains("temporal scal"))) {
                motion += ms;
                haveMotion = true;
            }
        }
    }
    if (groups.isEmpty()) return;
    out["groups"] = groups;
    out["totalMs"] = total;
    if (budget > 0) {
        out["renderPct"] = 100 * total / budget;
        if (haveMotion) out["interpolationPct"] = 100 * motion / budget;
    }
}

double processTime()
{
#ifdef Q_OS_WIN
    FILETIME start, end, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &start, &end, &kernel, &user))
        return -1;
    auto seconds = [](FILETIME t) {
        return ((quint64(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 1e7;
    };
    return seconds(kernel) + seconds(user);
#else
    const auto cpu = std::clock();
    return cpu == std::clock_t(-1) ? -1 : double(cpu) / CLOCKS_PER_SEC;
#endif
}

#ifdef Q_OS_WIN
using Microsoft::WRL::ComPtr;

class WindowsCounters
{
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER counter = nullptr;
    QPC_TIME lastBlank = 0;
    DWM_FRAME_COUNT lastRefresh = 0;
    HMONITOR monitor = nullptr;
    ComPtr<IDXGIFactory1> factory;
    ComPtr<IDXGIOutput> output;

    void selectOutput(HMONITOR target)
    {
        if (monitor == target && factory && factory->IsCurrent()) return;
        monitor = target;
        lastBlank = 0;
        output.Reset();
        factory.Reset();
        if (!target || FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())))) return;
        ComPtr<IDXGIAdapter1> adapter;
        for (UINT i = 0; SUCCEEDED(factory->EnumAdapters1(i, adapter.ReleaseAndGetAddressOf())); ++i) {
            ComPtr<IDXGIOutput> candidate;
            for (UINT j = 0; SUCCEEDED(adapter->EnumOutputs(j, candidate.ReleaseAndGetAddressOf())); ++j) {
                DXGI_OUTPUT_DESC desc{};
                if (SUCCEEDED(candidate->GetDesc(&desc)) && desc.Monitor == target) {
                    output = candidate;
                    return;
                }
            }
        }
    }
public:
    WindowsCounters()
    {
        if (PdhOpenQueryW(nullptr, 0, &query) == ERROR_SUCCESS)
            PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &counter);
    }

    ~WindowsCounters() { if (query) PdhCloseQuery(query); }

    double gpuUsage()
    {
        if (!counter || PdhCollectQueryData(query) != ERROR_SUCCESS) return -1;
        DWORD bytes = 0, count = 0;
        if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, nullptr) != PDH_MORE_DATA)
            return -1;
        QByteArray buffer(bytes, Qt::Uninitialized);
        auto items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W *>(buffer.data());
        if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, items) != ERROR_SUCCESS)
            return -1;
        const auto prefix = QStringLiteral("pid_%1_").arg(GetCurrentProcessId());
        double busiest = -1;
        for (DWORD i = 0; i < count; ++i) {
            const auto &item = items[i];
            const auto status = item.FmtValue.CStatus;
            if ((status == PDH_CSTATUS_VALID_DATA || status == PDH_CSTATUS_NEW_DATA)
                && QStringView(item.szName).startsWith(prefix, Qt::CaseInsensitive))
                busiest = std::max(busiest, item.FmtValue.doubleValue);
        }
        return busiest;
    }

    // DWM timestamps are global. On a secondary monitor sample that output's
    // vertical blanks on the worker, independently of the video's frame rate.
    double refreshRate(bool primary, const std::atomic_bool &cancelled)
    {
        if (!primary) {
            if (!output || FAILED(output->WaitForVBlank())) return -1;
            QElapsedTimer elapsed;
            elapsed.start();
            int count = 0;
            do {
                if (cancelled || FAILED(output->WaitForVBlank())) return -1;
                ++count;
            } while (count < 16 && elapsed.elapsed() < 60);
            const double hz = 1e9 * count / qMax<qint64>(1, elapsed.nsecsElapsed());
            return count >= 2 && hz >= 10 && hz <= 1000 ? hz : -1;
        }
        DWM_TIMING_INFO info{};
        info.cbSize = sizeof(info);
        LARGE_INTEGER frequency{};
        if (FAILED(DwmGetCompositionTimingInfo(nullptr, &info))
            || !QueryPerformanceFrequency(&frequency)) {
            lastBlank = 0;
            return -1;
        }
        double hz = -1;
        if (lastBlank && info.qpcVBlank > lastBlank && info.cRefresh > lastRefresh)
            hz = double(info.cRefresh - lastRefresh) * frequency.QuadPart / (info.qpcVBlank - lastBlank);
        lastBlank = info.qpcVBlank;
        lastRefresh = info.cRefresh;
        return hz;
    }

    void sampleDisplay(QVariantMap &properties, quintptr target, bool primary, const std::atomic_bool &cancelled)
    {
        selectOutput(reinterpret_cast<HMONITOR>(target));
        ComPtr<IDXGIOutput6> modern;
        DXGI_OUTPUT_DESC1 desc{};
        if (output && SUCCEEDED(output.As(&modern)) && SUCCEEDED(modern->GetDesc1(&desc)))
            properties["displayBits"] = int(desc.BitsPerColor);
        if (number(properties.value("estimated-display-fps")) <= 0 && !properties.value("core-idle", true).toBool()) {
            const auto hz = refreshRate(primary, cancelled);
            if (hz > 0) properties["estimated-display-fps"] = hz;
        }
    }
};
#endif
} // namespace

QVariantMap PerformanceMetrics::sample(const QVariantMap &p)
{
    QVariantMap out;
    signalDetails(p, out);
    for (const auto key : {"cpuPct", "gpuPct"}) {
        const auto pct = number(p.value(key));
        if (pct >= 0) out[key] = qMin(100.0, pct);
    }
    const double now = number(p.value("time-pos"));
    const double rate = number(p.value("speed"), 1);
    const double nominal = number(out.value("videoNominal"));
    const bool running = !p.value("core-idle", true).toBool() && now >= 0 && rate > 0;
    const bool displaySync = p.value("display-sync-active").toBool();
    const auto counter = [&p](const char *key) { return p.value(key, -1).toLongLong(); };
    const auto render = counter("frame-drop-count"), decode = counter("decoder-frame-drop-count");
    if (render >= 0) out["renderDrops"] = render;
    if (decode >= 0) out["decodeDrops"] = decode;
    if (displaySync) {
        if (counter("vo-delayed-frame-count") >= 0) out["delayed"] = counter("vo-delayed-frame-count");
        if (counter("mistimed-frame-count") >= 0) out["mistimed"] = counter("mistimed-frame-count");
    }

    const double interval = now - position;
    const auto entry = p.value("playlist/0/id", p.value("playlist-pos"));
    if (!running || position < 0 || interval < 0 || interval > 2.5 * rate
        || speed != rate || playlist != entry || render < dropped || decode < decoderDropped)
        *this = {};
    if (!running) return out;

    if (nominal > 0) out["budgetMs"] = 1000.0 / (nominal * rate);
    const double video = number(p.value("estimated-vf-fps"));
    const double screen = number(p.value("estimated-display-fps"));
    const double target = number(out.value("screenNominal"));
    if (video > 0) out["videoLive"] = video * rate;
    if (screen > 0) out["screenLive"] = screen;
    if (screen > 0 && target > 0)
        out["missedPct"] = 100 * qMax(0.0, target - screen) / target;
    const auto sync = number(p.value("avsync"), qQNaN());
    if (std::isfinite(sync)) out["avMs"] = 1000 * sync;
    if (position >= 0 && interval > 0 && dropped >= 0 && decoderDropped >= 0 && render >= 0 && decode >= 0) {
        const auto delta = render - dropped + decode - decoderDropped;
        out["dropDelta"] = delta;
        if (nominal > 0) out["dropPct"] = 100 * delta / (nominal * interval);
    }
    position = now;
    speed = rate;
    playlist = entry;
    dropped = render;
    decoderDropped = decode;

    renderPasses(p, out);
    totals.append(number(out.value("totalMs")));
    videos.append(out.value("videoLive"));
    screens.append(out.value("screenLive"));
    if (totals.size() > historySize) {
        totals.removeFirst();
        videos.removeFirst();
        screens.removeFirst();
    }
    if (out.contains("totalMs")) out["peakMs"] = *std::max_element(totals.cbegin(), totals.cend());
    out["videoHistory"] = videos;
    out["screenHistory"] = screens;
    return out;
}

struct PerformanceMonitor::Sampler
{
    std::atomic_bool cancelled = false;
    bool pending = false; // GUI thread only
    PerformanceMetrics metrics;
    QElapsedTimer wall;
    double cpu = -1;
#ifdef Q_OS_WIN
    std::unique_ptr<WindowsCounters> counters;
#endif

    QVariantMap read(mpv_handle *core, double display, bool primary, quintptr target)
    {
        QVariantMap properties;
        // Read on the worker, leaving Player's event queue and playback settings alone.
        for (const auto key : {"core-idle", "playlist-pos", "playlist/0/id", "time-pos", "speed", "container-fps",
                               "estimated-vf-fps", "display-fps", "estimated-display-fps", "avsync",
                               "frame-drop-count", "decoder-frame-drop-count", "display-sync-active",
                               "mistimed-frame-count", "vo-delayed-frame-count", "interpolation",
                               "video-params", "video-target-params", "video-format", "hwdec-current",
                               "osd-dimensions", "video-sync", "demuxer-cache-duration",
                               "cache-speed", "audio-codec-name", "audio-params", "audio-out-params",
                               "current-ao", "vo-passes"}) {
            if (cancelled) return {};
            mpv_node value{};
            if (mpv_get_property(core, key, MPV_FORMAT_NODE, &value) >= 0) {
                properties.insert(key, fromNode(value));
                mpv_free_node_contents(&value);
            }
        }
        if (cancelled) return {};
        if (number(properties.value("display-fps")) <= 0 && display > 0)
            properties["display-fps"] = display;
        const double now = processTime();
        const auto processors = QThread::idealThreadCount();
        if (cpu >= 0 && now >= cpu && wall.isValid() && wall.elapsed() > 0 && processors > 0)
            properties["cpuPct"] = (now - cpu) * 1e11 / (wall.nsecsElapsed() * double(processors));
        wall.start();
        cpu = now;
#ifdef Q_OS_WIN
        if (!counters) counters = std::make_unique<WindowsCounters>();
        properties["gpuPct"] = counters->gpuUsage();
        counters->sampleDisplay(properties, target, primary, cancelled);
#else
        Q_UNUSED(primary)
        Q_UNUSED(target)
#endif
        return metrics.sample(properties);
    }
};

PerformanceMonitor::PerformanceMonitor(mpv_handle *handle, QObject *parent)
    : QObject(parent), core(handle)
{
    pool.setMaxThreadCount(1);
    timer.setInterval(1000);
    connect(&timer, &QTimer::timeout, this, &PerformanceMonitor::request);
}

PerformanceMonitor::~PerformanceMonitor()
{
    if (sampler) sampler->cancelled = true;
    pool.waitForDone(); // Player outlives the monitor and owns the mpv handle.
}

void PerformanceMonitor::setWindow(QWindow *value)
{
    window = value;
}

void PerformanceMonitor::setActive(bool enabled)
{
    if (enabled == active()) return;
    if (enabled && core) {
        sampler = std::make_shared<Sampler>();
        timer.start();
        request();
    } else if (sampler) {
        timer.stop();
        sampler->cancelled = true;
        sampler.reset();
        pool.clear();
        current.clear();
        emit snapshotChanged();
    }
    emit activeChanged();
}

void PerformanceMonitor::request()
{
    if (!sampler || sampler->pending) return;
    // A hidden video window cannot service mpv's render-thread performance requests.
    if (window && (!window->isExposed() || window->visibility() == QWindow::Minimized)) return;
    sampler->pending = true;
    auto *screen = window ? window->screen() : nullptr;
    const double display = screen ? screen->refreshRate() : -1;
    const bool primary = screen && screen == QGuiApplication::primaryScreen();
    quintptr target = 0;
#ifdef Q_OS_WIN
    if (window)
        target = reinterpret_cast<quintptr>(MonitorFromWindow(reinterpret_cast<HWND>(window->winId()), MONITOR_DEFAULTTONULL));
#endif
    pool.start([this, state = sampler, display, primary, target] {
        const auto next = state->read(core, display, primary, target);
        if (state->cancelled) return;
        QMetaObject::invokeMethod(this, [this, state, next] {
            if (state != sampler) return;
            state->pending = false;
            current = next;
            emit snapshotChanged();
        }, Qt::QueuedConnection);
    });
}
