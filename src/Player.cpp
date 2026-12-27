#include "Player.h"
#include <QStandardPaths>
#include <QDir>
#include <QFileInfo>
#include <QDebug>
#include <utility>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

Player::Player(bool safe):safeMode(safe), recent(!qEnvironmentVariableIsSet("MPVDESKTOP_BENCH")) {
    core=mpv_create();
    if(!core) qFatal("mpv_create failed");
    const auto config=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QDir().mkpath(config+"/scripts");
    mpv_set_option_string(core,"config-dir",config.toUtf8());
    // Load only the local, explicitly edited expert settings. Profile imports are data.
    if(!safe && QFileInfo::exists(config+"/mpv.conf"))
        if(mpv_load_config_file(core,(config+"/mpv.conf").toUtf8())<0)
            qWarning()<<"Could not load the local mpv.conf";
    for(auto key:{"config","osc","input-default-bindings","input-vo-keyboard","terminal","ytdl","load-scripts","load-auto-profiles"})
        mpv_set_option_string(core,key,"no");
    mpv_set_option_string(core,"vo","libmpv");
    // The window may stop submitting render jobs while minimized. Keep software
    // decoding independent of the Qt render thread, even with advanced control.
    mpv_set_option_string(core,"vd-lavc-dr","no");
    mpv_set_option_string(core,"gpu-shader-cache","yes");
    mpv_set_option_string(core,"video-timing-offset","0");
    mpv_set_option_string(core,"hwdec","auto");
#ifdef Q_OS_WIN
    if(qEnvironmentVariableIntValue("QSG_RHI_PREFER_SOFTWARE_RENDERER")){
        mpv_set_option_string(core,"gpu-shader-cache","no");
        mpv_set_option_string(core,"hwdec","no");
        mpv_set_option_string(core,"gpu-hwdec-interop","no");
    }
#endif
    mpv_set_option_string(core,"idle","yes");
    mpv_set_option_string(core,"osd-level","0");
    mpv_set_option_string(core,"audio-display","no");
    if (qEnvironmentVariableIsSet("MPVDESKTOP_BENCH")) {
        mpv_set_option_string(core, "mute", "yes");
        const int start = qEnvironmentVariableIntValue("MPVDESKTOP_BENCH_START");
        if (start > 0)
            mpv_set_option_string(core, "start", QByteArray::number(start));
    }
    if(!safe && QFileInfo::exists(config+"/input.conf"))
        mpv_set_option_string(core,"input-conf",(config+"/input.conf").toUtf8());
    if(mpv_initialize(core)<0) qFatal("mpv_initialize failed");
    if(!safe) {
        QDir scripts(config+"/scripts");
        for(const auto &file:scripts.entryList({"*.lua","*.js"},QDir::Files))
            command({"load-script",scripts.absoluteFilePath(file)});
    }
    mpv_request_log_messages(core,qEnvironmentVariableIsSet("MPVDESKTOP_VERBOSE")?"v":"warn");
    for(const auto key:{"time-pos","duration","volume","speed"})
        mpv_observe_property(core,0,key,MPV_FORMAT_DOUBLE);
    mpv_observe_property(core,0,"pause",MPV_FORMAT_FLAG);
    mpv_observe_property(core,0,"track-list",MPV_FORMAT_NODE);
    for (auto name:{"video-params/w","video-params/h","video-params/dw","video-params/dh",
                    "video-params/gamma","hwdec-current","container-fps","frame-drop-count",
                    "decoder-frame-drop-count","avsync","estimated-vf-fps",
                    "video-out-params/dw","video-out-params/dh","video-out-params/rotate"})
        mpv_observe_property(core,42,name,MPV_FORMAT_STRING);
    mpv_set_wakeup_callback(core,[](void *ctx) {
        auto self=static_cast<Player*>(ctx);
        if(!self->queued.exchange(true)) QMetaObject::invokeMethod(self,&Player::drain,Qt::QueuedConnection);
    },this);
    auto timer=new QTimer(this);
    connect(timer,&QTimer::timeout,this,[this]{
        if(loaded) { samplePacing(); refresh(); }
    });
    timer->start(1000);
    rtxDelay.setSingleShot(true);
    connect(&rtxDelay,&QTimer::timeout,this,&Player::updateRtx);
}

