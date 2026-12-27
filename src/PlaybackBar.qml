pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "render"

Rectangle {
    id: bar
    objectName: "playbackBar"
    required property var session
    required property var comments
    required property bool commentsEnabled
    required property bool compact
    required property bool shown
    signal step(int delta)
    signal toggleComments()
    signal toggleMini()
    signal toggleFull()
    signal loadSubtitle()
    readonly property bool menuOpen: speeds.visible || customSpeed.visible || subtitleMenu.visible
    readonly property bool interacting: progress.previewing || progress.pressed || volume.pressed || menuOpen
    readonly property bool small: width < 400
    DesktopTheme { id: theme }

    height: small ? 70 : 78
    radius: 13
    color: "#1b1d24"
    border.color: "#343846"
    opacity: shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: 140 } }

    function stamp(time) {
        const seconds = Math.max(0, Math.floor(time || 0))
        return (seconds >= 3600 ? Math.floor(seconds / 3600) + ":" : "")
            + String(Math.floor(seconds / 60) % 60).padStart(2, "0") + ":" + String(seconds % 60).padStart(2, "0")
    }

    component Caption: Text {
        color: theme.fg
        font.pixelSize: 12
        textFormat: Text.PlainText
        elide: Text.ElideRight
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: bar.small ? 7 : 14
        anchors.rightMargin: anchors.leftMargin
        anchors.topMargin: bar.small ? 10 : 13
        anchors.bottomMargin: bar.small ? 5 : 8
        spacing: 2
        RowLayout {
            z: 1
            Layout.fillWidth: true
            spacing: 8
            Caption { text: bar.stamp(bar.session.position) }
            Timeline {
                id: progress
                Layout.fillWidth: true
                session: bar.session
                comments: bar.comments
                previewHeight: bar.y
                showPreview: bar.shown && !bar.menuOpen
            }
            Caption { text: bar.session.duration ? bar.stamp(bar.session.duration) : "直播" }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: bar.small ? 1 : 4
            ActionButton { symbol: "previous"; hint: "上一个或后退 5 秒"; onClicked: bar.step(-1) }
            ActionButton {
                symbol: bar.session.playing ? "pause" : "play"
                iconSize: 23
                hint: "播放 / 暂停"
                onClicked: bar.session.toggle()
            }
            ActionButton { symbol: "next"; hint: "下一个或快进 5 秒"; onClicked: bar.step(1) }
            ActionButton {
                symbol: "volume"
                visible: bar.width >= 480
                hint: "静音"
                onClicked: bar.session.setVolume(bar.session.volume ? 0 : 65)
            }
            ScaleBar {
                id: volume
                visible: bar.width >= 480
                Layout.preferredWidth: 80
                from: 0
                to: 130
                value: bar.session.volume
                Accessible.name: "音量"
                onMoved: bar.session.setVolume(value)
            }
            Item { Layout.fillWidth: true }
            ActionButton {
                id: speedButton
                objectName: "speedButton"
                text: Number(bar.session.speed.toFixed(2)) + "×"
                visible: bar.width >= 304
                selected: speeds.visible || customSpeed.visible
                hint: selected ? "" : "播放速度"
                onClicked: {
                    if (customSpeed.visible) customSpeed.close()
                    else if (speeds.visible) speeds.close()
                    else speeds.open()
                }
                onVisibleChanged: if (!visible) { speeds.close(); customSpeed.close() }
                Menu {
                    id: speeds
                    objectName: "speedMenu"
                    parent: speedButton
                    width: 148
                    y: -height - 4
                    x: speedButton.width - width
                    popupType: Popup.Item
                    modal: false
                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                    Repeater {
                        model: [0.5, 0.75, 1, 1.25, 1.5, 2, 3]
                        delegate: MenuItem {
                            required property real modelData
                            text: modelData + "×"
                            checkable: true
                            autoExclusive: true
                            checked: bar.session.speed === modelData
                            onTriggered: bar.session.setSpeed(modelData)
                        }
                    }
                    MenuItem {
                        objectName: "openCustomSpeed"
                        text: "自定义…"
                        onTriggered: customSpeed.open()
                    }
                }
                Popup {
                    id: customSpeed
                    objectName: "customSpeed"
                    parent: speedButton
                    width: Math.min(260, bar.width - 10)
                    x: speedButton.width - width
                    y: -height - 6
                    padding: 14
                    margins: 8
                    focus: true
                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                    background: Rectangle { color: theme.raised; border.color: theme.border; radius: 12 }
                    onOpened: {
                        speedInput.text = bar.session.speed.toFixed(2)
                        speedInput.forceActiveFocus()
                        speedInput.selectAll()
                    }
                    function apply() {
                        if (!speedInput.acceptableInput) return
                        bar.session.setSpeed(Number(speedInput.text))
                        close()
                    }
                    contentItem: ColumnLayout {
                        spacing: 9
                        RowLayout {
                            Layout.fillWidth: true
                            Caption { text: "自定义倍速"; font.pixelSize: 14; Layout.fillWidth: true }
                            Caption { text: "0.25 – 4.00×"; color: theme.muted }
                        }
                        ScaleBar {
                            id: fineSpeed
                            objectName: "fineSpeed"
                            Layout.fillWidth: true
                            from: 25
                            to: 400
                            stepSize: 1
                            value: speedInput.acceptableInput ? Math.round(Number(speedInput.text) * 100) : 100
                            onMoved: speedInput.text = (value / 100).toFixed(2)
                            Accessible.name: "调整播放倍速"
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            TextField {
                                id: speedInput
                                objectName: "speedInput"
                                Layout.fillWidth: true
                                Layout.minimumWidth: 60
                                horizontalAlignment: Text.AlignHCenter
                                validator: DoubleValidator { bottom: 0.25; top: 4; decimals: 2; notation: DoubleValidator.StandardNotation; locale: "C" }
                                selectByMouse: true
                                inputMethodHints: Qt.ImhFormattedNumbersOnly
                                Accessible.name: "自定义播放倍速"
                                onAccepted: customSpeed.apply()
                            }
                            Caption { text: "×" }
                            ActionButton { text: "应用"; selected: true; enabled: speedInput.acceptableInput; onClicked: customSpeed.apply() }
                        }
                    }
                }
            }
            ActionButton {
                id: subtitleButton
                objectName: "subtitlesButton"
                symbol: "subtitles"
                selected: subtitleMenu.visible || bar.session.selectedSubtitle > 0
                hint: subtitleMenu.visible ? "" : "字幕"
                onClicked: subtitleMenu.visible ? subtitleMenu.close() : subtitleMenu.open()
                Popup {
                    id: subtitleMenu
                    objectName: "subtitleMenu"
                    parent: subtitleButton
                    width: Math.min(280, bar.width - 4)
                    x: subtitleButton.width - width
                    y: -height - 6
                    padding: 8
                    margins: 6
                    focus: true
                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                    background: Rectangle { color: theme.raised; border.color: theme.border; radius: 12 }
                    contentItem: ColumnLayout {
                        spacing: 4
                        ListView {
                            id: subtitleChoices
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.min(count * 34, Math.max(34, Math.min(238, bar.y - 106)))
                            visible: count > 0
                            model: bar.session.subtitleTracks
                            clip: true
                            ScrollBar.vertical: ScrollBar {}
                            delegate: ItemDelegate {
                                id: row
                                required property var modelData
                                width: subtitleChoices.width
                                height: 34
                                highlighted: bar.session.selectedSubtitle === modelData.id
                                background: Rectangle {
                                    radius: theme.radius
                                    color: row.highlighted ? theme.accentSurface : row.hovered ? theme.hover : "transparent"
                                }
                                contentItem: Caption {
                                    text: (row.highlighted ? "✓  " : "     ") + row.modelData.label
                                    color: row.highlighted ? theme.accent : theme.fg
                                    verticalAlignment: Text.AlignVCenter
                                }
                                onClicked: { bar.session.selectSubtitle(modelData.id); subtitleMenu.close() }
                            }
                        }
                        ActionButton {
                            objectName: "hideSubtitles"
                            Layout.fillWidth: true
                            text: "隐藏字幕"
                            selected: bar.session.selectedSubtitle === 0
                            onClicked: { bar.session.selectSubtitle(0); subtitleMenu.close() }
                        }
                        ActionButton {
                            Layout.fillWidth: true
                            text: "加载外挂字幕…"
                            onClicked: { subtitleMenu.close(); bar.loadSubtitle() }
                        }
                    }
                }
            }
            ActionButton { symbol: "comments"; selected: bar.commentsEnabled; visible: bar.width >= 354; hint: "弹幕开关"; onClicked: bar.toggleComments() }
            ActionButton { symbol: "pin"; selected: bar.compact; hint: "迷你窗口"; onClicked: bar.toggleMini() }
            ActionButton { symbol: "screen"; hint: "全屏"; onClicked: bar.toggleFull() }
        }
    }
}
