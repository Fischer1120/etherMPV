#include "ShortcutMap.h"

#include <QKeySequence>
#include <QSet>
#include <QSettings>
#include <utility>

namespace {
QStringList standard(QKeySequence::StandardKey action)
{
    QStringList result;
    for (const auto &key : QKeySequence::keyBindings(action))
        if (key.count() == 1)
            result.append(key.toString(QKeySequence::PortableText));
    return result;
}

QString portable(const QKeySequence &sequence)
{
    if (sequence.count() != 1 || sequence[0].key() == Qt::Key_unknown)
        return {};
    return sequence.toString(QKeySequence::PortableText);
}
}

ShortcutMap::ShortcutMap(bool persistent) : persistent(persistent), entries{
    {"pause", tr("播放 / 暂停"), {"Space"}},
    {"backward", tr("后退 5 秒"), {"Left"}},
    {"forward", tr("前进 5 秒"), {"Right"}},
    {"full", tr("全屏"), {"F"}},
    {"comments", tr("显示 / 隐藏弹幕"), {"D"}},
    {"previous", tr("上一项"), {}},
    {"next", tr("下一项"), {}},
    {"subtitles", tr("显示 / 隐藏字幕"), {}},
    {"open", tr("打开文件"), standard(QKeySequence::Open)},
    {"paste", tr("粘贴播放链接"), standard(QKeySequence::Paste)},
    {"list", tr("播放列表"), {}},
    {"render", tr("渲染配置"), {"F2"}},
    {"performance", tr("性能监控"), {"F3"}},
    {"close", tr("收起侧栏或退出全屏、小窗"), {"Esc"}}
}
{
    QSettings settings;
    QSet<QString> used;
    for (auto &item : entries) {
        const auto stored = persistent ? settings.value("shortcuts/" + item.name, item.defaults).toStringList()
                                       : item.defaults;
        for (const auto &text : stored) {
            const auto key = portable(QKeySequence::fromString(text, QKeySequence::PortableText));
            if (!key.isEmpty() && !used.contains(key)) {
                item.bindings.append(key);
                used.insert(key);
            }
        }
    }
}

ShortcutMap::Action *ShortcutMap::find(const QString &name)
{
    for (auto &item : entries)
        if (name == item.name) return &item;
    return nullptr;
}

QStringList ShortcutMap::sequences(const QString &name) const
{
    for (const auto &item : entries)
        if (name == item.name) return item.bindings;
    return {};
}

QVariantList ShortcutMap::actions() const
{
    QVariantList result;
    for (const auto &item : entries) {
        QStringList labels;
        for (const auto &text : item.bindings)
            labels.append(QKeySequence::fromString(text, QKeySequence::PortableText).toString(QKeySequence::NativeText));
        result.append(QVariantMap{{"name", item.name}, {"label", item.label},
                                  {"sequences", item.bindings}, {"labels", labels}});
    }
    return result;
}

QString ShortcutMap::assign(const QString &action, int index, int key, int modifiers)
{
    auto *item = find(action);
    if (!item || index < -1 || index >= item->bindings.size())
        return tr("操作不存在");
    if (key <= 0 || (key >= Qt::Key_Shift && key <= Qt::Key_Alt) || key == Qt::Key_AltGr)
        return tr("请再按一个键");
    const auto combination = QKeyCombination(Qt::KeyboardModifiers(modifiers), Qt::Key(key));
    const QString text = portable(QKeySequence(combination));
    if (text.isEmpty() || QKeySequence::fromString(text, QKeySequence::PortableText) != QKeySequence(combination))
        return tr("无法识别这个按键");
    for (const auto &other : std::as_const(entries)) {
        const int match = other.bindings.indexOf(text);
        if (match >= 0 && (other.name != action || match != index))
            return tr("%1 已用于“%2”").arg(text, other.label);
    }
    if (index == -1)
        item->bindings.append(text);
    else
        item->bindings[index] = text;
    save(*item);
    return {};
}

void ShortcutMap::remove(const QString &action, int index)
{
    auto *item = find(action);
    if (!item || index < 0 || index >= item->bindings.size()) return;
    item->bindings.removeAt(index);
    save(*item);
}

void ShortcutMap::save(const Action &action)
{
    if (persistent)
        QSettings().setValue("shortcuts/" + action.name, action.bindings);
    emit changed();
}

void ShortcutMap::reset()
{
    if (persistent) QSettings().remove("shortcuts");
    for (auto &item : entries)
        item.bindings = item.defaults;
    emit changed();
}
