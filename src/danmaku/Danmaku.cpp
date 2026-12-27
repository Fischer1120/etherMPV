// SPDX-License-Identifier: GPL-3.0-only
// Contains code adapted from KikoPlay. See NOTICE for the original project and files.
#include "Danmaku.h"

#include <QFile>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStringDecoder>
#include <QThreadPool>
#include <QTimer>
#include <QXmlStreamReader>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace {
constexpr qsizetype maximumXmlSize = 24 * 1024 * 1024;
constexpr qsizetype maximumComments = 200'000;
constexpr qsizetype maximumLiveComments = 256;
constexpr qsizetype maximumTextLength = 512;
constexpr qsizetype maximumRuleBytes = 64 * 1024;
constexpr qsizetype maximumRules = 1024;
constexpr int maximumVisible = 96;
constexpr qreal maximumTime = 365 * 24 * 60 * 60;
constexpr qreal fixedLifetime = 5.0;
constexpr qreal scrollingLifetime = 7.5;
constexpr qreal horizontalGap = 6.0;
constexpr qreal verticalGap = 3.0;

// Adapted from KikoPlay's DanmuDedupKey. Keep subshade changes from bypassing deduplication.
struct DanmuDedupKey {
    qint64 time;
    QString text;
    int type;
    int color;
    int fontSize;

    DanmuDedupKey(qint64 time, const QString &text, int type, QRgb rgb, int fontSize)
        : time(time), text(text), type(type), fontSize(fontSize)
    {
        const int r = ((rgb >> 16) & 0xff) / 10;
        const int g = ((rgb >> 8) & 0xff) / 10;
        const int b = (rgb & 0xff) / 10;
        color = (r << 16) | (g << 8) | b;
    }

    bool operator==(const DanmuDedupKey &) const = default;
};

size_t qHash(const DanmuDedupKey &key, size_t seed = 0)
{
    return qHashMulti(seed, key.time, key.text, key.type, key.color, key.fontSize);
}

// Adapted from KikoPlay's RollLayout::isCollided. Both objects move left in
// this coordinate system. The right edge of the first object exits at t1.
bool rollingCollision(qreal s1, qreal s2, qreal x1w, qreal x2)
{
    if (x1w > x2)
        return true;
    if (s2 <= s1)
        return false;
    const qreal t1 = x1w / s1;
    const qreal t2 = (x2 - x1w) / (s2 - s1);
    return t2 < t1;
}

QString commentText(const QString &text)
{
    QString result = text.simplified();
    if (result.size() <= maximumTextLength)
        return result;
    result.truncate(maximumTextLength - 1);
    if (result.back().isHighSurrogate())
        result.chop(1);
    return result + QChar(u'…');
}

qreal limited(qreal value, qreal minimum, qreal maximum, qreal fallback)
{
    return std::isfinite(value) ? std::clamp(value, minimum, maximum) : fallback;
}

QStringList keywords(const QString &rules)
{
    static const QRegularExpression separators(QStringLiteral("[,;，；、\\r\\n]"));
    QStringList terms;
    QSet<QString> seen;
    for (const auto &part : rules.split(separators, Qt::SkipEmptyParts)) {
        const QString term = part.trimmed();
        const QString key = term.toCaseFolded();
        if (!term.isEmpty() && !seen.contains(key)) {
            seen.insert(key);
            terms.append(term);
        }
    }
    return terms;
}

void cancelJob(QFutureWatcherBase *watcher)
{
    if (watcher) {
        watcher->disconnect();
        watcher->cancel();
        watcher->deleteLater();
    }
}
} // namespace

DanmakuModel::DanmakuModel(QObject *parent)
    : QAbstractListModel(parent),
      m_defaultFontFamily(QFontDatabase::systemFont(QFontDatabase::GeneralFont).family()),
      m_font(m_defaultFontFamily)
{
    m_font.setBold(true);
}

DanmakuModel::~DanmakuModel()
{
    cancelJob(m_load);
    cancelJob(m_refresh);
}

int DanmakuModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_displayed.size());
}

QVariant DanmakuModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_displayed.size())
        return {};

    const auto &item = m_displayed.at(index.row());
    switch (role) {
    case TextRole: return item.text;
    case ColorRole: return item.color;
    case PixelSizeRole: return item.pixelSize;
    case YRole: return item.y;
    case StartRole: return item.start;
    case StartXRole: return item.startX;
    case VelocityRole: return item.velocity;
    default: return {};
    }
}

