#include "VideoSurface.h"
#include "Player.h"
#include <QQuickWindow>
#include <QGuiApplication>
#include <QSGSimpleTextureNode>
#include <QSGTexture>
#include <QtQuick/qsgtexture_platform.h>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#ifdef Q_OS_MACOS
#include <dlfcn.h>
#endif
#include <QQuickOpenGLUtils>
#include <QPointer>
#include <QScreen>
#include <mpv/render.h>
#include <mpv/render_gl.h>
#ifdef Q_OS_WIN
#include <d3d11.h>
#include <mpv/render_d3d11.h>
#endif
#ifdef Q_OS_MACOS
QByteArray macScreenIcc(WId window);
#endif

Player *VideoSurface::session=nullptr;
VideoSurface::VideoSurface() {setFlag(ItemHasContents);}
namespace {
void *proc(void*,const char *name){
    auto *gl=QOpenGLContext::currentContext();
    if(!gl)return nullptr;
#ifdef Q_OS_MACOS
    static auto *library=dlopen("/System/Library/Frameworks/OpenGL.framework/OpenGL",RTLD_LOCAL|RTLD_LAZY);
    if(library)
        return dlsym(library,name);

#endif
    auto value=gl->getProcAddress(name);
    return reinterpret_cast<void*>(value);
}

class VideoNode final: public QObject, public QSGSimpleTextureNode {
    QQuickWindow *window;
    VideoSurface *item;
    Player *player;
    mpv_render_context *context=nullptr;
    std::unique_ptr<QSGTexture> textureRef;
    QSize size;
    bool resized=true;
    std::atomic_bool notified{false};
#ifdef Q_OS_WIN
    ID3D11Device *device=nullptr;
    ID3D11Texture2D *surface=nullptr;
    ID3D11DeviceContext *immediate=nullptr;
    bool software=false;
    QImage pixels;
#else
    std::unique_ptr<QOpenGLFramebufferObject> surface;
#endif
    static void wake(void *ptr){
        auto self=static_cast<VideoNode*>(ptr);
        if(!self->notified.exchange(true))
            QMetaObject::invokeMethod(self->window, &QQuickWindow::update, Qt::QueuedConnection);
    }
public:
    VideoNode(VideoSurface *surfaceItem,QQuickWindow *w,Player *p):window(w),item(surfaceItem),player(p) {
        setFiltering(QSGTexture::Linear);
        bool nvidia=false,compat=qEnvironmentVariableIsSet("MPVDESKTOP_COMPAT");
#ifdef Q_OS_WIN
        device=static_cast<ID3D11Device*>(w->rendererInterface()->getResource(w,QSGRendererInterface::DeviceResource));
        if(!device)return;
        device->GetImmediateContext(&immediate);
        IDXGIDevice *dxgi=nullptr;
        if(SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice),reinterpret_cast<void**>(&dxgi)))){
            IDXGIAdapter *adapter=nullptr;
            if(SUCCEEDED(dxgi->GetAdapter(&adapter))){
                DXGI_ADAPTER_DESC desc{};
                adapter->GetDesc(&desc); nvidia=desc.VendorId==0x10de;
                // On WARP, keep libmpv off Qt's software D3D device. Both GPU
                // renderers can stall while releasing that shared device.
                software=desc.VendorId==0x1414 && desc.DeviceId==0x008c;
                adapter->Release();
            }
            dxgi->Release();
        }
        mpv_d3d11_init_params init{device};
        mpv_render_param platform{MPV_RENDER_PARAM_D3D11_INIT_PARAMS,&init};
        const char *api=MPV_RENDER_API_TYPE_D3D11;
#else
        auto *gl=QOpenGLContext::currentContext();
        if(!gl)return;
        // Resolve lazy CGL dispatch before libplacebo negotiates the desktop GL version.
        const auto *version=gl->functions()->glGetString(GL_VERSION);
        if(!version)return;
        qInfo()<<"OpenGL"<<reinterpret_cast<const char *>(version);
        mpv_opengl_init_params init{proc,nullptr};
        mpv_render_param platform{MPV_RENDER_PARAM_OPENGL_INIT_PARAMS,&init};
        const char *api=MPV_RENDER_API_TYPE_OPENGL;