Player::~Player(){
    if(qEnvironmentVariableIsSet("MPVDESKTOP_BENCH"))qInfo()<<"Releasing player";
    mpv_set_wakeup_callback(core,nullptr,nullptr);
    mpv_terminate_destroy(core);
    if(qEnvironmentVariableIsSet("MPVDESKTOP_BENCH"))qInfo()<<"Player released";
}
void Player::command(QStringList args, quint64 request){
    QList<QByteArray> buf;
    QList<const char*> ptr;
    for(auto &v:args) buf.append(v.toUtf8());
    for(auto &v:buf) ptr.append(v.constData());
    ptr.append(nullptr);
    const int result = mpv_command_async(core,request,ptr.data());
    if (result < 0) {
        if (request && request == loadingRequest) {
            loadingRequest = 0;
            label.clear();
            emit state();
        }
        emit message(QString::fromUtf8(mpv_error_string(result)));
    }
}
void Player::set(const QString &key,const QString &value) {
    auto bytes=value.toUtf8();
    const char *str=bytes.constData();
    auto id=++sequence;
    writes.insert(id,key);latest.insert(key,id);
    checkWrite(id,mpv_set_property_async(core,id,key.toUtf8(),MPV_FORMAT_STRING,&str));
}
void Player::checkWrite(quint64 id,int code){
    if(code>=0)return;
    const auto key=writes.take(id);
    if(key.isEmpty() || latest.value(key)!=id)return;
    settings.remove(key);
    if (key == "deband" || key == "deband-iterations") {
        adaptive = false;
        reducedAt = {};
    }
    emit message(QString("未应用 %1 · %2").arg(key,QString::fromUtf8(mpv_error_string(code))));
    qWarning()<<"mpv rejected option"<<key<<code;
}
void Player::renderReady(QString name,bool supportsRtx,bool outputHdr) {
    resetPacing();
    initialized=!name.isEmpty();
    backend=name; nvidia=supportsRtx; hdr=outputHdr;
    if(!initialized) emit message("图形接口初始化失败，请检查 GPU 驱动");
    else {
        qInfo()<<"Renderer:"<<backend;
        if(!pending.isEmpty()) {
            const auto req = std::exchange(pending, {});
            const auto subtitles = std::exchange(subtitlesToAdd, {});
            open(req[0],req[1],req[2],req[3],req[4]);
            subtitlesToAdd = subtitles;
        }
    }
    rtxDelay.start(100);
    emit state();
}
void Player::setOutputSize(QSize s) {
    if (s != output) {
        pacing.reset();
        // Opening a side panel only narrows the canvas. Keep the adjustment
        // visible there, and retry full quality when the window shrinks.
        if (!reducedAt.isEmpty() && !s.isEmpty()
            && s.width() < 0.85 * reducedAt.width() && s.height() < 0.85 * reducedAt.height())
            resetPacing();
    }
    output=s;
    if(loaded)refresh();
    if(nvidia) rtxDelay.start(250);
}
void Player::setOptions(QVariantMap options, bool allowAdaptive) {
    if(safeMode) return;
    adaptive = allowAdaptive;
    pacing.reset();
    reducedAt = {};
    const auto previous = settings;
    settings = options;
    for(auto it=options.cbegin();it!=options.cend();++it){
        const QString key=it.key();
        if(key.startsWith("rtx-") || previous.value(key)==it.value()) continue;
        if(key=="glsl-shaders"){
            auto paths=it.value().toStringList();
            QList<QByteArray> list;
            QList<mpv_node> values;
            for(const auto &path:paths) list<<path.toUtf8();
            for(auto &entry:list){mpv_node n{}; n.format=MPV_FORMAT_STRING; n.u.string=entry.data();values<<n;}
            mpv_node_list nodes{int(values.size()),values.data(),nullptr};
            mpv_node root{};root.format=MPV_FORMAT_NODE_ARRAY;root.u.list=&nodes;
            auto id=++sequence;
            writes.insert(id,key);latest.insert(key,id);
            checkWrite(id,mpv_set_property_async(core,id,"glsl-shaders",MPV_FORMAT_NODE,&root));
        } else {
            auto v=it.value();
            set(key,v.typeId()==QMetaType::Bool?(v.toBool()?"yes":"no"):v.toString());
        }
    }
    rtxDelay.start(120);
}
void Player::updateRtx() {
    bool vsr=settings.value("rtx-vsr").toBool(), convert=settings.value("rtx-hdr").toBool();
    QStringList filters,notes;
    if(!nvidia) notes<<"需使用支持增强的 NVIDIA D3D11 设备";
    else if(!loaded) notes<<"等待视频";
    else {
        int w=telemetry.value("video-params/w").toInt(),h=telemetry.value("video-params/h").toInt();
        if(vsr && w>0 && h>0){
            double scale=qMin(double(output.width())/w,double(output.height())/h);
            if(scale>1.001) filters<<"scaling-mode=nvidia"<<"scale="+QString::number(qMin(4.,scale),'f',4);
            else notes<<"当前画面无需放大";
        }
        QString gamma=telemetry.value("video-params/gamma");
        if(convert){
            if(!hdr) notes<<"当前输出未启用 HDR";
            else if(gamma=="pq"||gamma=="hlg") notes<<"原生 HDR 无需转换";
            else filters<<"nvidia-true-hdr=yes";
        }
    }
    QString next=filters.join(':');
    if(next!=currentRtx) {
        if(!currentRtx.isEmpty()) command({"vf","remove","@desktop-rtx"});
        if(!next.isEmpty()) command({"vf","add","@desktop-rtx:d3d11vpp="+next});
        currentRtx=next;
    }
    if(!next.isEmpty()) notes<<"已请求增强，请在 NVIDIA App 确认驱动状态";
    rtxInfo=notes.isEmpty()?"未开启":notes.join(" · ");
    emit state();
}
void Player::snapshotPosition(){
    if (loaded && total > 0)
        recent.savePosition(filename, pos > 5 && pos < total - 8 ? pos : 0);
}
bool Player::prepareClose(){
    if(!loaded)return true;
    if(!closing){
        closing=true;
        if(qEnvironmentVariableIsSet("MPVDESKTOP_BENCH"))qInfo()<<"Stopping playback";
        snapshotPosition();
        // Keep the render loop alive until libmpv has drained its video output.
        command({"stop"});
        QTimer::singleShot(3000,this,[this]{
            if(closing && loaded){
                qWarning()<<"Timed out waiting for end-file on close";
                emit stoppedForClose();
            }
        });
    }
    return false;
}
void Player::open(QString url,QString audio,QString referrer,QString name,QString original) {
    if(!initialized){pending={url,audio,referrer,name,original};subtitlesToAdd.clear();return;}
    if(!name.isEmpty() && name==customTitle && total>0 && pos>0) resumeOnline=pos;
    else resumeOnline=0;
    url = recent.normalize(url);
    QUrl source(url);
    const bool local=QFileInfo(url).isFile();
    if(!local && !(source.isValid() && (source.scheme()=="http"||source.scheme()=="https") && !source.host().isEmpty())){
        emit message("无法打开这个文件或链接");return;
    }
    snapshotPosition();
    resetPacing();
    filename=local?QFileInfo(url).absoluteFilePath():QString();
    media = local ? filename : url;
    referrerUrl = referrer;
    historySource = local ? filename : !original.isEmpty() ? original : name.isEmpty() ? url : QString();
    subtitlesToAdd.clear();
    trackRequest = 0;
    updateTracks(nullptr);
    customTitle=name; label=local?QFileInfo(url).fileName():name.isEmpty()?source.host():name;
    pos=total=0;loaded=false;emit timeChanged(); emit state();
    set("referrer",referrer);
    set("user-agent",referrer.isEmpty()?"etherMPV":"Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 Chrome/131.0.0.0 Safari/537.36");
    set("pause","no");
    audioToAdd=audio;
    loadingRequest = ++sequence;
    command({"loadfile",media,"replace"}, loadingRequest);
}
double Player::displayAspect() const
{
    const double w = telemetry.value("video-out-params/dw").toDouble();
    const double h = telemetry.value("video-out-params/dh").toDouble();
    if (w <= 0 || h <= 0) return 0;
    const auto rotation = telemetry.value("video-out-params/rotate").toInt();
    return rotation % 180 == 0 ? w / h : h / w;
}
void Player::toggle(){command({"cycle","pause"});}
void Player::seek(double seconds){command({"seek",QString::number(qMax(0.,seconds),'f',3),"absolute+exact"});}
void Player::setVolume(double v){set("volume",QString::number(qBound(0.,v,130.)));}
void Player::setSpeed(double v){
    if (qIsFinite(v)) set("speed",QString::number(qBound(0.25,v,4.)));
}
void Player::addSubtitle(QUrl url)
{
    if (!url.isLocalFile() || !QFileInfo(url.toLocalFile()).isFile()) {
        emit message(tr("找不到外挂字幕文件"));
        return;
    }
    const auto path = QFileInfo(url.toLocalFile()).absoluteFilePath();
    if (!loaded || trackRequest) {
        if (pending.isEmpty() && !loadingRequest && label.isEmpty())
            emit message(tr("请先打开视频"));
        else if (!subtitlesToAdd.contains(path))
            subtitlesToAdd.append(path);
        return;
    }
    for (const auto &track : std::as_const(subtitleList)) {
        const auto item = track.toMap();
        if (item.value("file").toString() == path) {
            selectSubtitle(item.value("id").toInt());
            return;
        }
    }
    command({"sub-add", path, "select"});
}

