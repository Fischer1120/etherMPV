import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "render"

Button {
    id: header
    required property int count
    property bool expanded: true
    DesktopTheme { id: theme }
    Layout.fillWidth: true
    implicitHeight: 32
    padding: 6
    hoverEnabled: true
    Accessible.name: text + (expanded ? "，收起" : "，展开")
    onClicked: expanded = !expanded
    background: Rectangle {
        radius: theme.radius
        color: header.hovered ? theme.hover : theme.raised
    }
    contentItem: RowLayout {
        spacing: 8
        Text {
            text: "›"
            rotation: header.expanded ? 90 : 0
            color: theme.muted
            font.pixelSize: 18
        }
        Text {
            text: header.text
            font.pixelSize: 13
            font.weight: Font.Medium
            color: theme.fg
            Layout.fillWidth: true
        }
        Text {
            text: header.count
            font.pixelSize: 12
            color: theme.quiet
            Layout.rightMargin: 4
        }
    }
}
