#include "RenderProfiles.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {
constexpr qsizetype maxFileSize = 2 * 1024 * 1024;
constexpr qsizetype maxShaders = 32;
constexpr qsizetype maxProfiles = 128;
const auto ravu = u"builtin:ravu"_s;
const auto ssim = u"builtin:ssim"_s;

const QVariantMap balanced{
    {u"scale"_s, u"spline36"_s}, {u"cscale"_s, u"spline36"_s}, {u"dscale"_s, u"mitchell"_s},
    {u"scale-antiring"_s, 0.4}, {u"cscale-antiring"_s, 0.4},
    {u"sigmoid-upscaling"_s, true}, {u"correct-downscaling"_s, true},
    {u"deband"_s, true}, {u"deband-iterations"_s, 2}, {u"deband-threshold"_s, 32},
    {u"deband-range"_s, 16}, {u"deband-grain"_s, 6}, {u"dither-depth"_s, u"auto"_s},
    {u"tone-mapping"_s, u"bt.2446a"_s}, {u"hdr-compute-peak"_s, true},
    {u"gamut-mapping-mode"_s, u"perceptual"_s}, {u"target-colorspace-hint"_s, u"auto"_s},
    {u"icc-profile-auto"_s, true}, {u"icc-profile"_s, QString()},
    {u"brightness"_s, 0}, {u"contrast"_s, 0}, {u"saturation"_s, 0}, {u"gamma"_s, 0}, {u"hue"_s, 0},
    {u"interpolation"_s, false}, {u"video-sync"_s, u"audio"_s}, {u"tscale"_s, u"oversample"_s},
    {u"blend-subtitles"_s, false}, {u"rtx-vsr"_s, false}, {u"rtx-hdr"_s, false},
};

const QMap<QString, QStringList> choices{
    {u"scale"_s, {u"ewa_lanczossharp"_s, u"ewa_lanczos"_s, u"spline36"_s, u"lanczos"_s, u"bicubic"_s, u"bilinear"_s, u"nearest"_s}},
    {u"dscale"_s, {u"mitchell"_s, u"hermite"_s, u"catmull_rom"_s, u"spline36"_s, u"bilinear"_s, u"nearest"_s}},
    {u"dither-depth"_s, {u"auto"_s, u"no"_s, u"8"_s, u"10"_s, u"12"_s, u"16"_s}},
    {u"tone-mapping"_s, {u"bt.2446a"_s, u"auto"_s, u"bt.2390"_s, u"mobius"_s, u"reinhard"_s, u"hable"_s, u"spline"_s, u"clip"_s}},
    {u"gamut-mapping-mode"_s, {u"perceptual"_s, u"relative"_s, u"absolute"_s, u"desaturate"_s, u"saturation"_s, u"clip"_s}},
    {u"target-colorspace-hint"_s, {u"auto"_s, u"yes"_s, u"no"_s}},
    {u"video-sync"_s, {u"audio"_s, u"display-resample"_s, u"display-vdrop"_s, u"display-tempo"_s}},
    {u"tscale"_s, {u"oversample"_s, u"linear"_s, u"mitchell"_s}},
};

struct Range { int minimum; int maximum; };
const QMap<QString, Range> ranges{
    {u"deband-iterations"_s, {1, 8}}, {u"deband-threshold"_s, {0, 128}},
    {u"deband-range"_s, {1, 64}}, {u"deband-grain"_s, {0, 128}},
    {u"brightness"_s, {-100, 100}}, {u"contrast"_s, {-100, 100}},
    {u"saturation"_s, {-100, 100}}, {u"gamma"_s, {-100, 100}}, {u"hue"_s, {-100, 100}},
};

bool validPath(const QString &path)
{
    return QDir::isAbsolutePath(path) && !path.contains(QChar::Null);
}

bool writeAtomic(const QString &path, const QByteArray &content)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(content) == content.size() && file.commit();
}

