#include "Player.h"
#include "account/BiliAccount.h"
#include "account/BiliLibrary.h"
#include "VideoSurface.h"
#include "SeekPreview.h"
#include "ShortcutMap.h"
#include "render/PerformanceMonitor.h"
#include "danmaku/Danmaku.h"
#include "render/RenderProfiles.h"
#include "online/OnlineResolver.h"
#include <QGuiApplication>
#include <QFileOpenEvent>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickStyle>
#include <QScreen>
#include <QSurfaceFormat>
#include <QUrlQuery>
#include <QDir>
#include <QSettings>
#include <QTemporaryDir>
#include <QIcon>
#include <QFileInfo>
#include <clocale>
#include <optional>
#ifdef Q_OS_WIN
#include <QAbstractNativeEventFilter>
#include <QPlatformSurfaceEvent>
#include "DisplayPower.h"

class DisplayMonitor final : public QObject, public QAbstractNativeEventFilter {
    QQuickWindow *window;
    Player &player;
    HPOWERNOTIFY registration=nullptr;
    bool stopping=false;
    void subscribe(){
        registration=RegisterPowerSettingNotification(reinterpret_cast<HWND>(window->winId()),
            &DisplayPower::setting,DEVICE_NOTIFY_WINDOW_HANDLE);
        if(!registration)qWarning()<<"Display state unavailable"<<GetLastError();
    }
    void unsubscribe(){
        if(registration)UnregisterPowerSettingNotification(registration);
        registration=nullptr;
        player.setDisplayOn(false);
    }
    bool eventFilter(QObject *,QEvent *event) override {
        if(event->type()==QEvent::PlatformSurface){
            auto surface=static_cast<QPlatformSurfaceEvent*>(event);
            if(surface->surfaceEventType()==QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed)
                unsubscribe();
            else if(!registration)subscribe();
        }
        return false;
    }
    bool nativeEventFilter(const QByteArray &,void *message,qintptr *) override {
        auto *msg=static_cast<MSG*>(message);
        if(stopping || msg->message!=WM_POWERBROADCAST)return false;
        using DisplayPower::Event;
        const auto event=DisplayPower::classify(msg->wParam,msg->lParam);
        if(event==Event::Ignore)return false;
        player.setDisplayOn(event==Event::On);
        if(qEnvironmentVariableIsSet("MPVDESKTOP_BENCH"))
            qInfo()<<"display"<<(event==Event::On?"on":event==Event::Dim?"dim":"off");
        if(event==Event::Stop){
            stopping=true;
            player.prepareClose();
            QTimer::singleShot(0,window,&QWindow::close);
        }
        return false;
    }
public:
    DisplayMonitor(QQuickWindow *w,Player &p):window(w),player(p){
        qApp->installNativeEventFilter(this);
        subscribe();
        window->installEventFilter(this);
    }
    ~DisplayMonitor() override {
        qApp->removeNativeEventFilter(this);
        unsubscribe();
    }
};
#endif

class DesktopApp: public QGuiApplication {
public:
    using QGuiApplication::QGuiApplication;
    Player *session=nullptr;
    QStringList deferred;
    bool event(QEvent *e) override {
        if(e->type()==QEvent::FileOpen){
            auto request=static_cast<QFileOpenEvent*>(e)->url().toString(QUrl::FullyEncoded);
            if(session) emit session->requestOpen(request);else deferred<<request;
            return true;
        }
        return QGuiApplication::event(e);
    }
};
int main(int argc,char **argv) {
    QCoreApplication::setOrganizationName("MpvDesktop");
    QCoreApplication::setApplicationName("MpvDesktop");
#ifdef Q_OS_WIN
    // Keep WARP rendering and D3D11 teardown on the same GUI thread.
    if(qEnvironmentVariableIntValue("QSG_RHI_PREFER_SOFTWARE_RENDERER") &&
       !qEnvironmentVariableIsSet("QSG_RENDER_LOOP"))qputenv("QSG_RENDER_LOOP","basic");
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);
#else
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    QSurfaceFormat format;
    format.setVersion(4,1);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setDepthBufferSize(24);
    format.setStencilBufferSize(8);
    format.setSwapInterval(qEnvironmentVariableIsSet("MPVDESKTOP_IMMEDIATE") ? 0 : 1);
    QSurfaceFormat::setDefaultFormat(format);
#endif
    DesktopApp app(argc,argv);
    setlocale(LC_NUMERIC,"C");
    QQuickStyle::setStyle("Basic");
    app.setApplicationDisplayName("etherMPV");
#ifndef Q_OS_MACOS
    app.setWindowIcon(QIcon(":/icons/mark.svg"));
#endif
    registerDanmakuTypes();
    qmlRegisterType<VideoSurface>("Desktop",1,0,"VideoSurface");
    qmlRegisterType<SeekPreview>("Desktop",1,0,"SeekPreview");
    auto args=app.arguments().mid(1);
    bool safe=args.removeAll("--safe")>0;
    const bool benchmark = qEnvironmentVariableIsSet("MPVDESKTOP_BENCH");
    // Keep the QML settings used by automated playback separate from real preferences.
    std::optional<QTemporaryDir> benchmarkSettings;
    if (benchmark) {
        benchmarkSettings.emplace();
        if (!benchmarkSettings->isValid()) return 5;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, benchmarkSettings->path());
    }
    Player session(safe);
    PerformanceMonitor performance(session.handle());
    VideoSurface::session=&session;
    RenderProfiles profiles;
    QNetworkAccessManager loginNetwork;
    ShortcutMap shortcuts(!benchmark && !safe);
    BiliAccount account(loginNetwork, benchmark ? BiliAccount::Storage::Memory : BiliAccount::Storage::Platform);
    OnlineResolver online;
    BiliLibrary library(account, *online.networkManager());
    QObject::connect(&profiles,&RenderProfiles::applyRequested,&session,&Player::setOptions);
    QObject::connect(&app,&QCoreApplication::aboutToQuit,&session,&Player::snapshotPosition);
    if(qEnvironmentVariableIsSet("MPVDESKTOP_PRESET"))profiles.select(qEnvironmentVariableIntValue("MPVDESKTOP_PRESET"));
    profiles.apply();
    QQmlApplicationEngine engine;
