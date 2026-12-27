import QtQuick
import QtQuick.Controls
import Desktop 1.0
import "render"

ScaleBar {
    id: slider
    required property var session
    required property var comments
    required property real previewHeight
    required property bool showPreview

    objectName: "progress"
    from: 0
    to: Math.max(0.001, session.duration)
    enabled: session.duration > 0
    value: session.position
    live: false
    Accessible.name: "播放进度"
    onPressedChanged: if (!pressed && enabled) session.seek(valueAt(position))
    HoverHandler { id: hover }
    readonly property bool previewing: showPreview && enabled && (hover.hovered || pressed)
    readonly property real fraction: {
        if (pressed) return position
        const p = (hover.point.position.x - leftPadding - handle.width / 2) / Math.max(1, availableWidth - handle.width)
        return Math.max(0, Math.min(1, mirrored ? 1 - p : p))
    }
    readonly property real seconds: valueAt(fraction)
    function timestamp(time) {
        const ms = Math.max(0, Math.round(time * 1000))
        const s = Math.floor(ms / 1000)
        const h = Math.floor(s / 3600)
        return (h > 0 ? h + ":" : "") + String(Math.floor(s / 60) % 60).padStart(2, "0")
            + ":" + String(s % 60).padStart(2, "0") + "." + String(ms % 1000).padStart(3, "0")
    }

    // Only rebuild the distribution when the media or comment stream changes.
    Canvas {
        id: density
        objectName: "commentDensity"
        visible: slider.enabled && slider.comments.count > 0
        z: -1
        x: slider.leftPadding + slider.handle.width / 2
        width: Math.max(1, slider.availableWidth - slider.handle.width)
        height: 16
        y: slider.height / 2 - height
        readonly property int revision: slider.comments.densityRevision
        readonly property real duration: slider.session.duration
        onRevisionChanged: requestPaint()
        onDurationChanged: requestPaint()
        onVisibleChanged: if (visible) requestPaint()
        onWidthChanged: requestPaint()
        onPaint: {
            const c = getContext("2d")
            c.clearRect(0, 0, width, height)
            if (!visible || duration <= 0) return
            const values = slider.comments.densityBins(duration, Math.max(1, Math.min(240, Math.floor(width / 3))))
            // Smooth adjacent bins so evenly spaced comments form a steady level.
            const levels = []
            for (let i = 0; i < values.length; ++i) {
                levels.push((values[i-2] || 0) + 2 * (values[i-1] || 0) + 3 * values[i]
                    + 2 * (values[i+1] || 0) + (values[i+2] || 0))
            }
            const peak = Math.max(0, ...levels)
            if (!peak) return
            const dx = width / values.length
            c.beginPath()
            c.moveTo(0, height)
            let y = height
            for (let i = 0; i < levels.length; ++i) {
                const next = height * (1 - Math.sqrt(levels[i] / peak))
                c.quadraticCurveTo((i - 0.5) * dx, y, i * dx, (y + next) / 2)
                y = next
            }
            c.quadraticCurveTo(width - dx / 2, y, width, height)
            c.closePath()
            c.fillStyle = "#7291bbff"
            c.fill()
        }
    }
    Rectangle {
        id: card
        visible: slider.previewing
        width: frame.visible ? frame.width + 8 : time.implicitWidth + 20
        height: frame.visible ? frame.height + 32 : 29
        x: Math.max(-16, Math.min(slider.width - width + 16,
             slider.handle.width / 2 + (slider.mirrored ? 1 - slider.fraction : slider.fraction)
             * (slider.availableWidth - slider.handle.width) - width / 2))
        y: -height - 12
        color: "#f51b1d24"
        border.color: "#505562"
        radius: 8
        SeekPreview {
            id: frame
            objectName: "seekFrame"
            source: slider.session.previewSource
            referrer: slider.session.previewReferrer
            seconds: slider.seconds
            active: card.visible && height >= 32
            visible: hasFrame
            anchors.horizontalCenter: parent.horizontalCenter
            y: 4
            width: Math.min(176, slider.width + 20)
            height: Math.max(0, Math.min(width * 9 / 16, slider.previewHeight - 44))
        }
        Text {
            id: time
            objectName: "previewTime"
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 6
            font.pixelSize: 12
            font.weight: Font.Medium
            color: "#f4f6fa"
            text: slider.timestamp(slider.seconds)
        }
    }
}
