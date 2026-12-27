pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as Dialogs
import QtCore
import Desktop 1.0
import "danmaku"
import "render"

ApplicationWindow {
    id: root
    DesktopTheme { id: theme }
    width: 1060; height: 670
    minimumWidth: compact ? 280 : 680; minimumHeight: compact ? 160 : 440
    visible: true
    color: "#101116"
    title: player.title ? player.title + " · " + Qt.application.displayName : Qt.application.displayName
    palette.window: theme.surface; palette.windowText: theme.fg; palette.text: "#efeff4"
    palette.button: "#2c2d35"; palette.base: "#1f2026"; palette.buttonText: "white"
    palette.highlight: "#538df6"; palette.highlightedText: "white"; palette.placeholderText: "#848590"
    property string panel: ""
    onPanelChanged: if (canvas) canvas.forceActiveFocus()
    property bool detached: false
    property bool compact: false
    property bool pin: false
    property bool controls: true
    readonly property bool canHideControls: activeMedia && player.playing
        && !bar.interacting && !pressTracker.active && !biliHub.visible && !shortcutEditor.visible
    readonly property bool playbackKeys: !biliHub.visible && !linkPopup.visible && !bar.menuOpen
        && !shortcutEditor.visible && !(activeFocusItem instanceof TextInput) && !(activeFocusItem instanceof TextEdit)
    onCanHideControlsChanged: wake()
    property bool closeReady: false
    onClosing: event => { event.accepted = closeReady || player.prepareClose() }
    property rect previous: Qt.rect(0,0,0,0)
    property bool activeMedia: player.title.length > 0
    property bool commentsOnly: false
    property var queue: []
    property int current: -1
    property real clockTime: 0
    property string currentSource: ""
    property string historySource: ""
    // Only the selected source may replace the current comments, even if
    // an earlier network request finishes after the user has cleared them.
    property string commentSource: "automatic"
    flags: Qt.Window | ((compact || pin) ? Qt.WindowStaysOnTopHint : 0)
    Settings {
        id: prefs
        property bool showComments: true
        property real fontSize: 24
        property real density: 0.8
        property real area: 0.68
        property real alpha: 0.94
        property string blocked: ""
        property bool protectSub: true
        property bool bold: true
        property bool outline: true
        property real scrollSpeed: 1
        property bool mergeEnabled: false
        property int mergeMinimum: 2
        property real mergeInterval: 5
    }
    function notify(t) {
        if (!t) return
        notice.text = t
        noteTimer.restart()
    }
    Connections {
        target: mediaHistory
        function onFolderReady(source, siblings) {
            if (!siblings.length) {
                root.notify("找不到原视频，请检查文件是否已移动")
                return
            }
            root.queue = Array.from(siblings)
            root.openSource(source)
        }
    }
    function loadComments(url) {
        commentSource = "file"
        dm.loadAsync(url)
    }
    function clearComments() {
        commentSource = "cleared"
        dm.clear()
        mediaHistory.rememberDanmaku(historySource, "")
    }
    function isCommentFile(s) {
        const path = /^https?:\/\//i.test(s) ? s.split(/[?#]/, 1)[0] : s
        return /\.xml$/i.test(path)
    }
    function fetchComments(url) {
        prefs.showComments = true
        commentSource = "url"
        online.fetchComments(url)
    }
    function restoreComments() {
        const saved = mediaHistory.danmakuFile(historySource)
        if (String(saved)) loadComments(saved)
    }
    function openSource(input) {
        const s = mediaHistory.normalize(String(input))
        if (!s) return
        mediaHistory.cancelScan()
        if (isCommentFile(s)) {
            if (/^https?:\/\//i.test(s)) fetchComments(s)
            else {
                loadComments(mediaHistory.localUrl(s))
                prefs.showComments = true
            }
            return
        }
        if (/\.(ass|srt|vtt|ssa)$/i.test(s)) { player.addSubtitle(mediaHistory.localUrl(s)); return }
        if (!queue.includes(s)) queue = queue.concat([s])
        current = queue.indexOf(s)
        currentSource = s
        historySource = s
        commentSource = "automatic"
        dm.clear()
        online.cancel()
        if (online.supportsUrl(s)) online.resolve(s)
        else {
            player.open(s, "", "", "", s)
            restoreComments()
        }
        wake()
    }
    function step(delta) {
        if (current + delta >= 0 && current + delta < queue.length) openSource(queue[current+delta])
        else if(activeMedia) player.seek(player.position+5*delta)
    }
    function receive(urls) {
        let first=""
        let extras=[]
        for(let url of urls) {
            const s=mediaHistory.normalize(String(url))
            if(isCommentFile(s) || /\.(ass|srt|vtt|ssa)$/i.test(s)){extras.push(s);continue}
            if(!queue.includes(s))queue=queue.concat([s])
            if(!first)first=s
        }
        if(first)openSource(first)
        for(let extra of extras)openSource(extra)
    }
    function showPanel(p) {
        if(compact)mini()
        if(p==="render" && detached){ tools.show();tools.raise();tools.requestActivate();return }
        panel=panel===p?"":p
        wake()
    }
    function openLink(manual) {
        commentsOnly=manual; linkText.text="";linkPopup.open();linkText.forceActiveFocus()
    }
    function wake() {
        controls = true
        if (canHideControls) hideTimer.restart()
        else hideTimer.stop()
    }
    function full() { if(visibility===Window.FullScreen)showNormal();else showFullScreen() }
    function mini() {
        if(!compact){previous=Qt.rect(x,y,width,height);panel="";compact=true;width=440;height=248}
        else { compact=false;x=previous.x;y=previous.y;width=previous.width;height=previous.height }
        show();wake()
    }

    Connections {
        target: player
        function onStoppedForClose() {
            root.closeReady = true
            Qt.callLater(() => root.close())
        }
        function onMessage(text) { root.notify(text) }
        function onTimeChanged() {
            if (!commentInterpolation.running || Math.abs(root.clockTime - player.position) > 0.12)
                root.clockTime = player.position
        }
        function onFinished() { if(root.current+1<root.queue.length)root.step(1);else { online.cancel(); dm.clear(); root.wake() } }
    }
    Connections {
        target: online
        function onFailed(message) {root.notify(message)}
        function onStreamReady(url, audio, referrer, title) {
            const source = referrer && online.supportsUrl(referrer) ? referrer : root.currentSource
            if (source !== root.historySource) {
                dm.clear()
                root.commentSource = "automatic"
            }
            root.historySource = source
            player.open(url, audio, referrer, title, source)
            if (root.commentSource === "automatic") root.restoreComments()
        }
        function onXmlReady(xml, manual) {
            if (root.commentSource !== (manual ? "url" : "automatic")) return
            dm.loadXmlAsync(xml)
        }
        function onLiveComment(text) { if (prefs.showComments) dm.queueLive(text) }
    }
    Timer {
        id: commentInterpolation
        objectName: "commentInterpolation"
        // At 50/60 fps the media clock already drives smooth motion. A full
        // FrameAnimation would keep compositing at the monitor's refresh rate.
        interval: 16
        repeat: true
        running: player.playing && player.frameRate * player.speed < 50
            && dm.visible && dm.hasScrolling && root.visible && root.visibility !== Window.Minimized
        property real lastTick: 0
        onRunningChanged: if (running) lastTick = Date.now()
        onTriggered: {
            const now = Date.now()
            const delta = Math.max(0, Math.min(120, now - lastTick)) / 1000
            lastTick = now
            root.clockTime = Math.min(player.position + 0.12, root.clockTime + delta * player.speed)
        }
    }
    Timer { id: hideTimer; interval: 3000; onTriggered: if (root.canHideControls) root.controls = false }
    Timer {id: noteTimer; interval: 3500}
    Timer {interval: 15000;repeat:true;running:player.playing; onTriggered: player.snapshotPosition()}
    function shortcut(name) {
        switch (name) {
        case "open": mediaDialog.open(); break
        case "paste": openLink(false); linkText.paste(); break
        case "render": showPanel("render"); break
        case "list": showPanel("list"); break
        case "performance": togglePerformance(); break
        case "pause": player.toggle(); break
        case "backward": player.seek(player.position - 5); break
        case "forward": player.seek(player.position + 5); break
        case "previous": if (current > 0) step(-1); break
        case "next": if (current + 1 < queue.length) step(1); break
        case "full": full(); break
        case "comments": prefs.showComments = !prefs.showComments; break
        case "subtitles":
            if (player.selectedSubtitle) player.selectSubtitle(0)
            else if (player.subtitleTracks.length) player.selectSubtitle(player.subtitleTracks[0].id)
            break
        case "close":
            if (panel) panel = ""
            else if (compact) mini()
            else showNormal()
            break
        }
    }
    Instantiator {
        model: keymap.actions
        delegate: Shortcut {
            required property var modelData
            sequences: modelData.sequences
            enabled: root.playbackKeys && (!monitorWindow.active || modelData.name === "performance")
            context: modelData.name === "performance" ? Qt.ApplicationShortcut : Qt.WindowShortcut
            autoRepeat: modelData.name === "backward" || modelData.name === "forward"
            onActivated: root.shortcut(modelData.name)
        }
    }
    ShortcutEditor { id: shortcutEditor; shortcuts: keymap }
    Dialogs.FileDialog {
        id: mediaDialog
        fileMode: Dialogs.FileDialog.OpenFiles
        title: "打开媒体文件"
        onAccepted: root.receive(selectedFiles)
    }
    Dialogs.FileDialog {
        id: extrasDialog
        title: "导入弹幕"
        nameFilters: ["哔哩哔哩弹幕 (*.xml)"]
        onAccepted: root.openSource(selectedFile)
    }
    Dialogs.FileDialog {
        id: ruleImport
        title: "导入屏蔽关键词"
        nameFilters: ["UTF-8 关键词 (*.txt)", "所有文件 (*)"]
        onAccepted: {
            const text = dm.importRules(selectedFile)
            if (dm.errorString) root.notify(dm.errorString)
            else {
                prefs.blocked = text
                root.notify("已导入屏蔽关键词")
            }
        }
    }
    Dialogs.FileDialog {
        id: ruleExport
        title: "导出屏蔽关键词"
        fileMode: Dialogs.FileDialog.SaveFile
        nameFilters: ["UTF-8 关键词 (*.txt)"]
        defaultSuffix: "txt"
        onAccepted: root.notify(dm.exportRules(selectedFile, prefs.blocked) ? "已导出屏蔽关键词" : dm.errorString)
    }
    component TextLabel: Text {
        color: theme.fg; font.pixelSize: 13; textFormat: Text.PlainText; elide: Text.ElideRight
    }
    Dialogs.FileDialog {
        id: subtitleDialog
        title: "加载外挂字幕"
        nameFilters: ["字幕文件 (*.ass *.ssa *.srt *.vtt)"]
        onAccepted: root.openSource(selectedFile)
    }

    Item {
        id: canvas
        anchors.left: parent.left; anchors.top: parent.top; anchors.bottom: parent.bottom; anchors.right: side.left
        clip:true
        Item {
            id: viewport
            objectName: "videoViewport"
            anchors.fill: parent
            // Give embedded, external and burned-in subtitles the same unobstructed area.
            anchors.bottomMargin: bar.visible ? bar.height + 12 : 0
            VideoSurface {
                objectName: "videoSurface"
                // Keep mpv's texture stable when the controls fade in or out. Use the
                // letterbox space first, then fit the whole frame above the bar.
                anchors.centerIn: parent
                anchors.alignWhenCentered: false
                width: canvas.width
                height: player.displayAspect > 0
                    ? Math.min(canvas.height, Math.ceil(width / player.displayAspect)) : canvas.height
                scale: Math.min(1, viewport.height / Math.max(1, height))
            }
        }
        Rectangle {
            anchors.fill:parent; visible: !root.activeMedia
            gradient: Gradient { GradientStop{position:0;color:"#181a21"} GradientStop{position:1;color:"#101116"} }
            ColumnLayout {
                width: Math.min(parent.width-56,384); anchors.centerIn:parent; spacing:14
                Image {visible: canvas.height > 500; source:"icons/mark.svg"; Layout.alignment:Qt.AlignHCenter; sourceSize:Qt.size(180,180);Layout.preferredWidth:90;Layout.preferredHeight:90}
                TextLabel {text:Qt.application.displayName; font.pixelSize:27; font.weight:Font.DemiBold;Layout.alignment:Qt.AlignHCenter}
                TextLabel {text:"将视频或链接拖到此处"; color:"#9396a5";Layout.alignment:Qt.AlignHCenter}
                RowLayout {
                    Layout.alignment:Qt.AlignHCenter;Layout.topMargin:12;spacing:10
                    ActionButton {symbol:"folder";text:"打开文件";selected:true; onClicked:mediaDialog.open()}
                    ActionButton {symbol:"link";text:"打开链接"; onClicked:root.openLink(false)}
                    ActionButton {
                        objectName: "biliHome"
                        symbol: "discover"; text: "哔哩哔哩"
                        visible: canvas.width >= 410
                        onClicked: biliHub.present("feed")
                    }
                }
                ScrollView {
                    id: recents
                    objectName: "recentView"
                    visible: mediaHistory.localFiles.length + mediaHistory.links.length > 0
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(recentItems.implicitHeight, Math.max(108, canvas.height - (canvas.height > 500 ? 336 : 236)))
                    Layout.topMargin: 10
                    contentWidth: availableWidth
                    clip: true
                    ColumnLayout {
                        id: recentItems
                        width: recents.availableWidth - 10
                        spacing: 7
                        TextLabel { text: "最近播放"; color: theme.muted; font.pixelSize: 13 }
                        RecentList {
                            Layout.fillWidth: true
                            history: mediaHistory
                            onOpenRequested: (source, local) => {
                                if (local) mediaHistory.scanFolder(source)
                                else root.openSource(source)
                            }
                        }
                    }
                }
            }
        }
        DanmakuLayer {
            objectName: "danmakuLayer"
            id:dm;anchors.fill:viewport; position:root.clockTime; playing:player.playing; speed:player.speed
            visible:prefs.showComments && root.activeMedia; opacity:prefs.alpha; fontSize:prefs.fontSize
            density:prefs.density; area:prefs.area; blocked:prefs.blocked; avoidSubtitles:prefs.protectSub
            bold:prefs.bold;outlined:prefs.outline
            scrollSpeed: prefs.scrollSpeed
            mergeEnabled: prefs.mergeEnabled
            mergeMinimum: prefs.mergeMinimum
            mergeInterval: prefs.mergeInterval
            onLoadFinished: (source, success, error) => {
                if (!success) {
                    if (root.commentSource !== "automatic") root.notify(error)
                    if (!dm.count) root.commentSource = "automatic"
                    return
                }
                if (String(source)) mediaHistory.rememberDanmaku(root.historySource, source)
                root.notify("已载入 " + dm.count + " 条弹幕")
            }
        }
        HoverHandler {
            // A layout change can deliver another hover event under a stationary mouse.
            property point lastPosition: Qt.point(-1, -1)
            onPointChanged: {
                const p = point.scenePosition
                if (p.x === lastPosition.x && p.y === lastPosition.y) return
                lastPosition = p
                root.wake()
            }
        }
        PointHandler { id: pressTracker; acceptedButtons: Qt.AllButtons; onActiveChanged: root.wake() }
        MouseArea {
            anchors.fill:parent; enabled:root.activeMedia
            onClicked:clickDelay.restart()
            onDoubleClicked:{clickDelay.stop();root.full()}
            onWheel:wheel=>{if(Math.abs(wheel.angleDelta.x)>Math.abs(wheel.angleDelta.y))player.seek(player.position+wheel.angleDelta.x/50);else player.setVolume(player.volume+wheel.angleDelta.y/24);root.wake()}
            Timer{id:clickDelay;interval:230;onTriggered:player.toggle()}
        }
        Row {
            anchors.top: parent.top;anchors.right:parent.right;anchors.margins:14;spacing:5
            visible: (!root.activeMedia||root.controls)&&!root.compact
            Rectangle {
                width:toolbar.width+10;height:40;radius:11;color:"#cf1f2028";border.color:"#20ffffff"
                Row {
                    id:toolbar; anchors.centerIn:parent
                    ActionButton{symbol:"folder";hint:"打开文件";visible:root.activeMedia;onClicked:mediaDialog.open()}
                    ActionButton{symbol:"link";hint:"打开链接";visible:root.activeMedia;onClicked:root.openLink(false)}
                    ActionButton{symbol:"discover";hint:"哔哩哔哩 · 推荐、稍后再看与收藏";visible:root.activeMedia || canvas.width < 410;onClicked:biliHub.present("feed")}
                    ActionButton{symbol:"comments";hint:"弹幕设置";selected:root.panel==="comments";onClicked:root.showPanel("comments")}
                    ActionButton{symbol:"list";hint:"播放列表与音轨";selected:root.panel==="list";onClicked:root.showPanel("list")}
                    ActionButton{symbol:"sliders";hint:"渲染配置";selected:root.panel==="render";onClicked:root.showPanel("render")}
                    ActionButton {
                        objectName: "performanceButton"
                        symbol: "performance"
                        hint: "性能监控"
                        selected: monitorWindow.visible
                        onClicked: root.togglePerformance()
                    }
                    ActionButton {
                        objectName: "shortcutsButton"
                        symbol: "keyboard"
                        hint: "快捷键"
                        selected: shortcutEditor.visible
                        onClicked: shortcutEditor.open()
                    }
                }
            }
        }
        PlaybackBar {
            id: bar
            width: Math.min(canvas.width - 16, 800)
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 6
            shown: root.activeMedia && (root.controls || !player.playing)
            compact: root.compact
            session: player
            comments: dm
            commentsEnabled: prefs.showComments
            onStep: delta => root.step(delta)
            onToggleComments: prefs.showComments = !prefs.showComments
            onToggleMini: root.mini()
            onToggleFull: root.full()
            onLoadSubtitle: subtitleDialog.open()
        }
        Rectangle {
            visible:noteTimer.running||online.busy; color:"#e51f222b";radius:10
            anchors.horizontalCenter:parent.horizontalCenter;anchors.top:parent.top;anchors.topMargin:70
            width:Math.min(canvas.width-20,notice.implicitWidth+32);height:notice.height+18
            TextLabel{id:notice;width:parent.width-32;anchors.centerIn:parent;wrapMode:Text.Wrap;elide:Text.ElideNone;horizontalAlignment:Text.AlignHCenter}
            Connections{target:online;function onStateChanged(){if(online.busy)notice.text=online.status}}
        }
    }
    Rectangle {
        id:side;anchors.top:parent.top;anchors.bottom:parent.bottom;anchors.right:parent.right
        width: !root.panel?0:Math.min(root.width*0.52,root.panel==="render"?392:326)
        visible:width>0;color:theme.surface;clip:true
        RenderPanel {
            anchors.fill:parent;visible:root.panel==="render"
            onCloseRequested:root.panel=""
            onDetachRequested:{root.detached=true;root.panel="";tools.show();tools.raise()}
        }
        ColumnLayout {
            anchors.fill:parent;anchors.margins:theme.gutter;visible:root.panel!=="render";spacing:13
            RowLayout {
                TextLabel{text:root.panel==="comments"?"弹幕设置":"播放列表";font.pixelSize:theme.heading;font.weight:Font.DemiBold;Layout.fillWidth:true}
                ActionButton{symbol:"close";hint:"关闭侧栏";onClicked:root.panel=""}
            }
            ScrollView {
                Layout.fillWidth:true; Layout.fillHeight:true;contentWidth:availableWidth;clip:true
                ColumnLayout {
                    width:parent.width;spacing:14
                    ColumnLayout {
                        visible:root.panel==="comments";Layout.fillWidth:true;spacing:13
                        Switch {
                            text: dm.loading ? "正在载入弹幕…" : "显示弹幕  ·  " + dm.count + " 条"
                            checked: prefs.showComments
                            onToggled: prefs.showComments = checked
                        }
                        RowLayout {
                            ActionButton{text:"导入 XML";symbol:"folder";onClicked:extrasDialog.open()}
                            ActionButton{text:"关联视频";symbol:"link";onClicked:root.openLink(true)}
                        }
                        Repeater {
                            model:[["滚动速度","scrollSpeed",0.25,4,0.05],["字号","fontSize",12,60,1],["不透明度","alpha",0.05,1,0.05],["弹幕密度","density",0,1,0.05],["显示区域","area",0.1,1,0.05]]
                            delegate:ColumnLayout {
                                id:opt
                                required property var modelData
                                Layout.fillWidth:true
                                RowLayout {
                                    TextLabel{text:opt.modelData[0];Layout.fillWidth:true}
                                    TextLabel {
                                        text: opt.modelData[1] === "scrollSpeed" ? prefs.scrollSpeed.toFixed(2) + "×"
                                            : opt.modelData[1] === "fontSize" ? prefs.fontSize + " px"
                                            : Math.round(prefs[opt.modelData[1]] * 100) + "%"
                                        color: theme.accent
                                    }
                                }
                                ScaleBar {
                                    objectName: "danmaku_" + opt.modelData[1]
                                    Accessible.name: opt.modelData[0]
                                    Layout.fillWidth: true
                                    from: opt.modelData[2]; to: opt.modelData[3]; stepSize: opt.modelData[4]
                                    value: prefs[opt.modelData[1]]
                                    onMoved: prefs[opt.modelData[1]] = value
                                }
                            }
                        }
                        RowLayout {
                            TextLabel{text:"时间偏移";Layout.fillWidth:true}
                            ActionButton{text:"−";onClicked:dm.offset-=0.5}
                            ActionButton{text:dm.offset.toFixed(1)+" s";hint:"点按复位";onClicked:dm.offset=0}
                            ActionButton{text:"+";onClicked:dm.offset+=0.5}
                        }
                        Switch{text:"避让底部字幕";checked:prefs.protectSub;onToggled:prefs.protectSub=checked}
                        RowLayout{
                            CheckBox{text:"加粗";checked:prefs.bold;onToggled:prefs.bold=checked}
                            CheckBox{text:"描边";checked:prefs.outline;onToggled:prefs.outline=checked}
                        }
                        Switch {
                            objectName: "mergeComments"
                            text: "合并重复弹幕"
                            checked: prefs.mergeEnabled
                            onToggled: prefs.mergeEnabled = checked
                        }
                        RowLayout {
                            visible: prefs.mergeEnabled
                            TextLabel { text: "最少条数"; Layout.fillWidth: true }
                            SpinBox {
                                objectName: "mergeMinimum"
                                from: 2; to: 100
                                value: prefs.mergeMinimum
                                editable: true
                                Accessible.name: "合并最少条数"
                                onValueModified: prefs.mergeMinimum = value
                            }
                        }
                        RowLayout {
                            visible: prefs.mergeEnabled
                            TextLabel { text: "时间间隔（秒）"; Layout.fillWidth: true }
                            SpinBox {
                                objectName: "mergeInterval"
                                from: 1; to: 1200
                                value: Math.round(prefs.mergeInterval * 10)
                                editable: true
                                Accessible.name: "合并时间间隔（秒）"
                                validator: DoubleValidator { bottom: 0.1; top: 120; decimals: 1; notation: DoubleValidator.StandardNotation; locale: "C" }
                                textFromValue: v => (v / 10).toFixed(1)
                                valueFromText: t => Math.round(Number(t) * 10)
                                onValueModified: prefs.mergeInterval = value / 10
                            }
                        }
                        TextLabel { text: "屏蔽关键词" }
                        TextField {
                            id: blockFilter
                            objectName: "blockFilter"
                            Layout.fillWidth: true
                            placeholderText: "多个词用逗号分隔"
                            text: prefs.blocked
                            onTextEdited: prefs.blocked = text
                        }
                        RowLayout {
                            ActionButton { text: "导入规则"; hint: "用 UTF-8 文本替换当前关键词"; onClicked: ruleImport.open() }
                            ActionButton { text: "导出规则"; hint: "以一行一个关键词保存"; onClicked: ruleExport.open() }
                        }
                        ActionButton {
                            text: "清空本次弹幕"
                            enabled: dm.count > 0 || dm.loading
                            onClicked: root.clearComments()
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth:true;visible:root.panel==="list";spacing:12
                        RowLayout {ActionButton{text:"打开文件";onClicked:mediaDialog.open()} ActionButton{text:"打开链接";onClicked:root.openLink(false)}}
                        TextLabel{visible:!root.queue.length;text:"还没有添加媒体";color:"#979aa9"}
                        ListView {
                            id: playlist
                            objectName: "playlist"
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.min(count, 5) * 35
                            visible: count > 0
                            clip: true
                            model: root.queue
                            currentIndex: root.current
                            boundsBehavior: Flickable.StopAtBounds
                            ScrollBar.vertical: ScrollBar {}
                            delegate: ItemDelegate {
                                id: entry
                                required property string modelData
                                required property int index
                                width: playlist.width
                                height: 35
                                background: Rectangle {
                                    color: entry.index === root.current ? theme.accentSurface : entry.hovered ? theme.hover : "transparent"
                                    radius: 6
                                }
                                contentItem: TextLabel {
                                    text: (entry.index + 1) + "   " + mediaHistory.displayName(entry.modelData)
                                    verticalAlignment: Text.AlignVCenter
                                    elide: Text.ElideMiddle
                                }
                                onClicked: root.openSource(modelData)
                            }
                        }
                        ActionButton {
                            text: account.signedIn ? "哔哩哔哩 · 账号管理" : "哔哩哔哩扫码登录"
                            onClicked: biliHub.present("account")
                        }
                        TextLabel{text:"分集";visible:episode.visible}
                        ComboBox{id:episode;visible:count>1;Layout.fillWidth:true;model:online.episodeTitles;currentIndex:online.episodeIndex;onActivated:i=>online.selectEpisode(i)}
                        TextLabel{text:"清晰度";visible:quality.visible}
                        ComboBox{id:quality;visible:count>0;Layout.fillWidth:true;model:online.qualityTitles;currentIndex:online.qualityIndex;onActivated:i=>online.selectQuality(i)}
                        TrackGroup { session: player; subtitles: true; onLoadSubtitle: subtitleDialog.open() }
                        TrackGroup { session: player; subtitles: false }
                        Switch{text:"窗口置顶";checked:root.pin;onToggled:root.pin=checked}
                        TextLabel{text:player.renderer+"  "+player.stats;Layout.fillWidth:true;wrapMode:Text.Wrap;color:"#9399ab"}
                    }
                }
            }
        }
    }
    function togglePerformance() {
        if (monitorWindow.visible) {
            monitorWindow.close()
            return
        }
        monitorWindow.screen = screen
        monitorWindow.show()
        monitorWindow.raise()
        monitorWindow.requestActivate()
    }
    Window {
        id: monitorWindow
        objectName: "performanceWindow"
        title: "性能监控 · " + Qt.application.displayName
        color: "#121318"
        transientParent: root
        width: Math.min(1416, root.screen.width - 64)
        height: width >= 1328 ? 350 : Math.min(700, root.screen.height - 96)
        minimumWidth: 344
        minimumHeight: 300
        flags: Qt.Tool | Qt.WindowTitleHint | Qt.WindowCloseButtonHint
        visible: false
        PerformancePanel {
            objectName: "performancePanel"
            anchors.fill: parent
            focus: true
            Keys.onEscapePressed: monitorWindow.close()
            monitor: performanceMonitor
            videoVisible: root.visible && root.visibility !== Window.Minimized
        }
    }
    Window {
        id:tools; title:"渲染配置 · " + Qt.application.displayName;width:410;height:690; minimumWidth:340;minimumHeight:380
        color:theme.surface;visible:false;flags:Qt.Tool | Qt.WindowTitleHint | Qt.WindowCloseButtonHint
        onClosing:root.detached=false
        RenderPanel {
            anchors.fill:parent;floating:true
            onCloseRequested:tools.close()
            onDetachRequested:{tools.close();root.detached=false;root.panel="render"}
        }
    }
    Popup {
        id:linkPopup; modal:true; focus:true; anchors.centerIn:parent; width:Math.min(460,root.width-64);padding:22
        background:Rectangle{color:"#22242c";radius:16;border.color:"#444855"}
        contentItem:ColumnLayout {
            spacing:16
            TextLabel{text:root.commentsOnly?"关联弹幕源":"打开网络链接";font.pixelSize:theme.heading;font.weight:Font.DemiBold}
            TextField {
                id:linkText;Layout.fillWidth:true;selectByMouse:true
                placeholderText:root.commentsOnly?"哔哩哔哩视频地址或 XML 链接":"哔哩哔哩、斗鱼或媒体直链"
                onAccepted:if(go.enabled)go.clicked()
            }
            RowLayout{
                Item{Layout.fillWidth:true}
                ActionButton{text:"取消";onClicked:linkPopup.close()}
                ActionButton{id:go;text:root.commentsOnly?"关联":"打开";selected:true;enabled:linkText.text.trim().length>0
                    onClicked: {
                        linkPopup.close()
                        if (root.commentsOnly) root.fetchComments(linkText.text.trim())
                        else root.openSource(linkText.text)
                    }
                }
            }
        }
    }
    BiliHub {
        id: biliHub
        objectName: "biliHub"
        profile: account
        library: biliLibrary
        onPlayRequested: url => {
            root.panel = ""
            root.openSource(url)
        }
        onClosed: root.wake()
    }
    DropArea {
        anchors.fill:parent
        onDropped:drop=>{if(drop.hasUrls)root.receive(drop.urls);else if(drop.hasText)root.openSource(drop.text);drop.acceptProposedAction()}
    }
}