void Player::selectSubtitle(int id)
{
    if (!loaded) return;
    if (id == 0) {
        set("file-local-options/sid", "no");
        recent.rememberSubtitle(historySource, 0, {});
        return;
    }
    for (const auto &track : std::as_const(subtitleList)) {
        const auto item = track.toMap();
        if (item.value("id").toInt() == id) {
            set("file-local-options/sid", QString::number(id));
            set("file-local-options/sub-visibility", "yes");
            recent.rememberSubtitle(historySource, id, item.value("file").toString());
            return;
        }
    }
}

void Player::selectAudio(int id)
{
    if (!loaded) return;
    for (const auto &track : std::as_const(audioList)) {
        if (track.toMap().value("id").toInt() == id) {
            set("file-local-options/aid", QString::number(id));
            return;
        }
    }
}

void Player::updateTracks(const mpv_node *tracks)
{
    // Consume one consistent track-list snapshot instead of querying mpv
    // synchronously for every field on every track.
    QVariantList audio, subtitles;
    int nextAid = 0, nextSid = 0;
    const auto list = tracks && tracks->format == MPV_FORMAT_NODE_ARRAY ? tracks->u.list : nullptr;
    for (int i = 0; list && i < list->num; ++i) {
        const auto &node = list->values[i];
        if (node.format != MPV_FORMAT_NODE_MAP) continue;
        const auto fields = node.u.list;
        int id = 0;
        bool selected = false;
        QString type, lang, title, file;
        for (int j = 0; j < fields->num; ++j) {
            const QByteArrayView key(fields->keys[j]);
            const auto &value = fields->values[j];
            if (key == "id" && value.format == MPV_FORMAT_INT64) id = int(value.u.int64);
            if (key == "selected" && value.format == MPV_FORMAT_FLAG) selected = value.u.flag;
            if (value.format != MPV_FORMAT_STRING) continue;
            if (key == "type") type = QString::fromUtf8(value.u.string);
            if (key == "lang") lang = QString::fromUtf8(value.u.string);
            if (key == "title") title = QString::fromUtf8(value.u.string);
            if (key == "external-filename") file = QString::fromUtf8(value.u.string);
        }
        if (id <= 0 || (type != "sub" && type != "audio")) continue;
        if (!file.isEmpty() && type == "sub") {
            file = recent.normalize(file);
            if (!QDir::isAbsolutePath(file)) file.clear();
            if (title.isEmpty()) title = QFileInfo(file).fileName();
        }
        const bool sub = type == "sub";
        if (selected) (sub ? nextSid : nextAid) = id;
        const auto description = (QString::number(id) + "   " + lang + "  " + title).trimmed();
        (sub ? subtitles : audio).append(QVariantMap{{"id", id}, {"label", description},
                                                    {"file", sub ? file : QString()}});
    }
    if (subtitleList == subtitles && audioList == audio && sid == nextSid && aid == nextAid) return;
    audioList = audio;
    subtitleList = subtitles;
    aid = nextAid;
    sid = nextSid;
    emit tracksChanged();
}