QHash<int, QByteArray> DanmakuModel::roleNames() const
{
    return {{TextRole, "commentText"}, {ColorRole, "commentColor"}, {PixelSizeRole, "commentPixelSize"},
            {YRole, "commentY"}, {StartRole, "commentStart"}, {StartXRole, "commentStartX"},
            {VelocityRole, "commentVelocity"}};
}

int DanmakuModel::count() const
{
    return static_cast<int>(m_fileComments.size() + m_liveComments.size());
}

bool DanmakuModel::load(const QUrl &source)
{
    cancelLoad();
    auto document = readFile(source, nullptr);
    document.schedule = schedule(document.comments, m_filters, nullptr);
    return install(std::move(document));
}

bool DanmakuModel::loadXml(const QString &xml)
{
    cancelLoad();
    auto document = readXml(xml, nullptr);
    document.schedule = schedule(document.comments, m_filters, nullptr);
    return install(std::move(document));
}

void DanmakuModel::loadAsync(const QUrl &source)
{
    prepareAsync(source, [source](const Job *job) { return readFile(source, job); });
}

void DanmakuModel::loadXmlAsync(const QByteArray &xml)
{
    prepareAsync(QUrl(), [xml](const Job *job) -> Document {
        if (xml.size() > maximumXmlSize)
            return {{}, {}, tr("弹幕文件大小不能超过 24 MB。")};
        QXmlStreamReader reader(xml);
        return parseXml(reader, job);
    });
}

void DanmakuModel::cancelLoad()
{
    if (m_load) {
        cancelJob(std::exchange(m_load, nullptr));
        emit loadingChanged();
    }
}

// A source (including an empty URL for inline XML) denotes a new load. A filter
// change can independently rebuild the current file while its replacement loads.
void DanmakuModel::prepareAsync(const std::optional<QUrl> &source, Reader read)
{
    auto &active = source ? m_load : m_refresh;
    const bool starting = source && !active;
    cancelJob(active);
    auto *watcher = new QFutureWatcher<Document>(this);
    active = watcher;
    const Filters filters = m_filters;
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, filters, source] {
        auto document = watcher->future().takeResult();
        if (document.error.isEmpty() && filters != m_filters) {
            // Settings changed during XML parsing. Reuse the parsed data and
            // never publish rows prepared with the obsolete configuration.
            prepareAsync(source, [comments = std::move(document.comments)](const Job *) {
                return Document{comments, {}, {}};
            });
            return;
        }
        watcher->deleteLater();
        if (source) {
            m_load = nullptr;
            const auto error = document.error;
            const bool success = install(std::move(document));
            emit loadingChanged();
            emit loadFinished(*source, success, error);
        } else {
            m_refresh = nullptr;
            m_fileSchedule = std::move(document.schedule);
            resync();
        }
    });
    Job job;
    job.start();
    watcher->setFuture(job.future());
    QThreadPool::globalInstance()->start([job = std::move(job), read = std::move(read), filters]() mutable {
        if (!job.isCanceled()) {
            Document document = read(&job);
            if (!job.isCanceled() && document.error.isEmpty())
                document.schedule = schedule(document.comments, filters, &job);
            if (!job.isCanceled())
                job.addResult(std::move(document));
        }
        job.finish();
    });
    if (starting)
        emit loadingChanged();
}

DanmakuModel::Document DanmakuModel::readFile(const QUrl &source, const Job *job)
{
    QString path;
    if (source.isLocalFile())
        path = source.toLocalFile();
    else if (source.scheme() == QLatin1String("qrc"))
        path = QLatin1Char(':') + source.path();
    else if (source.isRelative() && source.scheme().isEmpty())
        path = source.path();

    if (path.isEmpty())
        return {{}, {}, tr("请选择本地 XML 弹幕文件。")};

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {{}, {}, tr("无法打开弹幕文件（%1）。").arg(file.errorString())};
    if (file.size() > maximumXmlSize)
        return {{}, {}, tr("弹幕文件大小不能超过 24 MB。")};

    QXmlStreamReader reader(&file);
    return parseXml(reader, job);
}

DanmakuModel::Document DanmakuModel::readXml(const QString &xml, const Job *job)
{
    if (xml.size() > maximumXmlSize)
        return {{}, {}, tr("弹幕 XML 文本过长。")};
    QXmlStreamReader reader(xml);
    return parseXml(reader, job);
}

