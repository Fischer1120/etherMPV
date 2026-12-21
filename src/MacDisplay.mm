#include <AppKit/AppKit.h>
#include <QByteArray>
#include <QtGui/qwindowdefs.h>
QByteArray macScreenIcc(WId id) {
    @autoreleasepool {
        NSView *view = (__bridge NSView *)(void *)id;
        NSData *data = view.window.screen.colorSpace.ICCProfileData;
        return QByteArray((const char*)data.bytes, data.length);
    }
}
