pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "render"

Popup {
    id: hub
    required property var profile
    required property var library
    property string page: "feed"
    readonly property bool favorites: page === "favorites"
    readonly property bool watchLater: page === "watchLater"
    readonly property bool paged: favorites || watchLater
    readonly property bool needsLogin: paged && !profile.signedIn
    readonly property bool hasProfile: profile.signedIn && profile.userId.length > 0
    readonly property bool awaitingProfile: page !== "account" && profile.signedIn && !hasProfile
    property string feedback: ""
    property bool feedbackOk: false
    signal playRequested(string url)

    DesktopTheme { id: theme }
    anchors.centerIn: parent
    width: Math.min(1160, parent.width - 32)
    height: Math.min(830, parent.height - 32)
    padding: width < 760 ? 16 : 24
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Rectangle {
        color: "#171920"
        border.color: theme.border
        radius: 18
    }
    Overlay.modal: Rectangle { color: "#a008090d" }

    function present(section) {
        page = section
        open()
    }
    function navigate(section) {
        if (page === section) return
        feedback = ""
        profile.cancelLogin()
        library.clear()
        page = section
        load()
    }
    function load() {
        if (profile.signedIn && !hasProfile) profile.refreshProfile()
        else if (page === "feed") library.loadRecommendations()
        else if (favorites && hasProfile) library.loadFolders()
        else if (watchLater && hasProfile) library.loadWatchLater()
    }
    function loadAfterSessionChange() {
        if (visible && !library.busy && (page === "feed" || (paged && hasProfile)))
            load()
    }
    onOpened: load()
    onClosed: {
        feedback = ""
        profile.cancelLogin()
        library.clear()
    }
    Connections {
        target: hub.profile
        function onSessionChanged() {
            hub.feedback = ""
            // BiliLibrary clears the previous account's requests on the same signal.
            Qt.callLater(hub.loadAfterSessionChange)
        }
    }
    Connections {
        target: hub.library
        function onWatchLaterResult(message, success) {
            if (!hub.visible || (hub.page !== "feed" && !hub.watchLater)) return
            hub.feedback = message
            hub.feedbackOk = success
            clearFeedback.restart()
        }
    }
    Timer { id: clearFeedback; interval: hub.feedbackOk ? 2600 : 6000; onTriggered: hub.feedback = "" }

    component Caption: Text {
        textFormat: Text.PlainText
        color: theme.muted
        font.pixelSize: 13
        elide: Text.ElideRight
    }
    component Tab: Button {
        id: tab
        required property string section
        readonly property bool active: hub.page === section
        objectName: section + "Tab"
        implicitWidth: 88
        implicitHeight: 38
        hoverEnabled: true
        Accessible.name: text
        Accessible.role: Accessible.PageTab
        Accessible.selected: active
        onClicked: hub.navigate(section)
        background: Rectangle {
            radius: theme.radius
            color: tab.active ? theme.accentSurface : tab.hovered ? theme.hover : "transparent"
            border.color: tab.visualFocus ? theme.accent : "transparent"
        }
        contentItem: Caption {
            text: tab.text
            font.pixelSize: 14
            font.weight: tab.active ? Font.DemiBold : Font.Normal
            color: tab.active ? theme.accent : theme.muted
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    contentItem: ColumnLayout {
        spacing: 14
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Image {
                source: "icons/discover.svg"
                sourceSize: Qt.size(52, 52)
                Layout.preferredWidth: 26
                Layout.preferredHeight: 26
            }
            Caption {
                text: "哔哩哔哩"
                color: theme.fg
                font.pixelSize: 19
                font.weight: Font.DemiBold
                Layout.rightMargin: 16
            }
            Tab { section: "feed"; text: "推荐视频" }
            Tab { section: "watchLater"; text: "稍后再看" }
            Tab { section: "favorites"; text: "我的收藏" }
            Tab { section: "account"; text: "账号管理" }
            Item { Layout.fillWidth: true }
            ActionButton {
                objectName: "closeHub"
                symbol: "close"
                hint: "关闭  Esc"
                onClicked: hub.close()
            }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: theme.line }
        BiliProfile {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: hub.page === "account"
            profile: hub.profile
            onBrowse: section => hub.navigate(section)
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: hub.page !== "account"
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                visible: !hub.needsLogin && !hub.awaitingProfile
                spacing: 10
                Caption {
                    visible: !hub.favorites
                    text: hub.watchLater ? "稍后再看" : hub.profile.signedIn ? "为你推荐" : "大家都在看"
                    color: theme.fg
                    font.pixelSize: 17
                    font.weight: Font.DemiBold
                }
                Caption {
                    visible: hub.page === "feed" && !hub.profile.signedIn && hub.width >= 730
                    text: "登录后可加入稍后再看、浏览个人推荐和收藏"
                    color: theme.quiet
                }
                ComboBox {
                    id: folders
                    objectName: "folderPicker"
                    Accessible.name: "收藏夹"
                    visible: hub.favorites && count > 0
                    Layout.preferredWidth: Math.min(300, hub.availableWidth * 0.38)
                    Layout.preferredHeight: 34
                    model: hub.library.folders
                    currentIndex: hub.library.folderIndex
                    onActivated: index => hub.library.selectFolder(index)
                    indicator: Text {
                        x: folders.width - width - 12
                        y: (folders.height - height) / 2
                        text: "⌄"
                        color: theme.muted
                        font.pixelSize: 16
                    }
                    contentItem: Caption {
                        leftPadding: 10
                        rightPadding: 16
                        text: folders.displayText
                        color: theme.fg
                        verticalAlignment: Text.AlignVCenter
                    }
                    delegate: ItemDelegate {
                        required property int index
                        required property string modelData
                        width: folders.width
                        highlighted: folders.highlightedIndex === index
                        contentItem: Caption { text: modelData; color: theme.fg }
                    }
                    background: Rectangle { radius: 7; color: theme.raised; border.color: theme.border }
                }
                Caption {
                    objectName: "watchLaterFeedback"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: hub.feedback
                    color: hub.feedbackOk ? theme.accent : theme.errorColor
                }
                ActionButton {
                    visible: hub.page === "feed" && !hub.profile.signedIn
                    text: "扫码登录"
                    onClicked: hub.navigate("account")
                }
                ActionButton {
                    objectName: "previousPage"
                    visible: hub.paged && (hub.library.page > 1 || hub.library.hasNext)
                    text: "上一页"
                    enabled: !hub.library.busy && hub.library.page > 1
                    onClicked: hub.library.loadPage(hub.library.page - 1)
                }
                Caption {
                    visible: hub.paged && (hub.library.page > 1 || hub.library.hasNext)
                    text: "第 " + hub.library.page + " 页"
                }
                ActionButton {
                    objectName: "nextPage"
                    visible: hub.paged && (hub.library.page > 1 || hub.library.hasNext)
                    text: "下一页"
                    enabled: !hub.library.busy && hub.library.hasNext
                    onClicked: hub.library.loadPage(hub.library.page + 1)
                }
                ActionButton {
                    objectName: "reloadLibrary"
                    text: hub.paged ? "刷新" : "换一批"
                    symbol: "reload"
                    iconSize: 16
                    enabled: !hub.library.busy
                    onClicked: hub.load()
                }
            }
            Caption {
                Layout.fillWidth: true
                visible: hub.library.error.length > 0 && grid.count > 0
                text: hub.library.error
                color: theme.errorColor
            }
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                GridView {
                    id: grid
                    objectName: "biliGrid"
                    anchors.fill: parent
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    readonly property int columns: Math.max(2, Math.min(4, Math.floor(width / 230)))
                    cellWidth: Math.floor((width - 4) / columns)
                    cellHeight: Math.round((cellWidth - 14) * 9 / 16) + (hub.page === "feed" ? 98 : 92)
                    model: hub.library.videos
                    onModelChanged: positionViewAtBeginning()
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    delegate: BiliVideoCard {
                        required property var modelData
                        required property int index
                        objectName: "videoCard" + index
                        width: grid.cellWidth - 14
                        height: grid.cellHeight - 12
                        video: modelData
                        showWatchLater: hub.page === "feed" && video.aid.length > 0
                        adding: showWatchLater && hub.library.addingAids.includes(video.aid)
                        saved: showWatchLater && hub.library.savedAids.includes(video.aid)
                        onWatchLaterRequested: {
                            if (!hub.profile.signedIn) hub.navigate("account")
                            else hub.library.addToWatchLater(video.aid)
                        }
                        onClicked: {
                            const link = video.url
                            hub.close()
                            hub.playRequested(link)
                        }
                    }
                }
                BusyIndicator {
                    anchors.centerIn: parent
                    running: hub.visible && (hub.library.busy || (hub.awaitingProfile && hub.profile.busy))
                }
                ColumnLayout {
                    anchors.centerIn: parent
                    width: Math.min(380, parent.width)
                    visible: !grid.count && !hub.library.busy && !hub.profile.busy
                    spacing: 16
                    Caption {
                        objectName: "libraryMessage"
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        color: hub.library.error ? theme.errorColor : theme.muted
                        font.pixelSize: 15
                        text: hub.needsLogin ? (hub.watchLater ? "登录后可以查看你的稍后再看" : "登录后可以查看你的收藏夹")
                            : hub.awaitingProfile ? hub.profile.status
                            : hub.library.error || (hub.watchLater ? (hub.library.page > 1 || hub.library.hasNext
                                ? "这一页没有可播放的视频" : "稍后再看还没有视频，可以从推荐页添加")
                                : !hub.favorites ? "暂时没有可播放的推荐视频"
                                : folders.count ? "这一页没有可播放的视频" : "还没有收藏夹")
                    }
                    ActionButton {
                        objectName: "libraryAction"
                        Layout.alignment: Qt.AlignHCenter
                        selected: true
                        text: hub.needsLogin ? "前往登录" : "重新加载"
                        onClicked: hub.needsLogin ? hub.navigate("account") : hub.load()
                    }
                }
            }
        }
    }
}