#endif
        mpv_render_param display{MPV_RENDER_PARAM_INVALID,nullptr};
#ifdef Q_OS_LINUX
#if defined(QT_FEATURE_wayland) && QT_FEATURE_wayland == 1
        if(auto *native=qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
            display={MPV_RENDER_PARAM_WL_DISPLAY,native->display()};
#endif
#if defined(QT_FEATURE_xcb) && QT_FEATURE_xcb == 1
        if(auto *native=qGuiApp->nativeInterface<QNativeInterface::QX11Application>())
            display={MPV_RENDER_PARAM_X11_DISPLAY,native->display()};
#endif
#endif
        QString name;
#ifdef Q_OS_WIN
        if(software){
            char sw[]=MPV_RENDER_API_TYPE_SW;
            mpv_render_param params[]={{MPV_RENDER_PARAM_API_TYPE,sw},{MPV_RENDER_PARAM_INVALID,nullptr}};
            int err=mpv_render_context_create(&context,p->handle(),params);
            if(err>=0)name=QStringLiteral("sw");
            else qWarning()<<"Software renderer:"<<mpv_error_string(err);
        }else
#endif
        for(auto mode:{MPV_RENDER_RENDERER_GPU_NEXT,MPV_RENDER_RENDERER_GPU}){
            if(compat && QByteArray(mode)=="gpu-next")continue;
            // vo-passes is dispatched on the render thread. Player only issues
            // asynchronous requests and render() services even non-frame wakes.
            int advanced = 1;
            mpv_render_param params[]={{MPV_RENDER_PARAM_API_TYPE,const_cast<char*>(api)},platform,
                {MPV_RENDER_PARAM_RENDERER,const_cast<char*>(mode)}, {MPV_RENDER_PARAM_ADVANCED_CONTROL,&advanced},
                display, {MPV_RENDER_PARAM_INVALID,nullptr}};
            int err=mpv_render_context_create(&context,p->handle(),params);
            if(err>=0){name=QString::fromLatin1(mode);break;}
            qWarning()<<mode<<mpv_error_string(err);
        }
        QMetaObject::invokeMethod(p,[p,name,nvidia]{p->renderReady(name,nvidia,false);},Qt::QueuedConnection);
        if(!context)return;
        mpv_render_context_set_update_callback(context,wake,this);
        connect(w,&QQuickWindow::beforeRendering,this,&VideoNode::render,Qt::DirectConnection);
        // The compositor owns display pacing. Waiting for its frameSwapped signal
        // inside mpv as well introduces a second display interval at 60 Hz.
#ifdef Q_OS_MACOS
        connect(w,&QWindow::screenChanged,this,[this]{setICC();},Qt::QueuedConnection);
        setICC();
#endif
    }
#ifdef Q_OS_MACOS
    void setICC(){
        auto data=macScreenIcc(window->winId());
        mpv_byte_array bytes{data.data(),size_t(data.size())};
        mpv_render_context_set_parameter(context,{MPV_RENDER_PARAM_ICC_PROFILE,&bytes});
    }
