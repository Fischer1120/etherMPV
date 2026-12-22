#include "Player.h"
#include <QSettings>
#include <QStandardPaths>
#include <QDir>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QDebug>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

static QString historyKey(const QString &file) {
    return "position/" + QString::fromLatin1(QCryptographicHash::hash(file.toUtf8(),QCryptographicHash::Sha256).toHex());
}

Player::Player(bool safe):safeMode(safe) {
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
    mpv_observe_property(core,0,"track-list",MPV_FORMAT_NONE);
    for (auto name:{"video-params/w","video-params/h","video-params/dw","video-params/dh",
                    "video-params/gamma","hwdec-current","container-fps","frame-drop-count",
                    "decoder-frame-drop-count","avsync","estimated-vf-fps","video-out-params/w","video-out-params/h"})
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
void Player::command(QStringList args){
    QList<QByteArray> buf;
    QList<const char*> ptr;
    for(auto &v:args) buf.append(v.toUtf8());
    for(auto &v:buf) ptr.append(v.constData());
    ptr.append(nullptr);
    mpv_command_async(core,0,ptr.data());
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
QString Player::get(const char *key) const {
    auto value=mpv_get_property_string(core,key);
    QString result=QString::fromUtf8(value);
    mpv_free(value);
    return result;
}
void Player::renderReady(QString name,bool supportsRtx,bool outputHdr) {
    resetPacing();
    initialized=!name.isEmpty();
    backend=name; nvidia=supportsRtx; hdr=outputHdr;
    if(!initialized) emit message("图形接口初始化失败，请检查 GPU 驱动");
    else {
        qInfo()<<"Renderer:"<<backend;
        if(!pending.isEmpty()) {auto req=pending; pending.clear(); open(req[0],req[1],req[2],req[3]);}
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
        int w=get("video-params/w").toInt(),h=get("video-params/h").toInt();
        if(vsr && w>0 && h>0){
            double scale=qMin(double(output.width())/w,double(output.height())/h);
            if(scale>1.001) filters<<"scaling-mode=nvidia"<<"scale="+QString::number(qMin(4.,scale),'f',4);
            else notes<<"当前画面无需放大";
        }
        QString gamma=get("video-params/gamma");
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
QStringList Player::recent() const { return QSettings().value("recent").toStringList(); }
void Player::snapshotPosition(){
    if(!qEnvironmentVariableIsSet("MPVDESKTOP_BENCH")&&loaded&&!filename.isEmpty()&&total>0) QSettings().setValue(historyKey(filename),pos>5 && pos<total-8?pos:0);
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
void Player::open(QString url,QString audio,QString referrer,QString name) {
    if(!initialized){pending={url,audio,referrer,name};return;}
    if(!name.isEmpty() && name==customTitle && total>0 && pos>0) resumeOnline=pos;
    else resumeOnline=0;
    QUrl source(url);
    if(source.isLocalFile()) url=source.toLocalFile();
    const bool local=QFileInfo(url).isFile();
    if(!local && !(source.isValid() && (source.scheme()=="http"||source.scheme()=="https") && !source.host().isEmpty())){
        emit message("无法打开这个文件或链接");return;
    }
    snapshotPosition();
    resetPacing();
    filename=local?QFileInfo(url).absoluteFilePath():QString();
    if(local && !qEnvironmentVariableIsSet("MPVDESKTOP_BENCH")){auto list=recent();list.removeAll(filename); list.prepend(filename); QSettings().setValue("recent",list.mid(0,12));}
    customTitle=name; label=local?QFileInfo(url).fileName():name.isEmpty()?source.host():name;
    pos=total=0;loaded=false;emit timeChanged(); emit state();
    set("referrer",referrer);
    set("user-agent",referrer.isEmpty()?"etherMPV":"Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 Chrome/131.0.0.0 Safari/537.36");
    set("pause","no");
    command({"loadfile",local?filename:url,"replace"});
    audioToAdd=audio;
}
void Player::toggle(){command({"cycle","pause"});}
void Player::seek(double seconds){command({"seek",QString::number(qMax(0.,seconds),'f',3),"absolute+exact"});}
void Player::setVolume(double v){set("volume",QString::number(qBound(0.,v,130.)));}
void Player::setSpeed(double v){set("speed",QString::number(qBound(0.25,v,4.)));}
void Player::addSubtitle(QUrl url){if(url.isLocalFile())command({"sub-add",url.toLocalFile(),"select"});}
void Player::selectTrack(int i){
    if(i>=0 && i<trackKeys.size()) set(trackKeys[i].section(':',0,0),trackKeys[i].section(':',1,1));
}
void Player::updateTracks(){
    trackNames.clear();trackKeys.clear();
    int n=get("track-list/count").toInt();
    for(int i=0;i<n;i++){
        QByteArray k="track-list/"+QByteArray::number(i)+"/";
        QString t=get(k+"type"), id=get(k+"id");
        if(t!="audio"&&t!="sub")continue;
        trackKeys<<(t=="audio"?"aid:":"sid:")+id;
        trackNames<<(get(k+"selected")=="yes"?"✓ ":"  ")+(t=="audio"?QString("音轨 "):QString("字幕 "))+id+"  "+get(k+"lang")+" "+get(k+"title");
    }
    trackKeys<<"sid:no";trackNames<<"关闭字幕";emit state();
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

void Player::refresh(){
#ifdef Q_OS_WIN
    // Reset the idle display timer only during playback. No persistent power policy.
    if(playing() && !closing)SetThreadExecutionState(ES_DISPLAY_REQUIRED);
#endif
    auto hw=telemetry.value("hwdec-current");
    if(qEnvironmentVariableIsSet("MPVDESKTOP_BENCH") && !closing){
        if(displayOn && playing())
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
        } else if(e->event_id==MPV_EVENT_FILE_LOADED){
            loaded=true;
            if(!audioToAdd.isEmpty()){command({"audio-add",audioToAdd,"select"});audioToAdd.clear();}
            if(!filename.isEmpty() && !qEnvironmentVariableIsSet("MPVDESKTOP_BENCH")){
                double saved=QSettings().value(historyKey(filename)).toDouble();
                if(saved>0) seek(saved);
            }
            if(resumeOnline>0){seek(resumeOnline);resumeOnline=0;}
            updateTracks();refresh();rtxDelay.start(160);
        } else if(e->event_id==MPV_EVENT_SEEK || e->event_id==MPV_EVENT_PLAYBACK_RESTART){
            pacing.reset();
        } else if(e->event_id==MPV_EVENT_END_FILE){
            auto *end=static_cast<mpv_event_end_file*>(e->data);
            loaded=false;
            if(closing){
                if(qEnvironmentVariableIsSet("MPVDESKTOP_BENCH"))qInfo()<<"Playback stopped";
                emit stoppedForClose();
                continue;
            }
            if(end->reason==MPV_END_FILE_REASON_ERROR) {label.clear();emit message("播放失败 · "+QString::fromUtf8(mpv_error_string(end->error)));}
            if(end->reason==MPV_END_FILE_REASON_EOF){
                if(!filename.isEmpty() && !qEnvironmentVariableIsSet("MPVDESKTOP_BENCH"))
                    QSettings().remove(historyKey(filename));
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
                continue;
            }
            if(key=="track-list"){if(loaded)updateTracks();continue;}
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