QJsonDocument readJson(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxFileSize)
        return {};
    return QJsonDocument::fromJson(file.read(maxFileSize + 1));
}
}

RenderProfiles::RenderProfiles(QObject *parent)
    : QObject(parent)
    , entries_(builtIns())
    , directory_(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation))
{
    load();
    draft_ = entries_.at(selected_).saved;
}

QList<RenderProfiles::Profile> RenderProfiles::builtIns()
{
    const auto create = [](const QString &id, const QString &name, const QVariantMap &overrides,
                           const QList<Shader> &shaders) {
        Settings settings{balanced, shaders};
        for (auto entry = overrides.cbegin(); entry != overrides.cend(); ++entry)
            settings.options.insert(entry.key(), entry.value());
        return Profile{id, name, settings, settings, true};
    };
    return {
        create(u"balanced"_s, QStringLiteral("均衡"), {}, {}),
        create(u"cinema"_s, QStringLiteral("真人影视高画质"), {
            {u"scale"_s, u"ewa_lanczossharp"_s}, {u"cscale"_s, u"ewa_lanczossharp"_s},
            {u"scale-antiring"_s, 0.70}, {u"cscale-antiring"_s, 0.70},
            {u"deband-iterations"_s, 4}, {u"deband-threshold"_s, 48}, {u"deband-range"_s, 18},
        }, {{ravu}, {ssim}}),
        create(u"animation"_s, QStringLiteral("动画高画质"), {
            {u"scale"_s, u"ewa_lanczos"_s}, {u"cscale"_s, u"ewa_lanczos"_s},
            {u"scale-antiring"_s, 0.95}, {u"cscale-antiring"_s, 0.95},
            {u"deband-iterations"_s, 3}, {u"deband-threshold"_s, 24},
            {u"deband-range"_s, 12}, {u"deband-grain"_s, 12},
        }, {{ravu}, {ssim}}),
        create(u"economy"_s, QStringLiteral("节能"), {
            {u"scale"_s, u"bilinear"_s}, {u"cscale"_s, u"bilinear"_s}, {u"dscale"_s, u"bilinear"_s},
            {u"scale-antiring"_s, 0.0}, {u"cscale-antiring"_s, 0.0}, {u"sigmoid-upscaling"_s, false},
            {u"correct-downscaling"_s, false}, {u"hdr-compute-peak"_s, false}, {u"deband"_s, false},
        }, {}),
    };
}

QVariant RenderProfiles::normalize(const QString &key, const QVariant &value)
{
    const auto fallback = balanced.value(key);
    if (!fallback.isValid())
        return {};
    if (fallback.typeId() == QMetaType::Bool) {
        if (value.typeId() == QMetaType::Bool)
            return value;
        const auto str = value.toString();
        if (str == u"yes" || str == u"no")
            return str == u"yes";
        return {};
    }
    if (const auto range = ranges.constFind(key); range != ranges.cend()) {
        bool ok = false;
        const auto number = value.toDouble(&ok);
        if (ok && std::isfinite(number) && number >= range->minimum && number <= range->maximum
            && std::trunc(number) == number)
            return static_cast<int>(number);
        return {};
    }
    if (fallback.typeId() == QMetaType::Double) {
        bool ok = false;
        const auto number = value.toDouble(&ok);
        if (ok && std::isfinite(number) && number >= 0.0 && number <= 1.0)
            return std::round(number * 100.0) / 100.0;
        return {};
    }
    const auto str = value.toString();
    if (key == u"icc-profile")
        return str.isEmpty() || validPath(str) ? QVariant(str) : QVariant();
    const auto values = choices.constFind(key == u"cscale" ? u"scale"_s : key);
    return values != choices.cend() && values->contains(str) ? QVariant(str) : QVariant();
}

QStringList RenderProfiles::profileNames() const
{
    QStringList names;
    for (const auto &profile : entries_)
        names.append(profile.name);
    return names;
}