void Player::restoreTracks()
{
    const auto saved = recent.subtitle(historySource);
    if (!subtitlesToAdd.isEmpty()) {
        for (const auto &path : std::exchange(subtitlesToAdd, {}))
            addSubtitle(QUrl::fromLocalFile(path));
    } else if (!saved.file.isEmpty()) {
        addSubtitle(QUrl::fromLocalFile(saved.file));
    } else if (saved.id >= 0) {
        selectSubtitle(saved.id);
    }
}
void Player::resetPacing() {
    pacing.reset();
    if (reducedAt.isEmpty()) return;
    reducedAt = {};
    settings["deband-iterations"] = 2;
    set("deband-iterations", "2");
    if (!settings.value("deband").toBool()) {
        settings["deband"] = true;
        set("deband", "yes");
    }
}

void Player::samplePacing() {
    if (!adaptive || !settings.value("deband").toBool()) return;
    if (!playing() || closing || !displayOn || !videoVisible || output.isEmpty()
        || !backend.startsWith("gpu") || frameRate() * rate < 50) {
        pacing.reset();
        return;
    }
    bool haveVideo = false, haveDecoder = false;
    const int video = telemetry.value("frame-drop-count").toInt(&haveVideo);
    const int decoder = telemetry.value("decoder-frame-drop-count").toInt(&haveDecoder);
    if (pacing.sample(pos, rate, haveVideo ? video : -1, haveDecoder ? decoder : -1)) {
        // Only the unmodified Balanced preset opts in. Keep the requested
        // stream, frame rate, scaling and comments, and never save this override.
        const bool first = reducedAt.isEmpty();
        reducedAt = output;
        if (first) {
            settings["deband-iterations"] = 1;
            set("deband-iterations", "1");
        } else {
            settings["deband"] = false;
            set("deband", "no");
        }
        if (qEnvironmentVariableIsSet("MPVDESKTOP_BENCH"))
            qInfo() << "pacing: deband passes" << (first ? 1 : 0) << "at" << pos;
    }
}

