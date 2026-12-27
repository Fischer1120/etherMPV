import QtQuick
import QtQuick.Controls
import "render"

Slider {
    id: slider
    DesktopTheme { id: theme }
    implicitHeight: 20
    padding: 0
    background: Rectangle {
        x: slider.leftPadding
        y: Math.round(slider.height / 2) - 2
        width: slider.availableWidth
        height: 4
        radius: 2
        color: "#50515a"
        Rectangle {
            width: slider.visualPosition * parent.width
            height: parent.height
            radius: 2
            color: theme.accent
        }
    }
    handle: Rectangle {
        width: 12
        height: 12
        radius: 6
        color: "white"
        x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
        anchors.verticalCenter: parent.verticalCenter
    }
}