int RenderProfiles::selectedIndex() const { return selected_; }
bool RenderProfiles::canDelete() const { return !entries_.at(selected_).builtIn; }
QVariantMap RenderProfiles::options() const { return draft_.options; }
bool RenderProfiles::comparing() const { return comparing_; }
QString RenderProfiles::notice() const { return notice_; }
bool RenderProfiles::failed() const { return failed_; }
QString RenderProfiles::configPath() const { return QDir(directory_).filePath(u"mpv.conf"_s); }

int RenderProfiles::changeCount() const
{
    const auto &saved = entries_.at(selected_).saved;
    int count = saved.shaders != draft_.shaders;
    for (auto entry = draft_.options.cbegin(); entry != draft_.options.cend(); ++entry)
        count += saved.options.value(entry.key()) != entry.value();
    return count;
}

QString RenderProfiles::shaderPath(const QString &source)
{
#ifdef Q_OS_MACOS
    const QDir application(QCoreApplication::applicationDirPath() + u"/../Resources"_s);
    if (source == ravu) return application.filePath(u"shaders/ravu_zoom_ar_r3_fragment.glsl"_s);
#else
    const QDir application(QCoreApplication::applicationDirPath());
#endif
    const auto filename = source == ravu ? u"ravu_zoom_ar_r3.glsl"_s : u"SSimDownscaler.glsl"_s;
    if (source == ravu || source == ssim)
        return application.filePath(u"shaders/"_s + filename);
    return source;
}

QVariantList RenderProfiles::shaders() const
{
    QVariantList result;
    for (const auto &shader : draft_.shaders) {
        const auto path = shaderPath(shader.source);
        QString title = QFileInfo(path).completeBaseName();
        QString detail = QFileInfo(path).fileName();
        if (shader.source == ravu) {
            title = QStringLiteral("RAVU Zoom R3");
            detail = QStringLiteral("放大时运行 · 边缘重建与抗振铃");
        } else if (shader.source == ssim) {
            title = QStringLiteral("SSimDownscaler");
            detail = QStringLiteral("缩小时运行 · 保留局部结构");
        }
        const bool available = QFileInfo(path).isReadable();
        result.append(QVariantMap{
            {u"title"_s, title}, {u"detail"_s, available ? detail : QStringLiteral("文件不可用")},
            {u"path"_s, path}, {u"enabled"_s, shader.enabled}, {u"available"_s, available},
        });
    }
    return result;
}

void RenderProfiles::apply()
{
    auto active = draft_.options;
    QStringList paths;
    if (comparing_) {
        // Keep the same output colour management while bypassing enhancements.
        const auto reference = builtIns().last().defaults.options;
        for (const auto &key : {u"scale"_s, u"cscale"_s, u"dscale"_s, u"scale-antiring"_s, u"cscale-antiring"_s,
                               u"sigmoid-upscaling"_s, u"correct-downscaling"_s, u"deband"_s, u"brightness"_s,
                               u"contrast"_s, u"saturation"_s, u"gamma"_s, u"hue"_s, u"interpolation"_s,
                               u"rtx-vsr"_s, u"rtx-hdr"_s})
            active.insert(key, reference.value(key));
    } else {
        for (const auto &shader : draft_.shaders) {
            const auto path = shaderPath(shader.source);
            if (shader.enabled && QFileInfo(path).isReadable())
                paths.append(path);
        }
    }
    active.insert(u"glsl-shaders"_s, paths);
    const auto &profile = entries_.at(selected_);
    const bool adaptive = !comparing_ && profile.builtIn && profile.id == u"balanced"
        && draft_.options == balanced && draft_.shaders.isEmpty();
    emit applyRequested(active, adaptive);
}

void RenderProfiles::changed()
{
    emit stateChanged();
    apply();
}