void Player::setVideoVisible(bool value)
{
    if (videoVisible == value) return;
    videoVisible = value;
    pacing.reset();
    // Do not charge skipped presentations while minimized to visible playback.
    if (qEnvironmentVariableIsSet("MPVDESKTOP_BENCH") && !closing)
        qInfo() << "progress" << pos << backend;
}

void Player::refresh(){
#ifdef Q_OS_WIN
    // Reset the idle display timer only during playback. No persistent power policy.
    if(playing() && !closing)SetThreadExecutionState(ES_DISPLAY_REQUIRED);
#endif
    auto hw=telemetry.value("hwdec-current");
    if(qEnvironmentVariableIsSet("MPVDESKTOP_BENCH") && !closing){
        if(displayOn && videoVisible && playing())
            qInfo()<<"sample"<<pos<<backend<<hw<<"dropped"<<telemetry.value("frame-drop-count")<<"dec-drop"<<telemetry.value("decoder-frame-drop-count")<<"avsync"<<telemetry.value("avsync")<<"fps"<<telemetry.value("estimated-vf-fps")
                   <<"source"<<telemetry.value("video-params/w")<<telemetry.value("video-params/h")<<frameRate()<<"output"<<output;
        else qInfo()<<"progress"<<pos<<backend;
    }
    auto size=telemetry.value("video-params/w")+"×"+telemetry.value("video-params/h");
    const auto dw=telemetry.value("video-params/dw").toInt(),dh=telemetry.value("video-params/dh").toInt();
    const bool down=dw>output.width()||dh>output.height();
    auto alg=settings.value(down?"dscale":"scale","auto").toString();
    chain=QString("输入 %1 → %2 → %3 → 已挂载 ×%4 → 放大 %5%6 → 画布 %7×%8")
        .arg(size,hw.isEmpty()||hw=="no"?"软件解码":hw,backend)
        .arg(settings.value("glsl-shaders").toStringList().size()).arg(alg,settings.value("deband").toBool()?" → 去色带":"")
        .arg(output.width()).arg(output.height());
    if(down)chain.replace("放大 ","缩小 ");
    if (!reducedAt.isEmpty())
        chain += settings.value("deband").toBool() ? QStringLiteral(" · 去色带暂时减至 1 次")
                                                   : QStringLiteral(" · 暂时关闭去色带");
    status=QString("%1   ·   %2 fps   ·   丢帧 %3   ·   A/V %4 ms   ·   %5")
        .arg(size).arg(telemetry.value("container-fps").toDouble(),0,'f',2).arg(telemetry.value("frame-drop-count")).arg(qRound(telemetry.value("avsync").toDouble()*1000)).arg(hw);
    emit state();
}
void Player::drain(){
    queued=false;
    // Do not monopolize the GUI thread on a burst of mpv property changes.
    for(int budget=64; budget>0; --budget){
        const auto *e=mpv_wait_event(core,0);
        if(e->event_id==MPV_EVENT_NONE) return;
        if(e->event_id==MPV_EVENT_SET_PROPERTY_REPLY) {
            if(e->error<0)checkWrite(e->reply_userdata,e->error);
            else writes.remove(e->reply_userdata);
        } else if (e->event_id == MPV_EVENT_COMMAND_REPLY && loadingRequest
                   && e->reply_userdata == loadingRequest) {
            loadingRequest = 0;
            if (e->error < 0) {
                label.clear();
                emit state();
                emit message(tr("播放失败 · ") + QString::fromUtf8(mpv_error_string(e->error)));
            }
        } else if(e->event_id==MPV_EVENT_FILE_LOADED){
            // Another loadfile may already be queued behind an old file's events.
            if (loadingRequest || closing) continue;
            loaded=true;
            recent.record(historySource, customTitle);
            if(!audioToAdd.isEmpty()){command({"audio-add",audioToAdd,"select"});audioToAdd.clear();}
            const double saved = recent.position(filename);
            if (saved > 0) seek(saved);
            if(resumeOnline>0){seek(resumeOnline);resumeOnline=0;}
            // With advanced render control the GUI must never block on mpv.
            // Request a snapshot even when the new tracks equal the last file's.
            trackRequest = ++sequence;
            if (mpv_get_property_async(core, trackRequest, "track-list", MPV_FORMAT_NODE) < 0) {
                trackRequest = 0;
                restoreTracks();
            }
            refresh();rtxDelay.start(160);
        } else if (e->event_id == MPV_EVENT_GET_PROPERTY_REPLY && trackRequest
                   && e->reply_userdata == trackRequest) {
            trackRequest = 0;
            if (!loaded || closing) continue;
            const auto *p = static_cast<mpv_event_property *>(e->data);
            if (e->error >= 0 && p && p->format == MPV_FORMAT_NODE && p->data)
                updateTracks(static_cast<mpv_node *>(p->data));
            restoreTracks();
        } else if(e->event_id==MPV_EVENT_SEEK || e->event_id==MPV_EVENT_PLAYBACK_RESTART){
            pacing.reset();
        } else if(e->event_id==MPV_EVENT_END_FILE){
            auto *end=static_cast<mpv_event_end_file*>(e->data);
            if (loadingRequest && !closing) continue;
            loaded=false;
            trackRequest = 0;
            updateTracks(nullptr);
            if(closing){
                if(qEnvironmentVariableIsSet("MPVDESKTOP_BENCH"))qInfo()<<"Playback stopped";
                emit stoppedForClose();
                continue;
            }
            if(end->reason==MPV_END_FILE_REASON_ERROR) {label.clear();emit message("播放失败 · "+QString::fromUtf8(mpv_error_string(end->error)));}
            if(end->reason==MPV_END_FILE_REASON_EOF){
                recent.savePosition(filename, 0);
                label.clear();chain.clear();status.clear();pos=total=0;emit timeChanged();
                emit finished();
            }
            emit state();
        } else if(e->event_id==MPV_EVENT_PROPERTY_CHANGE){
            auto *p=static_cast<mpv_event_property*>(e->data);
            QByteArray key=p->name;
            if(e->reply_userdata==42){
                if(p->data && p->format==MPV_FORMAT_STRING)telemetry[key]=QString::fromUtf8(*static_cast<char**>(p->data));
                else telemetry.remove(key);
                if (key.startsWith("video-out-params/")) emit displayAspectChanged();
                continue;
            }
            if (key == "track-list") {
                if (loaded && !trackRequest && p->format == MPV_FORMAT_NODE && p->data) {
                    const auto previousSid = sid;
                    updateTracks(static_cast<mpv_node *>(p->data));
                    if (sid && sid != previousSid) {
                        for (const auto &track : std::as_const(subtitleList)) {
                            const auto item = track.toMap();
                            if (item.value("id").toInt() == sid)
                                recent.rememberSubtitle(historySource, sid, item.value("file").toString());
                        }
                    }
                }
                continue;
            }
            if(!p->data)continue;
            if(p->format==MPV_FORMAT_FLAG){paused=*static_cast<int*>(p->data);pacing.reset();}
            if(p->format==MPV_FORMAT_DOUBLE){
                double v=*static_cast<double*>(p->data);
                if(key=="time-pos"){pos=v;emit timeChanged();continue;}
                if(key=="duration")total=v;
                if(key=="speed" && rate!=v){rate=v;resetPacing();}
                if(key=="volume")vol=v;
            }
            emit state();
        } else if(e->event_id==MPV_EVENT_LOG_MESSAGE){
            auto *log=static_cast<mpv_event_log_message*>(e->data);
            QByteArray line=log->text;
            if(line.contains("d3d11vpp")&&line.contains("fail")){rtxInfo="驱动拒绝了增强请求";emit state();}
            if(line.contains("shader") && log->log_level<=MPV_LOG_LEVEL_ERROR)emit message("着色器编译失败，请检查当前画质档位");
            if(!line.contains("://") && !line.toLower().contains("cookie") && !line.toLower().contains("authorization") && log->log_level<=MPV_LOG_LEVEL_WARN)
                qWarning().noquote()<<log->prefix<<line.trimmed().left(250);
        } else if(e->error<0 && e->event_id==MPV_EVENT_COMMAND_REPLY)emit message(QString::fromUtf8(mpv_error_string(e->error)));
    }
    if(!queued.exchange(true))QMetaObject::invokeMethod(this,&Player::drain,Qt::QueuedConnection);
}