#endif
    ~VideoNode() override {
        if(context) {
            if(qEnvironmentVariableIsSet("MPVDESKTOP_BENCH"))qInfo()<<"Releasing renderer";
            mpv_render_context_set_update_callback(context,nullptr,nullptr);
            if(qEnvironmentVariableIsSet("MPVDESKTOP_BENCH"))qInfo()<<"Renderer callbacks detached";
            mpv_render_context_free(context);
            if(qEnvironmentVariableIsSet("MPVDESKTOP_BENCH"))qInfo()<<"Renderer released";
        }
        textureRef.reset();
#ifdef Q_OS_WIN
        if(surface)surface->Release();
        if(immediate)immediate->Release();
#endif
    }
    bool resize(QSize px){
        if(!context)return false;
        if(px==size&&textureRef)return true;
        QSize next=px.expandedTo({2,2});
#ifdef Q_OS_WIN
        if(software){
            pixels=QImage(next,QImage::Format_RGBA8888);
            if(pixels.isNull())return false;
        }
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=next.width();desc.Height=next.height();desc.MipLevels=1;desc.ArraySize=1;
        // QSGD3D11Texture wraps the native resource as an RGBA8 SRV.
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;
        desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        // libplacebo uses storage images for clears and blits on FL 11+.
        if (device->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0)
            desc.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
        ID3D11Texture2D *target=nullptr;
        if(FAILED(device->CreateTexture2D(&desc,nullptr,&target)))return false;
        auto texture=QNativeInterface::QSGD3D11Texture::fromNative(target,window,next);
        if(!texture){target->Release();return false;}
        if(surface)surface->Release();
        surface=target;
#else
        auto fbo=std::make_unique<QOpenGLFramebufferObject>(next, QOpenGLFramebufferObject::NoAttachment,GL_TEXTURE_2D,GL_RGBA8);
        if(!fbo->isValid())return false;
        auto texture=QNativeInterface::QSGOpenGLTexture::fromNative(fbo->texture(),window,next);
        if(!texture)return false;
        surface=std::move(fbo);
#endif
        setTexture(texture);
        textureRef.reset(texture);
        size=next;resized=true;
        auto p=player;
        QMetaObject::invokeMethod(p,[p,next]{p->setOutputSize(next);},Qt::QueuedConnection);
        return true;
    }
    void render(){
        if(!context||!surface)return;
        bool requested=notified.exchange(false);
        if(!requested&&!resized)return;
        auto changes=mpv_render_context_update(context);
        if(!resized&&!(changes&MPV_RENDER_UPDATE_FRAME))return;
        resized=false;
#ifdef Q_OS_WIN
        if(software){
            int dims[]={size.width(),size.height()},block=0;
            char format[]="rgb0";
            size_t stride=size_t(pixels.bytesPerLine());
            mpv_render_param params[]={{MPV_RENDER_PARAM_SW_SIZE,dims},
                {MPV_RENDER_PARAM_SW_FORMAT,format},{MPV_RENDER_PARAM_SW_STRIDE,&stride},
                {MPV_RENDER_PARAM_SW_POINTER,pixels.bits()},{MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME,&block},
                {MPV_RENDER_PARAM_INVALID,nullptr}};
            int err=mpv_render_context_render(context,params);
            if(err<0){qWarning()<<"Software render:"<<mpv_error_string(err);return;}
            // rgb0 leaves the fourth byte undefined. Qt expects opaque RGBA.
            for(int y=0;y<dims[1];++y){
                auto *row=pixels.scanLine(y);
                for(int x=0;x<dims[0];++x)row[x*4+3]=255;
            }
            window->beginExternalCommands();
            immediate->UpdateSubresource(surface,0,nullptr,pixels.constBits(),UINT(stride),0);
            window->endExternalCommands();
            return;
        }
#endif
        window->beginExternalCommands();
#ifdef Q_OS_WIN
        immediate->ClearState();
        mpv_d3d11_fbo fbo{surface};
        mpv_render_param target{MPV_RENDER_PARAM_D3D11_FBO,&fbo};
#else
        QQuickOpenGLUtils::resetOpenGLState();
        mpv_opengl_fbo fbo{int(surface->handle()),size.width(),size.height(),GL_RGBA8};
        mpv_render_param target{MPV_RENDER_PARAM_OPENGL_FBO,&fbo};
#endif
        int block=0;
        mpv_render_param params[]={target,{MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME,&block},{MPV_RENDER_PARAM_INVALID,nullptr}};
        int error=mpv_render_context_render(context,params);
        if(error<0)qWarning()<<"Render:"<<mpv_error_string(error);
#ifdef Q_OS_WIN
        immediate->ClearState();
#else
        QOpenGLFramebufferObject::bindDefault();
        QQuickOpenGLUtils::resetOpenGLState();
#endif
        window->endExternalCommands();

    }
};
}
QSGNode *VideoSurface::updatePaintNode(QSGNode *previous,UpdatePaintNodeData*){
    auto node=static_cast<VideoNode*>(previous);
    if(!node) node=new VideoNode(this,window(),session);
    if(!node->resize((boundingRect().size()*window()->effectiveDevicePixelRatio()).toSize())){
        delete node;return nullptr;
    }
    node->setRect(boundingRect());
    node->markDirty(QSGNode::DirtyMaterial);
    return node;
}
