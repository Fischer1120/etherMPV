pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "render"

ColumnLayout {
    id: recent
    required property var history
    signal openRequested(string source, bool local)
    spacing: 4
    DesktopTheme { id: theme }

    component RecentGroup: ColumnLayout {
        id: group
        required property bool local
        readonly property var entries: local ? recent.history.localFiles : recent.history.links
        Layout.fillWidth: true
        spacing: 2
        RowLayout {
            Layout.fillWidth: true
            spacing: 3
            SectionHeader {
                id: header
                objectName: group.local ? "recentFilesHeader" : "recentLinksHeader"
                text: group.local ? "本地文件" : "网络与其他"
                count: group.entries.length
            }
            ToolButton {
                visible: header.expanded && header.count > 0
                text: "清空"
                implicitHeight: 32
                onClicked: confirm.open()
                Dialog {
                    id: confirm
                    parent: Overlay.overlay
                    anchors.centerIn: parent
                    title: group.local ? "清空本地最近播放？" : "清空网络最近播放？"
                    modal: true
                    standardButtons: Dialog.Ok | Dialog.Cancel
                    Label { text: group.local ? "同时移除这些记录的进度和附件关联。\n磁盘上的文件将保留。" : "从播放器移除这些链接和附件关联。" }
                    onAccepted: recent.history.clearRecent(group.local)
                }
            }
        }
        Repeater {
            model: header.expanded ? group.entries : []
            delegate: ItemDelegate {
                id: row
                required property string modelData
                required property int index
                objectName: (group.local ? "recentFile" : "recentLink") + index
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                implicitHeight: 32
                background: Rectangle { radius: theme.radius; color: row.hovered ? theme.hover : "transparent" }
                contentItem: Text {
                    text: recent.history.displayName(row.modelData)
                    color: theme.fg
                    font.pixelSize: 13
                    textFormat: Text.PlainText
                    elide: Text.ElideMiddle
                    verticalAlignment: Text.AlignVCenter
                }
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: modelData.replace(/&/g, "&amp;").replace(/</g, "&lt;")
                onClicked: recent.openRequested(modelData, group.local)
            }
        }
    }
    RecentGroup { local: true }
    RecentGroup { local: false }
}