DanmakuModel::Document DanmakuModel::parseXml(QXmlStreamReader &reader, const Job *job)
{
    QList<Comment> comments;
    QSet<DanmuDedupKey> unique;
    bool seenRoot = false;

    while (!reader.atEnd()) {
        if (job && job->isCanceled())
            return {};
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::DTD) {
            reader.raiseError(tr("弹幕 XML 不能包含文档类型声明。"));
            break;
        }
        if (token != QXmlStreamReader::StartElement)
            continue;
        if (!seenRoot) {
            if (reader.name() != u"i") {
                reader.raiseError(tr("请使用哔哩哔哩格式的 XML 弹幕文件。"));
                break;
            }
            seenRoot = true;
            continue;
        }
        if (reader.name() != u"d") {
            reader.skipCurrentElement();
            continue;
        }

        // Bilibili field order adapted from KikoPlay's LocalProvider::LoadXmlDanmuFile.
        const auto attributes = reader.attributes();
        auto fields = attributes.value(u"p");
        const auto takeField = [&fields]() {
            const auto comma = fields.indexOf(u',');
            if (comma < 0)
                return std::exchange(fields, QStringView());
            const auto part = fields.first(comma);
            fields = fields.sliced(comma + 1);
            return part;
        };
        const auto timeField = takeField();
        const auto modeField = takeField();
        const auto sizeField = takeField();
        const auto colorField = takeField();
        const QString text = commentText(reader.readElementText());
        if (colorField.isNull() || text.isEmpty())
            continue;

        bool hasTime = false;
        const double seconds = timeField.toDouble(&hasTime);
        if (!hasTime || !std::isfinite(seconds) || seconds < 0 || seconds > maximumTime)
            continue;

        Mode mode = Mode::Scroll;
        switch (modeField.toInt()) {
        case 1:
        case 2:
        case 3: break;
        case 4: mode = Mode::Bottom; break;
        case 5: mode = Mode::Top; break;
        case 6: mode = Mode::Reverse; break;
        default: continue;
        }

        bool hasColor = false;
        const uint value = colorField.toUInt(&hasColor);
        const uint color = hasColor && value <= 0xffffff ? value : 0xffffff;
        const int size = sizeField.toInt();
        const int fontSize = size > 0 ? std::clamp(size, 12, 50) : 25;
        const auto timeMs = qRound64(seconds * 1000);
        const DanmuDedupKey key(timeMs, text, int(mode), color, fontSize);
        if (unique.contains(key))
            continue;
        if (comments.size() >= maximumComments) {
            reader.raiseError(tr("去重后的弹幕数量不能超过 20 万条。"));
            break;
        }

        unique.insert(key);
        comments.append({timeMs, text, mode, color, fontSize});
    }

    if (reader.hasError())
        return {{}, {}, tr("弹幕 XML 第 %1 行有误（%2）。").arg(reader.lineNumber()).arg(reader.errorString())};

    unique.clear();
    std::stable_sort(comments.begin(), comments.end(), [](const auto &first, const auto &second) {
        return first.timeMs < second.timeMs;
    });
    return {std::move(comments), {}, {}};
}

bool DanmakuModel::install(Document document)
{
    if (!document.error.isEmpty()) {
        setError(document.error);
        return false;
    }
    cancelJob(std::exchange(m_refresh, nullptr));
    const int previousCount = count();
    m_fileComments = std::move(document.comments);
    m_fileSchedule = std::move(document.schedule);
    resync();
    if (previousCount != count())
        emit countChanged();
    emit densityChanged();
    setError({});
    return true;
}

QString DanmakuModel::importRules(const QUrl &source)
{
    QFile file(source.toLocalFile());
    if (!source.isLocalFile() || !file.open(QIODevice::ReadOnly)) {
        setError(tr("无法打开本地弹幕关键词文件。"));
        return {};
    }
    const auto data = file.read(maximumRuleBytes + 1);
    if (file.error() != QFile::NoError || data.size() > maximumRuleBytes) {
        setError(tr("无法读取关键词文件，文件大小不能超过 64 KB。"));
        return {};
    }
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString text = decoder(data);
    if (decoder.hasError() || text.contains(QChar::Null)) {
        setError(tr("请使用 UTF-8 纯文本关键词文件。"));
        return {};
    }
    const auto terms = keywords(text);
    if (terms.size() > maximumRules) {
        setError(tr("最多支持 1024 个屏蔽关键词。"));
        return {};
    }
    setError({});
    return terms.join(u',');
}