#ifdef Q_OS_WIN
    const auto bundledQml = QCoreApplication::applicationDirPath() + QStringLiteral("/qml");
    if (QDir(bundledQml).exists())
        engine.addImportPath(bundledQml);
#endif
    engine.rootContext()->setContextProperty("player",&session);
    engine.rootContext()->setContextProperty("mediaHistory", session.history());
    engine.rootContext()->setContextProperty("keymap", &shortcuts);
    engine.rootContext()->setContextProperty("performanceMonitor", &performance);
    engine.rootContext()->setContextProperty("profiles",&profiles);
    engine.rootContext()->setContextProperty("online",&online);
    engine.rootContext()->setContextProperty("account",&account);
    engine.rootContext()->setContextProperty("biliLibrary",&library);
    // Place a benchmark on the requested display before making the window visible.
    QScreen *testScreen = nullptr;
    if (benchmark && qEnvironmentVariable("MPVDESKTOP_BENCH_SCREEN") == "secondary") {
        for (auto *screen : app.screens()) {
            if (screen != app.primaryScreen()) {
                testScreen = screen;
                break;
            }
        }
        if (!testScreen) {
            qWarning() << "No secondary screen available";
            return 4;
        }
        engine.setInitialProperties({{"visible", false}});
    }
    engine.load(QUrl("qrc:/Main.qml"));
    if(engine.rootObjects().isEmpty())return 1;
    auto window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if(!window)return 1;
    if (testScreen) {
        window->setScreen(testScreen);
        window->setPosition(testScreen->availableGeometry().center() - QPoint(window->width()/2, window->height()/2));
        window->show();
        qInfo() << "Benchmark screen" << window->screen()->name() << window->geometry();
    }
    performance.setWindow(window);
    QObject::connect(window, &QWindow::visibilityChanged, &session, [&session](QWindow::Visibility visibility) {
        session.setVideoVisible(visibility != QWindow::Hidden && visibility != QWindow::Minimized);
    });
#ifdef Q_OS_WIN
    DisplayMonitor monitor(window,session);
#endif
    auto open=[&](QString raw) {
        if(QFileInfo(raw).isAbsolute() && QFileInfo(raw).isFile())
            raw=QUrl::fromLocalFile(raw).toString(QUrl::FullyEncoded);
        QUrl url(raw);
        if(url.scheme()=="mpvdesktop"){
            if(url.host()!="open")return;
            QString target=QUrlQuery(url).queryItemValue("url",QUrl::FullyDecoded);
            if(!online.supportsUrl(target))return;
            raw=target;
        }
        QMetaObject::invokeMethod(window,"openSource",Q_ARG(QVariant,QVariant(raw)));
    };
    QObject::connect(&session,&Player::requestOpen,window,open);
    app.session=&session;
    args+=app.deferred;
    for(auto &arg:args) if(!arg.startsWith("--"))open(arg);
    if(auto initial=qEnvironmentVariable("MPVDESKTOP_INITIAL_PANEL");!initial.isEmpty())
        window->setProperty("panel",initial);
    if(qEnvironmentVariableIsSet("MPVDESKTOP_TEST_DIR")){
        QString dir=qEnvironmentVariable("MPVDESKTOP_TEST_DIR");
        QDir().mkpath(dir);
        // A slow software renderer may still be drawing when a fixed quit timer fires.
        auto capture=new QTimer(window);
        capture->setSingleShot(true);
        QObject::connect(capture,&QTimer::timeout,window,[window,dir,capture,&session,i=0,retries=0]() mutable {
            const auto frame=window->grabWindow();
            qInfo()<<"Smoke"<<i<<session.position()<<session.stats()<<frame.size();
            if(frame.isNull() && ++retries<=3){capture->start(500);return;}
            if(!frame.save(dir+"/"+QString::number(i)+".png")){
                QCoreApplication::exit(2);
                return;
            }
            if(++i==3){QTimer::singleShot(100,window,&QWindow::close);return;}
            window->setProperty("panel",i==1?"render":"comments");
            retries=0;
            capture->start(1500);
        });
        capture->start(2500);
        QTimer::singleShot(30000,window,[]{QCoreApplication::exit(3);});
    } else if(benchmark) {
        const auto seconds=qBound(5,qEnvironmentVariableIntValue("MPVDESKTOP_BENCH"),7200);
        if (qEnvironmentVariableIntValue("MPVDESKTOP_BENCH_FULLSCREEN"))
            window->showFullScreen();
        QTimer::singleShot(seconds*1000,window,[window] {
            if (const auto *layer = window->findChild<QQuickItem *>("danmakuLayer"))
                qInfo() << "comments" << layer->property("count").toInt() << "visible" << layer->isVisible();
            window->close();
        });
    }
    int ret=app.exec();
    app.session=nullptr;
#ifdef Q_OS_WIN
    window->setPersistentSceneGraph(false);
    window->setPersistentGraphics(false);
    window->hide();
    window->releaseResources();
#endif
    return ret;
}
