pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import "render"

AbstractButton {
    id: card
    required property var video
    property bool showWatchLater: false
    property bool adding: false
    property bool saved: false
    signal watchLaterRequested()
    DesktopTheme { id: theme }
    hoverEnabled: true
    padding: 0
    Accessible.name: video.title + " · " + video.author
    ToolTip {
        visible: card.hovered && !later.hovered && title.truncated
        delay: 600
        width: Math.min(340, Math.ceil(tip.implicitWidth) + horizontalPadding * 2)
        contentItem: Text {
            id: tip
            text: card.video.title
            color: theme.fg
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            font.pixelSize: 13
        }
        background: Rectangle { color: theme.hover; border.color: theme.border; radius: 6 }
    }
    background: Rectangle {
        color: card.hovered || card.visualFocus ? theme.raised : "transparent"
        border.color: card.visualFocus ? theme.accent : "transparent"
        radius: 9
    }
    function durationText(value) {
        const hh = Math.floor(value / 3600)
        const mm = String(Math.floor(value / 60) % 60).padStart(2, "0")
        const ss = String(value % 60).padStart(2, "0")
        return (hh ? hh + ":" : "") + mm + ":" + ss
    }
    contentItem: Column {
        spacing: 7
        Rectangle {
            width: parent.width
            height: Math.round(width * 9 / 16)
            color: "#272c38"
            radius: 9
            Image {
                anchors.centerIn: parent
                visible: poster.status !== Image.Ready
                source: "icons/discover.svg"
                opacity: 0.3
                sourceSize: Qt.size(36, 36)
            }
            Image {
                id: poster
                objectName: "poster"
                anchors.fill: parent
                source: String(card.video.cover) ? card.video.cover + "@480w_270h_1c.jpg" : ""
                sourceSize: Qt.size(480, 270)
                asynchronous: true
                cache: false
                fillMode: Image.PreserveAspectCrop
                clip: true
            }
            Rectangle {
                anchors.fill: parent
                color: "#49000000"
                visible: (card.hovered && !later.hovered) || card.visualFocus
                Image {
                    anchors.centerIn: parent
                    source: "icons/play.svg"
                    sourceSize: Qt.size(34, 34)
                }
            }
            Rectangle {
                visible: card.video.duration > 0
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 7
                radius: 4
                width: duration.width + 10
                height: duration.height + 4
                color: "#c7101116"
                Text {
                    id: duration
                    anchors.centerIn: parent
                    color: "white"
                    font.family: Qt.platform.os === "windows" ? "Segoe UI" : Qt.application.font.family
                    font.pixelSize: 11
                    text: card.durationText(card.video.duration)
                }
            }
        }
        Text {
            id: title
            width: parent.width
            height: 38
            leftPadding: 3
            rightPadding: 3
            color: card.hovered ? theme.accent : theme.fg
            text: card.video.title
            textFormat: Text.PlainText
            font.pixelSize: 14
            font.weight: Font.Medium
            maximumLineCount: 2
            wrapMode: Text.Wrap
            elide: Text.ElideRight
        }
        Item {
            width: parent.width
            height: later.visible ? 28 : 19
            Text {
                anchors.left: parent.left
                anchors.right: later.visible ? later.left : parent.right
                anchors.rightMargin: 6
                anchors.verticalCenter: parent.verticalCenter
                leftPadding: 3
                color: theme.quiet
                text: card.video.author
                textFormat: Text.PlainText
                font.pixelSize: 12
                elide: Text.ElideRight
            }
            Button {
                id: later
                objectName: "addWatchLater"
                visible: card.showWatchLater
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: 92
                height: 28
                hoverEnabled: true
                text: card.saved ? "已添加" : card.adding ? "添加中…" : "稍后再看"
                Accessible.name: text + " · " + card.video.title
                // Consume repeated clicks here so they cannot start playback on the card.
                onClicked: if (!card.saved && !card.adding) card.watchLaterRequested()
                background: Rectangle {
                    radius: 7
                    color: card.saved ? "#193830" : later.down ? theme.selected
                        : later.hovered ? theme.accentSurface : theme.raised
                    border.color: later.visualFocus ? theme.accent : "transparent"
                }
                contentItem: Item {
                    Row {
                        anchors.centerIn: parent
                        spacing: 5
                        Image {
                            anchors.verticalCenter: parent.verticalCenter
                            source: card.saved ? "icons/saved.svg" : "icons/later.svg"
                            sourceSize: Qt.size(30, 30)
                            width: 15
                            height: 15
                        }
                        Text {
                            text: later.text
                            color: card.saved ? "#91e0ba" : theme.accent
                            font.pixelSize: 12
                        }
                    }
                }
            }
        }
    }
}