bool DanmakuModel::exportRules(const QUrl &target, const QString &rules)
{
    const auto terms = keywords(rules);
    auto data = terms.join(u'\n').toUtf8();
    if (!data.isEmpty() && data.size() < maximumRuleBytes)
        data += '\n';
    if (terms.size() > maximumRules || data.size() > maximumRuleBytes || data.contains('\0')) {
        setError(tr("关键词文件最多支持 1024 个关键词，大小不能超过 64 KB。"));
        return false;
    }
    QSaveFile file(target.toLocalFile());
    if (!target.isLocalFile() || !file.open(QIODevice::WriteOnly)
        || file.write(data) != data.size() || !file.commit()) {
        setError(tr("无法保存弹幕关键词文件。"));
        return false;
    }
    setError({});
    return true;
}

QVariantList DanmakuModel::densityBins(qreal duration, int bins, qreal offset) const
{
    if (m_fileComments.isEmpty() || !std::isfinite(duration) || duration <= 0
        || !std::isfinite(offset) || bins <= 0)
        return {};
    bins = std::min(bins, 4096);
    // Query the sorted source directly so zoom/resize never scans the file.
    // Include the exact media endpoint only in the final bin.
    const auto end = m_fileComments.cend();
    const auto before = [](const Comment &comment, qreal ms) { return comment.timeMs < ms; };
    auto it = std::lower_bound(m_fileComments.cbegin(), end, -offset * 1000 - 1e-6, before);
    QVariantList result;
    result.reserve(bins);
    for (int i = 1; i <= bins; ++i) {
        const qreal boundary = (duration * i / bins - offset) * 1000;
        const auto next = std::lower_bound(it, end, boundary + (i == bins ? 1e-6 : -1e-6), before);
        result.append(int(next - it));
        it = next;
    }
    return result;
}

QList<DanmakuModel::Comment> DanmakuModel::schedule(const QList<Comment> &comments,
                                                    const Filters &filters, const Job *job)
{
    if (comments.isEmpty() || (!filters.minimum && filters.blocked.isEmpty()))
        return comments;

    // Anchor groups at the first timestamp, so a long run cannot consume
    // every future copy. Below-threshold runs retain their original timing.
    QList<int> groups;
    if (filters.minimum) {
        groups.fill(1, comments.size());
        QHash<QString, int> anchors;
        for (int i = 0; i < comments.size(); ++i) {
            if (job && job->isCanceled())
                return {};
            const auto &comment = comments.at(i);
            int &anchor = anchors[comment.text]; // one-based, zero means unseen
            if (!anchor || comment.timeMs - comments.at(anchor - 1).timeMs > filters.intervalMs) {
                anchor = i + 1;
            } else {
                ++groups[anchor - 1];
                groups[i] = -anchor;
            }
        }
    }

    QList<Comment> result;
    result.reserve(comments.size());
    for (int i = 0; i < comments.size(); ++i) {
        if (job && job->isCanceled())
            return {};
        const int group = filters.minimum ? groups.at(i) : 0;
        if (group < 0 && groups.at(-group - 1) >= filters.minimum)
            continue;
        const auto &comment = comments.at(i);
        if (std::any_of(filters.blocked.cbegin(), filters.blocked.cend(), [&](const QString &term) {
                return comment.text.contains(term, Qt::CaseInsensitive);
            }))
            continue;
        result.append(comment);
        if (group > 1 && group >= filters.minimum)
            result.last().text += QStringLiteral(" ×") + QString::number(group);
    }
    return result;
}

void DanmakuModel::refreshSchedule()
{
    cancelJob(std::exchange(m_refresh, nullptr));
    const auto work = m_fileComments.size() * (m_filters.blocked.size() + bool(m_filters.minimum));
    if (work > 1024) {
        prepareAsync(std::nullopt, [comments = m_fileComments](const Job *) {
            return Document{comments, {}, {}};
        });
    } else {
        m_fileSchedule = schedule(m_fileComments, m_filters, nullptr);
    }
    m_liveSchedule = schedule(m_liveComments, {{}, m_filters.minimum, m_filters.intervalMs}, nullptr);
}