void RenderProfiles::setComparing(bool comparing)
{
    if (comparing_ == comparing)
        return;
    comparing_ = comparing;
    emit comparingChanged();
    apply();
}

void RenderProfiles::setOption(const QString &key, const QVariant &value)
{
    const auto normalized = normalize(key, value);
    if (normalized.isValid() && draft_.options.value(key) != normalized) {
        draft_.options.insert(key, normalized);
        changed();
    }
}

void RenderProfiles::resetOption(const QString &key)
{
    if (balanced.contains(key))
        setOption(key, entries_.at(selected_).defaults.options.value(key));
}

void RenderProfiles::resetDefaults()
{
    draft_ = entries_.at(selected_).defaults;
    changed();
    report(QStringLiteral("已恢复档位默认值"));
}

void RenderProfiles::revert()
{
    draft_ = entries_.at(selected_).saved;
    changed();
    report(QStringLiteral("已撤销未保存的修改"));
}

void RenderProfiles::report(const QString &message, bool error)
{
    notice_ = message;
    failed_ = error;
    emit noticeChanged();
}

QJsonObject RenderProfiles::encode(const Profile &profile)
{
    QJsonArray shaders;
    for (const auto &shader : profile.saved.shaders)
        shaders.append(QJsonObject{{u"source"_s, shader.source}, {u"enabled"_s, shader.enabled}});
    return {{u"id"_s, profile.id}, {u"name"_s, profile.name},
            {u"options"_s, QJsonObject::fromVariantMap(profile.saved.options)}, {u"shaders"_s, shaders}};
}

bool RenderProfiles::decode(const QJsonObject &object, Profile &profile)
{
    const auto name = object.value(u"name"_s).toString().trimmed();
    const auto options = object.value(u"options"_s);
    const auto shaders = object.value(u"shaders"_s);
    if (name.isEmpty() || name.size() > 60 || name.contains(u'\n') || name.contains(u'\r')
        || !options.isObject() || !shaders.isArray() || shaders.toArray().size() > maxShaders)
        return false;
    Settings saved{balanced, {}};
    const auto fields = options.toObject();
    for (auto entry = fields.begin(); entry != fields.end(); ++entry) {
        if (balanced.contains(entry.key())) {
            const auto value = normalize(entry.key(), entry.value().toVariant());
            if (!value.isValid())
                return false;
            saved.options.insert(entry.key(), value);
        }
    }
    for (const auto &entry : shaders.toArray()) {
        const auto descriptor = entry.toObject();
        const auto source = descriptor.value(u"source"_s).toString();
        if (source != ravu && source != ssim && (!validPath(source) || !source.endsWith(u".glsl", Qt::CaseInsensitive)))
            return false;
        saved.shaders.append({source, descriptor.value(u"enabled"_s).toBool(true)});
    }
    profile = {object.value(u"id"_s).toString(), name, saved, saved, false};
    return true;
}

void RenderProfiles::load()
{
    const auto root = readJson(QDir(directory_).filePath(u"render-profiles.json"_s)).object();
    if (root.value(u"version"_s).toInt() != 1)
        return;
    const auto profiles = root.value(u"profiles"_s).toArray();
    for (const auto &entry : profiles) {
        Profile profile;
        if (!decode(entry.toObject(), profile) || profile.id.isEmpty())
            continue;
        const auto match = std::find_if(entries_.begin(), entries_.end(), [&profile](const Profile &current) {
            return current.id == profile.id;
        });
        if (match == entries_.end() && entries_.size() < maxProfiles) {
            profile.name = uniqueName(profile.name);
            entries_.append(profile);
        } else if (match != entries_.end() && match->builtIn) {
            match->saved = profile.saved;
        }
    }
    const auto id = root.value(u"selected"_s).toString();
    for (qsizetype index = 0; index < entries_.size(); ++index) {
        if (entries_.at(index).id == id) {
            selected_ = static_cast<int>(index);
            break;
        }
    }
}

