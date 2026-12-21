// SPDX-License-Identifier: GPL-3.0-only
// Contains code adapted from KikoPlay. See NOTICE for the original project and files.
#include "Danmaku.h"

#include <QFile>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSet>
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
} // namespace

DanmakuModel::DanmakuModel(QObject *parent)
    : QAbstractListModel(parent),
      m_defaultFontFamily(QFontDatabase::systemFont(QFontDatabase::GeneralFont).family()),
      m_font(m_defaultFontFamily)
{
    m_font.setBold(true);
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
    QString path;
    if (source.isLocalFile())
        path = source.toLocalFile();
    else if (source.scheme() == QLatin1String("qrc"))
        path = QLatin1Char(':') + source.path();
    else if (source.isRelative() && source.scheme().isEmpty())
        path = source.path();

    if (path.isEmpty()) {
        setError(tr("Choose a local XML danmaku file."));
        return false;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(tr("Could not open the danmaku file: %1").arg(file.errorString()));
        return false;
    }
    if (file.size() > maximumXmlSize) {
        setError(tr("The danmaku file exceeds 24 MB."));
        return false;
    }

    QXmlStreamReader reader(&file);
    return parseXml(reader);
}

bool DanmakuModel::loadXml(const QString &xml)
{
    if (xml.size() > maximumXmlSize) {
        setError(tr("The danmaku XML exceeds 24 million characters."));
        return false;
    }
    QXmlStreamReader reader(xml);
    return parseXml(reader);
}

bool DanmakuModel::parseXml(QXmlStreamReader &reader)
{
    QList<Comment> comments;
    QSet<DanmuDedupKey> unique;
    bool seenRoot = false;

    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::DTD) {
            reader.raiseError(tr("Danmaku XML cannot contain a document type declaration."));
            break;
        }
        if (token != QXmlStreamReader::StartElement)
            continue;
        if (!seenRoot) {
            if (reader.name() != u"i") {
                reader.raiseError(tr("Expected a Bilibili danmaku XML document."));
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
        const auto fields = reader.attributes().value(u"p").toString().split(u',');
        const QString text = commentText(reader.readElementText());
        if (fields.size() < 4 || text.isEmpty())
            continue;

        bool hasTime = false;
        const double seconds = fields.at(0).toDouble(&hasTime);
        if (!hasTime || !std::isfinite(seconds) || seconds < 0 || seconds > maximumTime)
            continue;

        Mode mode = Mode::Scroll;
        switch (fields.at(1).toInt()) {
        case 1:
        case 2:
        case 3: break;
        case 4: mode = Mode::Bottom; break;
        case 5: mode = Mode::Top; break;
        case 6: mode = Mode::Reverse; break;
        default: continue;
        }

        bool hasColor = false;
        const uint value = fields.at(3).toUInt(&hasColor);
        const uint color = hasColor && value <= 0xffffff ? value : 0xffffff;
        const int size = fields.at(2).toInt();
        const int fontSize = size > 0 ? std::clamp(size, 12, 50) : 25;
        const auto timeMs = qRound64(seconds * 1000);
        const DanmuDedupKey key(timeMs, text, int(mode), color, fontSize);
        if (unique.contains(key))
            continue;
        if (comments.size() >= maximumComments) {
            reader.raiseError(tr("The danmaku file exceeds 200,000 unique comments."));
            break;
        }

        unique.insert(key);
        comments.append({timeMs, text, mode, color, fontSize});
    }

    if (reader.hasError()) {
        setError(tr("Danmaku XML at line %1: %2").arg(reader.lineNumber()).arg(reader.errorString()));
        return false;
    }

    std::stable_sort(comments.begin(), comments.end(), [](const auto &first, const auto &second) {
        return first.timeMs < second.timeMs;
    });

    const int previousCount = count();
    m_fileComments = std::move(comments);
    resync();
    if (previousCount != count())
        emit countChanged();
    setError({});
    return true;
}

bool DanmakuModel::pushLive(const QString &message)
{
    const QString text = commentText(message);
    if (text.isEmpty())
        return false;

    const auto timeMs = static_cast<qint64>(std::floor(m_position * 1000 + 1e-6));
    const auto isRepeat = [&](const Comment &comment) {
        return std::abs(timeMs - comment.timeMs) < 1000 && comment.text == text;
    };
    if (std::any_of(m_liveComments.cbegin(), m_liveComments.cend(), isRepeat))
        return false;

    const int previousCount = count();
    const auto insertion = std::upper_bound(m_liveComments.cbegin(), m_liveComments.cend(), timeMs,
                                            [](qint64 time, const auto &comment) { return time < comment.timeMs; });
    m_nextLive = insertion - m_liveComments.cbegin();
    m_liveComments.insert(insertion, {timeMs, text, Mode::Scroll, 0xffffff, 25});
    if (m_liveComments.size() > maximumLiveComments) {
        if (m_nextLive == 0) {
            m_liveComments.removeLast();
        } else {
            m_liveComments.removeFirst();
            --m_nextLive;
        }
    }
    advance(m_position, true);
    if (previousCount != count())
        emit countChanged();
    return true;
}

