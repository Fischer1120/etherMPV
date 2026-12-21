#pragma once
#include <QQuickItem>
class Player;
class VideoSurface : public QQuickItem {
    Q_OBJECT
public:
    VideoSurface();
    static Player *session;
protected:
    QSGNode *updatePaintNode(QSGNode *, UpdatePaintNodeData *) override;
};