bool RenderProfiles::persist(const QList<Profile> &entries, int index)
{
    QJsonArray profiles;
    for (const auto &profile : entries)
        profiles.append(encode(profile));
    const QJsonObject root{{u"version"_s, 1}, {u"selected"_s, entries.at(index).id}, {u"profiles"_s, profiles}};
    if (QDir().mkpath(directory_) && writeAtomic(QDir(directory_).filePath(u"render-profiles.json"_s), QJsonDocument(root).toJson()))
        return true;
    report(QStringLiteral("无法保存画质档位，请检查配置目录的写入权限"), true);
    return false;
}

void RenderProfiles::activate(int index)
{
    selected_ = index;
    draft_ = entries_.at(index).saved;
    changed();
}

void RenderProfiles::select(int index)
{
    if (index >= 0 && index < entries_.size() && index != selected_
        && (qEnvironmentVariableIsSet("MPVDESKTOP_BENCH") || persist(entries_, index))) {
        activate(index);
        report({});
    } else {
        emit stateChanged();
    }
}

void RenderProfiles::save()
{
    auto entries = entries_;
    entries[selected_].saved = draft_;
    if (!entries[selected_].builtIn)
        entries[selected_].defaults = draft_;
    if (persist(entries, selected_)) {
        entries_ = std::move(entries);
        emit stateChanged();
        report(QStringLiteral("已保存当前档位"));
    }
}

QString RenderProfiles::uniqueName(const QString &requested) const
{
    const auto names = profileNames();
    if (!names.contains(requested, Qt::CaseInsensitive))
        return requested;
    for (int suffix = 2;; ++suffix) {
        const auto suffixText = u" (%1)"_s.arg(suffix);
        const auto candidate = requested.left(60 - suffixText.size()) + suffixText;
        if (!names.contains(candidate, Qt::CaseInsensitive))
            return candidate;
    }
}

bool RenderProfiles::addProfile(Profile profile)
{
    if (entries_.size() >= maxProfiles) {
        report(QStringLiteral("档位数量已达上限"), true);
        return false;
    }
    profile.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    profile.name = uniqueName(profile.name);
    auto entries = entries_;
    entries.append(profile);
    const auto index = static_cast<int>(entries.size() - 1);
    if (!persist(entries, index))
        return false;
    entries_ = std::move(entries);
    activate(index);
    report(QStringLiteral("已保存为「%1」").arg(profile.name));
    return true;
}

bool RenderProfiles::saveAs(const QString &name)
{
    const auto trimmed = name.trimmed();
    if (trimmed.isEmpty() || trimmed.size() > 60 || trimmed.contains(u'\n') || trimmed.contains(u'\r')) {
        report(QStringLiteral("请输入 1 至 60 个字符的档位名"), true);
        return false;
    }
    return addProfile({{}, trimmed, draft_, draft_, false});
}

void RenderProfiles::removeSelected()
{
    if (!canDelete())
        return;
    auto entries = entries_;
    entries.removeAt(selected_);
    const int index = std::min(selected_ - 1, static_cast<int>(entries.size() - 1));
    if (persist(entries, index)) {
        entries_ = std::move(entries);
        activate(index);
        report(QStringLiteral("已删除档位"));
    }
}

void RenderProfiles::appendShader(const QString &source)
{
    if (draft_.shaders.size() >= maxShaders) {
        report(QStringLiteral("着色器数量已达上限"), true);
        return;
    }
    if (!QFileInfo(shaderPath(source)).isReadable()) {
        report(QStringLiteral("无法读取着色器文件"), true);
        return;
    }
    if (std::any_of(draft_.shaders.cbegin(), draft_.shaders.cend(), [&source](const Shader &shader) {
            return shaderPath(shader.source) == shaderPath(source);
        })) {
        report(QStringLiteral("此着色器已在处理链中"));
        return;
    }
    draft_.shaders.append({source});
    changed();
    report({});
}