void DanmakuModel::queueLive(const QString &message)
{
    // A network response can contain an entire burst. Publish at most one
    // merged schedule for that burst instead of resetting the overlay per row.
    if (m_pendingLive.isEmpty()) {
        QTimer::singleShot(16, this, [this] {
            applyLive(std::exchange(m_pendingLive, {}));
        });
    }
    if (m_pendingLive.size() >= maximumLiveComments)
        m_pendingLive.removeFirst();
    m_pendingLive.append(message);
}

bool DanmakuModel::pushLive(const QString &message)
{
    return applyLive({message});
}

bool DanmakuModel::applyLive(const QStringList &messages)
{
    const int previousCount = count();
    const auto timeMs = static_cast<qint64>(std::floor(m_position * 1000 + 1e-6));
    const auto later = [](qint64 time, const Comment &comment) { return time < comment.timeMs; };
    QStringList added;
    for (const auto &message : messages) {
        const QString text = commentText(message);
        if (text.isEmpty()) continue;
        const auto isRepeat = [&](const Comment &comment) {
            return std::abs(timeMs - comment.timeMs) < 1000 && comment.text == text;
        };
        if (!m_filters.minimum && std::any_of(m_liveComments.cbegin(), m_liveComments.cend(), isRepeat))
            continue;
        const auto insertion = std::upper_bound(m_liveComments.cbegin(), m_liveComments.cend(), timeMs, later);
        const bool first = insertion == m_liveComments.cbegin();
        m_liveComments.insert(insertion, {timeMs, text, Mode::Scroll, 0xffffff, 25});
        if (m_liveComments.size() > maximumLiveComments) {
            if (first) m_liveComments.removeLast();
            else m_liveComments.removeFirst();
        }
        added.append(text);
    }
    if (added.isEmpty()) return false;
    m_liveSchedule = schedule(m_liveComments, {{}, m_filters.minimum, m_filters.intervalMs}, nullptr);
    const auto after = std::upper_bound(m_liveSchedule.cbegin(), m_liveSchedule.cend(), timeMs, later);
    m_nextLive = after - m_liveSchedule.cbegin();
    if (m_nextLive >= added.size() && std::equal(added.cbegin(), added.cend(), after - added.size(),
            [timeMs](const QString &text, const Comment &c) { return c.timeMs == timeMs && c.text == text; })) {
        m_nextLive -= added.size();
        advance(m_position, true);
    } else {
        resync(); // An incoming duplicate changed an earlier visible row.
    }
    if (previousCount != count())
        emit countChanged();
    return true;
}

void DanmakuModel::clear()
{
    m_pendingLive.clear();
    cancelLoad();
    cancelJob(std::exchange(m_refresh, nullptr));
    const bool hadComments = count() > 0;
    const bool hadFile = !m_fileComments.isEmpty();
    m_fileComments = {};
    m_liveComments = {};
    m_fileSchedule = {};
    m_liveSchedule = {};
    resync();
    if (hadComments)
        emit countChanged();
    if (hadFile)
        emit densityChanged();
    setError({});
}

void DanmakuModel::setError(const QString &message)
{
    if (message == m_error)
        return;
    m_error = message;
    emit errorStringChanged();
}

void DanmakuModel::setPosition(qreal seconds)
{
    const qreal position = limited(seconds, -maximumTime, maximumTime, 0);
    if (position == m_position)
        return;

    const qreal delta = position - m_position;
    m_position = position;
    if (delta < 0 || delta > 1.0)
        resync();
    else
        advance(position, true);
}

void DanmakuModel::configure(qreal width, qreal height, qreal fontSize, qreal density, qreal area,
                            const QString &blocked, bool avoidSubtitles, const QString &fontFamily, bool bold,
                            qreal scrollSpeed, bool mergeEnabled, int mergeMinimum, qreal mergeInterval)
{
    width = limited(width, 0, 32768, 0);
    height = limited(height, 0, 32768, 0);
    fontSize = limited(fontSize, 10, 72, 24);
    density = limited(density, 0, 1, 0.8);
    area = limited(area, 0, 1, 0.66);
    scrollSpeed = limited(scrollSpeed, 0.25, 4, 1);
    // Reserve room along the lower edge, where mpv normally renders subtitles.
    const qreal usableHeight = height * std::min(area, avoidSubtitles ? 0.76 : 1.0);
    const QString family = fontFamily.isEmpty() ? m_defaultFontFamily : fontFamily;

    Filters filters;
    filters.blocked = blocked == m_ruleText ? m_filters.blocked : keywords(blocked);
    m_ruleText = blocked;
    if (mergeEnabled) {
        filters.minimum = std::clamp(mergeMinimum, 2, 100);
        filters.intervalMs = qRound64(limited(mergeInterval, 0.1, 120, 5) * 1000);
    }
    const bool changedFilters = filters != m_filters;

    if (width == m_width && usableHeight == m_usableHeight && fontSize == m_fontSize && density == m_density
        && !changedFilters && family == m_font.family() && bold == m_font.bold() && scrollSpeed == m_scrollSpeed) {
        return;
    }
    m_width = width;
    m_usableHeight = usableHeight;
    m_fontSize = fontSize;
    m_density = density;
    m_scrollSpeed = scrollSpeed;
    m_font.setFamily(family);
    m_font.setBold(bold);
    if (changedFilters) {
        m_filters = std::move(filters);
        refreshSchedule();
    }
    resync();
}

