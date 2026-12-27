#include "PlaybackHistory.h"

#include <QCollator>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFuture>
#include <QPromise>
#include <QSettings>
#include <QSet>
#include <QThreadPool>
#include <QUrlQuery>
#include <algorithm>
#include <utility>

namespace {
QString digest(const QString &source)
{
    return QString::fromLatin1(QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString entry(const QString &source)
{
    return "media/" + digest(source) + '/';
}

bool isVideo(const QFileInfo &file)
{
    static const QSet<QString> formats = {
        "3gp", "3g2", "asf", "avi", "divx", "dv", "f4v", "flv", "h264", "h265", "hevc",
        "m2t", "m2ts", "m2v", "m4v", "mkv", "mov", "mp4", "mpe", "mpeg", "mpg", "mts",
        "mxf", "ogm", "ogv", "qt", "rm", "rmvb", "ts", "vob", "webm", "wmv", "y4m"
    };
    return formats.contains(file.suffix().toLower());
}
}

PlaybackHistory::PlaybackHistory(bool enabled) : enabled(enabled)
{
    if (enabled) {
        QSettings settings;
        files = settings.value("recent").toStringList();
        pages = settings.value("recentLinks").toStringList();
    }
}

QString PlaybackHistory::normalize(const QString &source) const
{
    const auto text = source.trimmed();
    if (QDir::isAbsolutePath(text))
        return QDir::cleanPath(text);
    const QUrl url(text);
    if (url.isLocalFile())
        return QFileInfo(url.toLocalFile()).absoluteFilePath();
    if (url.isRelative() && QFileInfo(text).isFile())
        return QFileInfo(text).absoluteFilePath();
    return text;
}

QString PlaybackHistory::identity(const QString &source) const
{
    if (!enabled || source.isEmpty())
        return {};
    const auto path = normalize(source);
    if (QDir::isAbsolutePath(path))
        return path;
    // Only keep the page the user can open again. Resolved CDN addresses,
    // credentials, tracking parameters and signed queries don't belong in settings.
    QUrl page(path, QUrl::StrictMode);
    if (!page.isValid() || (page.scheme() != "https" && page.scheme() != "http")
        || page.host().isEmpty() || !page.userInfo().isEmpty())
        return {};
    if (page.hasQuery()) {
        const auto host = page.host();
        const bool bili = host == "bilibili.com" || host.endsWith(".bilibili.com");
        if (!bili && host != "b23.tv" && host != "bili2233.cn" && host != "douyu.com"
            && !host.endsWith(".douyu.com") && host != "douyutv.com" && !host.endsWith(".douyutv.com"))
            return {};
        int part = QUrlQuery(page).queryItemValue("p").toInt();
        page.setQuery(bili && part > 0 ? "p=" + QString::number(part) : QString());
    }
    page.setFragment({});
    return page.toString(QUrl::FullyEncoded);
}

QUrl PlaybackHistory::localUrl(const QString &source) const
{
    const auto file = normalize(source);
    return QDir::isAbsolutePath(file) ? QUrl::fromLocalFile(file) : QUrl();
}

void PlaybackHistory::record(const QString &source, const QString &title)
{
    const auto key = identity(source);
    if (key.isEmpty())
        return;
    const bool local = QDir::isAbsolutePath(key);
    auto &items = local ? files : pages;
    QSettings settings;
    if (!local && !title.isEmpty())
        settings.setValue(entry(key) + "title", title);
    items.removeAll(key);
    items.prepend(key);
    while (items.size() > 12)
        settings.remove(entry(items.takeLast()));
    settings.setValue(local ? "recent" : "recentLinks", items);
    emit changed();
}

void PlaybackHistory::clearRecent(bool local)
{
    if (local) cancelScan();
    auto &items = local ? files : pages;
    QSettings settings;
    for (const auto &source : std::as_const(items)) {
        settings.remove(entry(source));
        if (local)
            settings.remove("position/" + digest(source));
    }
    items.clear();
    if (enabled)
        settings.remove(local ? "recent" : "recentLinks");
    emit changed();
}

QString PlaybackHistory::displayName(const QString &source) const
{
    if (QDir::isAbsolutePath(source))
        return QFileInfo(source).fileName();
    return enabled && pages.contains(source) ? QSettings().value(entry(source) + "title", source).toString() : source;
}

static QStringList folderVideos(const QString &path)
{
    const QFileInfo selected(path);
    if (!QDir::isAbsolutePath(path) || !selected.isFile() || !selected.isReadable())
        return {};
    if (!isVideo(selected))
        return {path};
    const QDir dir = selected.absoluteDir();
    QStringList names;
    for (const auto &file : dir.entryInfoList(QDir::Files | QDir::Readable, QDir::NoSort)) {
        if (isVideo(file))
            names.append(file.fileName());
    }
    QCollator order(QLocale::system().language() == QLocale::C ? QLocale(QLocale::English) : QLocale::system());
    order.setNumericMode(true);
    order.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(names.begin(), names.end(), [&](const QString &a, const QString &b) {
        const int result = order.compare(a, b);
        return result ? result < 0 : a < b;
    });
    for (auto &name : names) {
#ifdef Q_OS_WIN
        // Preserve the spelling of the selected path in the queue and its history key.
        if (name.compare(selected.fileName(), Qt::CaseInsensitive) == 0) {
            name = path;
            continue;
        }
#endif
        name = dir.absoluteFilePath(name);
    }
    return names;
}

void PlaybackHistory::scanFolder(const QString &source)
{
    const auto path = normalize(source);
    const auto id = ++scanId;
    QPromise<QStringList> scan;
    scan.start();
    scan.future().then(this, [this, id, path](const QStringList &files) {
        if (id == scanId) emit folderReady(path, files);
    });
    // A network folder or thousands of episodes must not block input or playback.
    QThreadPool::globalInstance()->start([path, scan = std::move(scan)]() mutable {
        scan.addResult(folderVideos(path));
        scan.finish();
    });
}

double PlaybackHistory::position(const QString &file) const
{
    return enabled && !file.isEmpty() ? QSettings().value("position/" + digest(file)).toDouble() : 0;
}

void PlaybackHistory::savePosition(const QString &file, double seconds)
{
    if (!enabled || file.isEmpty())
        return;
    const auto key = "position/" + digest(file); // compatible with 0.1.0
    if (seconds > 0)
        QSettings().setValue(key, seconds);
    else
        QSettings().remove(key);
}

PlaybackHistory::Subtitle PlaybackHistory::subtitle(const QString &source) const
{
    const auto key = identity(source);
    if (key.isEmpty())
        return {};
    QSettings settings;
    const auto prefix = entry(key);
    const auto file = settings.value(prefix + "subtitleFile").toString();
    if (!file.isEmpty() && !QFileInfo(file).isFile())
        return {};
    return {settings.value(prefix + "sid", -1).toInt(), file};
}

void PlaybackHistory::rememberSubtitle(const QString &source, int id, const QString &file)
{
    const auto key = identity(source);
    if (key.isEmpty() || id < 0)
        return;
    QSettings settings;
    const auto prefix = entry(key);
    settings.setValue(prefix + "sid", id);
    if (file.isEmpty() || !id)
        settings.remove(prefix + "subtitleFile");
    else
        settings.setValue(prefix + "subtitleFile", file);
}

QUrl PlaybackHistory::danmakuFile(const QString &source) const
{
    const auto key = identity(source);
    if (key.isEmpty())
        return {};
    const auto file = QSettings().value(entry(key) + "comments").toString();
    return !file.isEmpty() && QFileInfo(file).isFile() ? QUrl::fromLocalFile(file) : QUrl();
}

void PlaybackHistory::rememberDanmaku(const QString &source, const QUrl &url)
{
    const auto key = identity(source);
    if (key.isEmpty())
        return;
    const auto path = entry(key) + "comments";
    if (url.isEmpty())
        QSettings().remove(path);
    else if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile())
        QSettings().setValue(path, url.toLocalFile());
}
