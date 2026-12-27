pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "render"

Popup {
    id: editor
    objectName: "shortcutEditor"
    required property var shortcuts
    property string action: ""
    property string actionLabel: ""
    property int bindingIndex: -1
    property string conflict: ""
    readonly property bool recording: action !== ""
    DesktopTheme { id: theme }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(580, parent.width - 32)
    height: Math.min(620, parent.height - 32)
    modal: true
    focus: true
    padding: 18
    closePolicy: recording ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onClosed: stopRecording()
    background: Rectangle { color: theme.surface; border.color: theme.border; radius: 16 }

    function record(item, index) {
        action = item.name
        actionLabel = item.label
        bindingIndex = index
        conflict = ""
        body.forceActiveFocus()
    }
    function stopRecording() {
        action = ""
        conflict = ""
    }
    function remove(item, index) {
        stopRecording()
        shortcuts.remove(item.name, index)
    }

    contentItem: ColumnLayout {
        id: body
        spacing: 10
        Keys.onShortcutOverride: event => { if (editor.recording) event.accepted = true }
        Keys.onPressed: event => {
            if (!editor.recording) return
            event.accepted = true
            if (event.isAutoRepeat) return
            if (event.key === Qt.Key_Escape) {
                editor.stopRecording()
                return
            }
            if ([Qt.Key_Shift, Qt.Key_Control, Qt.Key_Alt, Qt.Key_Meta, Qt.Key_AltGr].includes(event.key)) return
            editor.conflict = editor.shortcuts.assign(editor.action, editor.bindingIndex, event.key, event.modifiers)
            if (!editor.conflict) editor.stopRecording()
        }

        RowLayout {
            Layout.fillWidth: true
            Text {
                text: "快捷键"
                font.pixelSize: theme.heading
                font.weight: Font.DemiBold
                color: theme.fg
                Layout.fillWidth: true
            }
            ActionButton {
                text: "恢复默认"
                onClicked: resetDialog.open()
                enabled: !editor.recording
            }
            ActionButton { symbol: "close"; hint: "关闭"; onClicked: editor.close() }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 42
            color: editor.recording ? theme.accentSurface : theme.raised
            radius: theme.radius
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 6
                Text {
                    text: editor.conflict || (editor.recording ? "请为“" + editor.actionLabel + "”按下新按键"
                          : "点按快捷键可修改，点 + 可为同一操作添加按键。")
                    textFormat: Text.PlainText
                    font.pixelSize: 13
                    color: editor.conflict ? theme.errorColor : editor.recording ? theme.accent : theme.muted
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }
                ActionButton { text: "取消"; visible: editor.recording; onClicked: editor.stopRecording() }
            }
        }
        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                width: scroll.availableWidth - 12
                spacing: 3
                Repeater {
                    model: editor.shortcuts.actions
                    delegate: RowLayout {
                        id: row
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            Layout.preferredWidth: Math.min(186, editor.width * 0.35)
                            text: row.modelData.label
                            color: row.modelData.name === editor.action ? theme.accent : theme.fg
                            font.pixelSize: 13
                            wrapMode: Text.Wrap
                        }
                        Flow {
                            Layout.fillWidth: true
                            Layout.preferredHeight: childrenRect.height
                            spacing: 5
                            Repeater {
                                model: row.modelData.labels
                                delegate: Row {
                                    id: key
                                    required property int index
                                    required property string modelData
                                    spacing: 1
                                    ActionButton {
                                        text: key.modelData
                                        hint: "修改按键"
                                        selected: editor.action === row.modelData.name && editor.bindingIndex === key.index
                                        onClicked: editor.record(row.modelData, key.index)
                                    }
                                    ActionButton {
                                        symbol: "close"
                                        iconSize: 13
                                        implicitWidth: 24
                                        hint: "删除按键"
                                        onClicked: editor.remove(row.modelData, key.index)
                                    }
                                }
                            }
                        }
                        ActionButton {
                            objectName: "addShortcut_" + row.modelData.name
                            text: "+"
                            implicitWidth: 34
                            selected: editor.action === row.modelData.name && editor.bindingIndex === -1
                            hint: "添加按键"
                            onClicked: editor.record(row.modelData, -1)
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: resetDialog
        modal: true
        anchors.centerIn: parent
        title: "恢复全部默认快捷键？"
        standardButtons: Dialog.Ok | Dialog.Cancel
        Label { text: "自定义按键将被清除。" }
        onAccepted: editor.shortcuts.reset()
    }
}