void DanmakuModel::resync()
{
    // Replay a bounded slice for seeks and layout changes. The first lifetime
    // warms up occupied lanes and the second can contain visible comments.
    const qreal history = std::max(fixedLifetime, scrollingLifetime / m_scrollSpeed) * 2 + 0.1;
    const qreal firstMs = (m_position - history) * 1000;
    const auto seek = [firstMs](const auto &comments) {
        return std::lower_bound(comments.cbegin(), comments.cend(), firstMs,
                                [](const auto &comment, qreal time) { return comment.timeMs < time; })
             - comments.cbegin();
    };

    beginResetModel();
    m_displayed.clear();
    m_nextExpiry = std::numeric_limits<qreal>::infinity();
    m_nextFile = seek(m_fileSchedule);
    m_nextLive = seek(m_liveSchedule);
    m_lastAdmission = -maximumTime - history;
    m_attemptSecond = -std::numeric_limits<qint64>::max();
    m_attempts = 0;
    advance(m_position, false);
    endResetModel();
}

void DanmakuModel::advance(qreal position, bool notify)
{
    const qreal timeMs = position * 1000 + 1e-6;
    if (m_density <= 0 || m_width <= 1 || m_usableHeight <= 1) {
        const auto skipDue = [timeMs](const auto &comments, qsizetype next) {
            return std::upper_bound(comments.cbegin() + next, comments.cend(), timeMs,
                                    [](qreal time, const auto &comment) { return time < comment.timeMs; })
                 - comments.cbegin();
        };
        m_nextFile = skipDue(m_fileSchedule, m_nextFile);
        m_nextLive = skipDue(m_liveSchedule, m_nextLive);
        return;
    }

    const qreal reducedDensity = std::max(0.0, 1 - m_density / 0.8);
    const qreal spacing = 0.33 * reducedDensity * reducedDensity;
    const int limit = std::max(1, qRound(m_density * maximumVisible));
    while (m_nextFile < m_fileSchedule.size() || m_nextLive < m_liveSchedule.size()) {
        const bool fileFirst = m_nextLive == m_liveSchedule.size()
            || (m_nextFile < m_fileSchedule.size()
                && m_fileSchedule.at(m_nextFile).timeMs <= m_liveSchedule.at(m_nextLive).timeMs);
        const auto &comment = fileFirst ? m_fileSchedule.at(m_nextFile) : m_liveSchedule.at(m_nextLive);
        if (comment.timeMs > timeMs)
            break;

        (fileFirst ? m_nextFile : m_nextLive)++;
        const qreal start = comment.timeMs / 1000.0;
        expire(start, notify);
        const qint64 second = static_cast<qint64>(std::floor(start));
        if (m_attemptSecond != second) {
            m_attemptSecond = second;
            m_attempts = 0;
        }
        // A dense burst can contain thousands of entries in the same instant.
        // Skip straight to the next possible admission, even when seeking.
        qreal next = m_lastAdmission + spacing;
        if (rowCount() >= limit)
            next = std::max(next, m_nextExpiry);
        if (m_attempts >= limit)
            next = std::max(next, qreal(second + 1));
        if (start + 1e-9 < next) {
            const qreal until = std::min(timeMs + 1e-6, next * 1000 - 1e-6);
            m_nextFile = std::lower_bound(m_fileSchedule.cbegin() + m_nextFile, m_fileSchedule.cend(), until,
                                          [](const auto &item, qreal ms) { return item.timeMs < ms; })
                       - m_fileSchedule.cbegin();
            continue;
        }
        if (!fileFirst && std::any_of(m_filters.blocked.cbegin(), m_filters.blocked.cend(),
                                      [&](const QString &term) { return comment.text.contains(term, Qt::CaseInsensitive); }))
            continue;
        ++m_attempts;
        admit(comment, notify);
    }
    expire(position, notify);
}