void RenderProfiles::addShader(const QUrl &file)
{
    const QFileInfo path(file.toLocalFile());
    if (file.isLocalFile() && path.isFile() && path.suffix().compare(u"glsl", Qt::CaseInsensitive) == 0) {
        appendShader(path.absoluteFilePath());
    } else {
        report(QStringLiteral("请选择本地 GLSL 着色器文件"), true);
    }
}

void RenderProfiles::addBundledShader(const QString &id)
{
    if (id == u"ravu")
        appendShader(ravu);
    if (id == u"ssim")
        appendShader(ssim);
}

void RenderProfiles::enableShader(int index, bool enabled)
{
    if (index >= 0 && index < draft_.shaders.size() && draft_.shaders[index].enabled != enabled) {
        draft_.shaders[index].enabled = enabled;
        changed();
    }
}

void RenderProfiles::moveShader(int index, int direction)
{
    const int destination = index + std::clamp(direction, -1, 1);
    if (destination != index && index >= 0 && destination >= 0
        && index < draft_.shaders.size() && destination < draft_.shaders.size()) {
        draft_.shaders.move(index, destination);
        changed();
    }
}

void RenderProfiles::removeShader(int index)
{
    if (index >= 0 && index < draft_.shaders.size()) {
        draft_.shaders.removeAt(index);
        changed();
    }
}

void RenderProfiles::setIccProfile(const QUrl &file)
{
    const QFileInfo path(file.toLocalFile());
    if (file.isLocalFile() && path.isFile() && path.isReadable()) {
        draft_.options.insert(u"icc-profile"_s, path.absoluteFilePath());
        draft_.options.insert(u"icc-profile-auto"_s, false);
        changed();
        report({});
    } else {
        report(QStringLiteral("无法读取 ICC 配置文件"), true);
    }
}

void RenderProfiles::importProfile(const QUrl &file)
{
    const auto root = readJson(file.toLocalFile()).object();
    Profile profile;
    if (!file.isLocalFile() || root.value(u"format"_s).toString() != u"render-profile"
        || root.value(u"version"_s).toInt() != 1 || !decode(root.value(u"profile"_s).toObject(), profile)) {
        report(QStringLiteral("无法导入档位，文件格式无效或版本不受支持"), true);
        return;
    }
    addProfile(std::move(profile));
}

void RenderProfiles::exportProfile(const QUrl &file)
{
    auto profile = entries_.at(selected_);
    profile.saved = draft_;
    const QJsonObject root{{u"format"_s, u"render-profile"_s}, {u"version"_s, 1}, {u"profile"_s, encode(profile)}};
    if (file.isLocalFile() && writeAtomic(file.toLocalFile(), QJsonDocument(root).toJson()))
        report(QStringLiteral("已导出当前画质设置"));
    else
        report(QStringLiteral("无法写入档位文件"), true);
}

QString RenderProfiles::readConfig()
{
    QFile file(configPath());
    if (!file.exists()) {
        report({});
        return QStringLiteral("# 播放器专用 mpv.conf\n# 每行填写一个 mpv 选项，例如 screenshot-format=png\n");
    }
    if (file.open(QIODevice::ReadOnly) && file.size() <= maxFileSize) {
        report({});
        return QString::fromUtf8(file.read(maxFileSize + 1));
    }
    report(QStringLiteral("无法读取 mpv.conf"), true);
    return {};
}

bool RenderProfiles::writeConfig(const QString &contents)
{
    const auto data = contents.toUtf8();
    if (data.size() <= maxFileSize && QDir().mkpath(directory_) && writeAtomic(configPath(), data)) {
        report(QStringLiteral("已保存 mpv.conf，重启播放器后生效"));
        return true;
    }
    report(QStringLiteral("无法保存 mpv.conf，请检查文件大小与写入权限"), true);
    return false;
}
