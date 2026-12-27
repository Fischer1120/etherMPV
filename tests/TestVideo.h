// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QFile>

// Synthetic 4 fps YUV420 with a color change halfway through. No codecs or fixtures needed.
inline bool writeTestVideo(const QString &path, bool redFirst = true, int seconds = 4)
{
    QByteArray video("YUV4MPEG2 W64 H36 F4:1 Ip A1:1 C420jpeg\n");
    for (int frame = 0; frame < seconds * 4; ++frame) {
        const bool red = (frame < seconds * 2) == redFirst;
        video += "FRAME\n";
        video += QByteArray(64 * 36, char(red ? 81 : 41));
        video += QByteArray(32 * 18, char(red ? 90 : 240));
        video += QByteArray(32 * 18, char(red ? 240 : 110));
    }
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(video) == video.size();
}