void DanmakuModel::expire(qreal position, bool notify)
{
    if (position < m_nextExpiry)
        return;
    m_nextExpiry = std::numeric_limits<qreal>::infinity();
    for (int i = rowCount() - 1; i >= 0; --i) {
        if (m_displayed.at(i).end > position) {
            m_nextExpiry = std::min(m_nextExpiry, m_displayed.at(i).end);
            continue;
        }
        if (notify)
            beginRemoveRows({}, i, i);
        m_displayed.removeAt(i);
        if (notify)
            endRemoveRows();
    }
}

void DanmakuModel::admit(const Comment &comment, bool notify)
{
    const qreal start = comment.timeMs / 1000.0;

    const bool scrolling = comment.mode == Mode::Scroll || comment.mode == Mode::Reverse;
    const int pixels = std::clamp(qRound(m_fontSize * comment.fontSize / 25.0), 10, 88);
    m_font.setPixelSize(pixels);
    const QFontMetricsF metrics(m_font);
    const qreal maxTextWidth = scrolling ? m_width * 2 : m_width - horizontalGap * 2;
    if (maxTextWidth <= 0)
        return;
    const QString text = metrics.elidedText(comment.text, Qt::ElideRight, maxTextWidth);
    if (text.isEmpty())
        return;

    const qreal width = std::ceil(metrics.horizontalAdvance(text));
    const qreal height = std::ceil(metrics.height()) + verticalGap;
    // Adapt KikoPlay's width/5 + base speed to logical pixels per media second.
    const qreal speed = scrolling ? m_scrollSpeed * (width / 5.0 + std::max(135.0, m_width / scrollingLifetime)) : 0;
    const bool reverse = comment.mode == Mode::Reverse;
    const qreal startX = scrolling ? (reverse ? -width : m_width) : (m_width - width) / 2;
    const qreal lifetime = scrolling ? (m_width + width) / speed : fixedLifetime;

    Displayed item{text, QColor::fromRgb(comment.color), comment.mode, pixels, width, height, 0,
                   start, startX, reverse ? speed : -speed, start + lifetime};
    item.y = availableY(item);
    if (item.y < 0)
        return;

    const int row = rowCount();
    if (notify)
        beginInsertRows({}, row, row);
    m_nextExpiry = std::min(m_nextExpiry, item.end);
    m_displayed.append(std::move(item));
    m_lastAdmission = start;
    if (notify)
        endInsertRows();
}

bool DanmakuModel::needsSeparateRow(const Displayed &previous, const Displayed &next) const
{
    if (previous.mode != next.mode || next.velocity == 0)
        return true;

    // Reflect reverse-scrolling comments so both directions use the same test.
    const qreal previousSpeed = std::abs(previous.velocity);
    const qreal nextSpeed = std::abs(next.velocity);
    const qreal previousRight = m_width - (next.start - previous.start) * previousSpeed + previous.width;
    return rollingCollision(previousSpeed, nextSpeed, previousRight, m_width - horizontalGap);
}

qreal DanmakuModel::availableY(const Displayed &next) const
{
    struct Interval {
        qreal start;
        qreal end;
    };
    const bool bottom = next.mode == Mode::Bottom;
    QList<Interval> occupied;
    occupied.reserve(m_displayed.size());
    for (const auto &previous : m_displayed) {
        if (!needsSeparateRow(previous, next))
            continue;
        const qreal y = bottom ? m_usableHeight - previous.y - previous.height : previous.y;
        occupied.append({y - verticalGap, y + previous.height + verticalGap});
    }
    std::sort(occupied.begin(), occupied.end(), [](const auto &first, const auto &second) {
        return first.start < second.start;
    });

    qreal row = verticalGap;
    for (const auto &interval : std::as_const(occupied)) {
        if (row + next.height <= interval.start)
            break;
        row = std::max(row, interval.end);
    }
    if (row + next.height > m_usableHeight - verticalGap)
        return -1;
    return bottom ? m_usableHeight - row - next.height : row;
}

void registerDanmakuTypes()
{
    qmlRegisterType<DanmakuModel>("Player.Danmaku", 1, 0, "DanmakuModel");
}
