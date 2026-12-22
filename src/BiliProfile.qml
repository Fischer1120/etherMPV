pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "render"

Item {
    id: page
    required property var profile
    signal browse(string section)
    DesktopTheme { id: theme }
    readonly property int tileSize: Math.max(164, Math.min(244, height - 62))

    component LabelText: Text {
        Layout.fillWidth: true
        textFormat: Text.PlainText
        font.pixelSize: 13
        color: theme.muted
        wrapMode: Text.Wrap
        elide: Text.ElideRight
    }
    RowLayout {
        anchors.centerIn: parent
        width: Math.min(680, parent.width - 24)
        spacing: width >= 640 ? 42 : 24
        Rectangle {
            Layout.preferredWidth: page.tileSize
            Layout.preferredHeight: page.tileSize
            color: qr.visible ? "white" : "#202532"
            border.color: qr.visible ? "white" : "#35425a"
            radius: 16
            Image {
                id: qr
                objectName: "loginQr"
                anchors.fill: parent
                anchors.margins: 6
                visible: source.toString().length > 0
                source: page.profile.qrImage
                cache: false
                smooth: false
                fillMode: Image.PreserveAspectFit
            }
            Image {
                id: avatar
                anchors.centerIn: parent
                width: Math.round(page.tileSize * 0.72)
                height: width
                source: page.profile.signedIn && page.visible && String(page.profile.avatar)
                        ? page.profile.avatar + "@240w_240h_1c.jpg" : ""
                sourceSize: Qt.size(240, 240)
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                cache: false
            }
            Column {
                anchors.centerIn: parent
                visible: !qr.visible && avatar.status !== Image.Ready && !page.profile.busy
                spacing: 12
                Image {
                    anchors.horizontalCenter: parent.horizontalCenter
                    sourceSize: Qt.size(60, 60)
                    source: page.profile.signedIn ? "icons/discover.svg" : "icons/scan.svg"
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    font.pixelSize: 13
                    text: page.profile.signedIn ? "已登录" : "扫码登录"
                    color: theme.accent
                }
            }
            BusyIndicator {
                anchors.centerIn: parent
                running: page.visible && page.profile.busy && !qr.visible && avatar.status !== Image.Ready
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 13
            LabelText {
                objectName: "profileName"
                text: page.profile.signedIn ? page.profile.displayName || "哔哩哔哩账号" : "登录哔哩哔哩"
                font.pixelSize: 23
                font.weight: Font.DemiBold
                maximumLineCount: 1
                color: theme.fg
            }
            LabelText {
                visible: page.profile.signedIn && page.profile.userId.length > 0
                text: "UID  " + page.profile.userId
                color: theme.accent
            }
            LabelText {
                visible: !page.profile.signedIn
                text: qr.visible ? "请用哔哩哔哩 App 扫描左侧二维码并确认。"
                                 : "登录后可查看个人推荐、稍后再看和收藏夹。下次打开会自动登录，共用电脑请在使用后退出账号。"
            }
            LabelText {
                objectName: "profileStatus"
                text: page.profile.status
                color: page.profile.busy ? theme.accent : theme.muted
            }
            RowLayout {
                Layout.topMargin: 5
                spacing: 10
                visible: !page.profile.signedIn
                ActionButton {
                    objectName: "scanButton"
                    text: page.profile.busy ? "取消扫码" : "生成二维码"
                    selected: true
                    onClicked: page.profile.busy ? page.profile.cancelLogin() : page.profile.startLogin()
                }
                ActionButton { text: "浏览推荐"; onClicked: page.browse("feed") }
            }
            ColumnLayout {
                visible: page.profile.signedIn
                spacing: 10
                RowLayout {
                    spacing: 10
                    ActionButton { text: "推荐视频"; selected: true; onClicked: page.browse("feed") }
                    ActionButton { text: "稍后再看"; onClicked: page.browse("watchLater") }
                    ActionButton { text: "我的收藏"; onClicked: page.browse("favorites") }
                }
                RowLayout {
                    spacing: 10
                    ActionButton {
                        text: "刷新资料"
                        enabled: !page.profile.busy
                        onClicked: page.profile.refreshProfile()
                    }
                    ActionButton {
                        objectName: "logoutButton"
                        text: "退出登录"
                        onClicked: page.profile.logout()
                    }
                }
            }
        }
    }
}
