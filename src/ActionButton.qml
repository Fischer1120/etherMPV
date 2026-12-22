import QtQuick
import QtQuick.Controls
import "render"

Button {
    id: ab
    DesktopTheme { id: theme }
    property string symbol
    property string hint: ""
    property bool selected: false
    property int iconSize: 19
    implicitHeight: 34; implicitWidth: text?implicitContentWidth+28:34
    padding: 6; hoverEnabled: true
    opacity: enabled ? 1 : 0.45
    Accessible.name: text || hint
    ToolTip.visible: hovered && hint.length>0
    ToolTip.text: hint; ToolTip.delay: 450
    background: Rectangle {
        radius: theme.radius
        color: ab.down?"#485269":ab.selected?theme.selected:ab.hovered?"#26ffffff":ab.text?theme.hover:"transparent"
    }
    contentItem: Row {
        spacing: 8
        Image {
            visible: ab.symbol!==""
            width: visible?ab.iconSize:0; height: width
            anchors.verticalCenter: parent.verticalCenter
            source: ab.symbol?"icons/"+ab.symbol+".svg":""
            sourceSize: Qt.size(width*2,height*2)
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: ab.text; textFormat: Text.PlainText; visible: !!text; font.pixelSize: 13; color:"#f4f6fa"
        }
    }
}