void DanmakuModel::clear()
{
    const bool hadComments = count() > 0;
    m_fileComments.clear();
    m_liveComments.clear();
    resync();
    if (hadComments)
        emit countChanged();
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
                            const QString &blocked, bool avoidSubtitles, const QString &fontFamily, bool bold)
{
    width = limited(width, 0, 32768, 0);
    height = limited(height, 0, 32768, 0);
    fontSize = limited(fontSize, 10, 72, 24);
    density = limited(density, 0, 1, 0.8);
    area = limited(area, 0, 1, 0.66);
    // Reserve room along the lower edge, where mpv normally renders subtitles.
    const qreal usableHeight = height * std::min(area, avoidSubtitles ? 0.76 : 1.0);
    const QString family = fontFamily.isEmpty() ? m_defaultFontFamily : fontFamily;

    static const QRegularExpression separators(QStringLiteral("[,;，；、\\r\\n]"));
    QStringList terms;
    for (const auto &part : blocked.split(separators, Qt::SkipEmptyParts)) {
        const QString term = part.trimmed();
        if (!term.isEmpty())
            terms.append(term);
    }

    if (width == m_width && usableHeight == m_usableHeight && fontSize == m_fontSize && density == m_density
        && terms == m_blocked && family == m_font.family() && bold == m_font.bold()) {
        return;
    }
    m_width = width;
    m_usableHeight = usableHeight;
    m_fontSize = fontSize;
    m_density = density;
    m_blocked = std::move(terms);
    m_font.setFamily(family);
    m_font.setBold(bold);
    resync();
}

void DanmakuModel::resync()
{
    // Replay a bounded slice for seeks and layout changes. The first lifetime
    // warms up occupied lanes and the second can contain visible comments.
    constexpr qreal history = scrollingLifetime * 2 + 0.1;
    const qreal firstMs = (m_position - history) * 1000;
    const auto seek = [firstMs](const auto &comments) {
        return std::lower_bound(comments.cbegin(), comments.cend(), firstMs,
                                [](const auto &comment, qreal time) { return comment.timeMs < time; })
             - comments.cbegin();
    };

    beginResetModel();
    m_displayed.clear();
    m_nextFile = seek(m_fileComments);
    m_nextLive = seek(m_liveComments);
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
        m_nextFile = skipDue(m_fileComments, m_nextFile);
        m_nextLive = skipDue(m_liveComments, m_nextLive);
        return;
    }

    while (m_nextFile < m_fileComments.size() || m_nextLive < m_liveComments.size()) {
        const bool fileFirst = m_nextLive == m_liveComments.size()
            || (m_nextFile < m_fileComments.size()
                && m_fileComments.at(m_nextFile).timeMs <= m_liveComments.at(m_nextLive).timeMs);
        const auto &comment = fileFirst ? m_fileComments.at(m_nextFile) : m_liveComments.at(m_nextLive);
        if (comment.timeMs > timeMs)
            break;

        (fileFirst ? m_nextFile : m_nextLive)++;
        expire(comment.timeMs / 1000.0, notify);
        admit(comment, notify);
    }
    expire(position, notify);
}

void DanmakuModel::expire(qreal position, bool notify)
{
    for (int i = rowCount() - 1; i >= 0; --i) {
        if (m_displayed.at(i).end > position)
            continue;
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
    const qreal reducedDensity = std::max(0.0, 1 - m_density / 0.8);
    const qreal spacing = 0.33 * reducedDensity * reducedDensity;
    const int limit = std::max(1, qRound(m_density * maximumVisible));
    if (rowCount() >= limit || start - m_lastAdmission + 1e-9 < spacing)
        return;

    const qint64 second = static_cast<qint64>(std::floor(start));
    if (m_attemptSecond != second) {
        m_attemptSecond = second;
        m_attempts = 0;
    }
    if (m_attempts >= limit)
        return;
    for (const auto &keyword : m_blocked) {
        if (comment.text.contains(keyword, Qt::CaseInsensitive))
            return;
    }
    ++m_attempts;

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
    const qreal speed = scrolling ? width / 5.0 + std::max(135.0, m_width / scrollingLifetime) : 0;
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
