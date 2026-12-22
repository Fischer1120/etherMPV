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
    property bool detached: false
    property bool compact: false
    property bool pin: false
    property bool controls: true
    readonly property bool canHideControls: activeMedia && player.playing
        && !progress.pressed && !volumeSlider.pressed && !speeds.visible && !pressTracker.active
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
    }
    function notify(t) {
        if (!t) return
        notice.text = t
        noteTimer.restart()
    }
    function openSource(input) {
        let s = String(input).trim()
        if(!s) return
        if (/\.xml$/i.test(s)) {
            if (!dm.load(s.startsWith("/") ? "file://" + s : s)) notify(dm.errorString)
            else { prefs.showComments = true; notify("已载入 " + dm.count + " 条弹幕") }
            return
        }
        if (/\.(ass|srt|vtt|ssa)$/i.test(s)) { player.addSubtitle(s.startsWith("/")?"file://"+s:s); return }
        if(!queue.includes(s)) queue = queue.concat([s])
        current = queue.indexOf(s)
        currentSource=s
        dm.clear()
        online.cancel()
        if (online.supportsUrl(s)) online.resolve(s)
        else player.open(s,"","","")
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
            const s=String(url)
            if(/\.(xml|ass|srt|vtt|ssa)$/i.test(s)){extras.push(s);continue}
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
    function stamp(seconds) {
        let s=Math.max(0,Math.floor(seconds||0))
        return (s>=3600 ? Math.floor(s/3600)+":" : "") + String(Math.floor(s/60)%60).padStart(2,"0")+":"+String(s%60).padStart(2,"0")
    }
    Connections {
        target: player
        function onStoppedForClose() {
            root.closeReady = true
            Qt.callLater(() => root.close())
        }
        function onMessage(text) { root.notify(text) }
        function onTimeChanged(){if(!player.playing || Math.abs(root.clockTime-player.position)>.12)root.clockTime=player.position}
        function onFinished() { if(root.current+1<root.queue.length)root.step(1);else { online.cancel(); dm.clear(); root.wake() } }
    }
    Connections {
        target: online
        function onFailed(message) {root.notify(message)}
        function onStreamReady(url,audio,referrer,title) {if(title!==player.title)dm.clear();player.open(url,audio,referrer,title)}
        function onXmlReady(xml){if(!dm.loadXml(xml))root.notify(dm.errorString);else root.notify("已载入 "+dm.count+" 条弹幕")}
        function onLiveComment(text){if(prefs.showComments)dm.pushLive(text)}
    }
    FrameAnimation {
        running: player.playing && dm.visible && dm.count>0 && root.visible && root.visibility!==Window.Minimized
        onTriggered: root.clockTime = Math.min(player.position+0.12,root.clockTime+frameTime*player.speed)
    }
    Timer { id: hideTimer; interval: 3000; onTriggered: if (root.canHideControls) root.controls = false }
    Timer {id: noteTimer; interval: 3500}
    Timer {interval: 15000;repeat:true;running:player.playing; onTriggered: player.snapshotPosition()}
    Shortcut {sequences: [StandardKey.Open]; onActivated: mediaDialog.open()}
    Shortcut {sequences: [StandardKey.Paste]; onActivated: {root.openLink(false);linkText.paste()}}
    Shortcut {sequence: "F2"; onActivated: root.showPanel("render")}
    Shortcut {sequence: "Space"; enabled: !linkPopup.opened && !blockFilter.activeFocus; onActivated: player.toggle()}
    Shortcut {sequence: "Left"; enabled: !linkPopup.opened && !blockFilter.activeFocus; onActivated: player.seek(player.position-5)}
    Shortcut {sequence: "Right"; enabled: !linkPopup.opened && !blockFilter.activeFocus; onActivated: player.seek(player.position+5)}
    Shortcut {sequence: "F"; enabled: !linkPopup.opened && !blockFilter.activeFocus; onActivated: root.full()}
    Shortcut {sequence: "D"; enabled: !linkPopup.opened && !blockFilter.activeFocus; onActivated: prefs.showComments=!prefs.showComments}
    Shortcut {sequence: "Escape"; enabled: !speeds.visible; onActivated: { if(root.panel)root.panel="";else if(root.compact)root.mini();else root.showNormal()}}
    Dialogs.FileDialog {
        id: mediaDialog
        fileMode: Dialogs.FileDialog.OpenFiles
        title: "打开媒体文件"
        onAccepted: root.receive(selectedFiles)
    }
    Dialogs.FileDialog {
        id: extrasDialog
        nameFilters: ["弹幕与字幕 (*.xml *.srt *.ass *.ssa *.vtt)"]
        onAccepted: root.openSource(selectedFile)
    }
    component ActionButton: Button {
        id: ab
        property string symbol
        property string hint: ""
        property bool selected: false
        property int iconSize: 19
        implicitHeight: 34; implicitWidth: text?implicitContentWidth+28:34
        padding: 6; hoverEnabled: true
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
                text: ab.text; visible: !!text; font.pixelSize: 13; color:"#f4f6fa"
            }
        }
    }
    component TextLabel: Text {
        color: theme.fg; font.pixelSize: 13; textFormat: Text.PlainText; elide: Text.ElideRight
    }
    component ScaleBar: Slider {
        id: slider
        implicitHeight: 20; padding: 0
        background: Rectangle {
            x: slider.leftPadding; y: Math.round(slider.height/2)-2
            width:slider.availableWidth; height:4;radius:2; color:"#50515a"
            Rectangle{width:slider.visualPosition*parent.width; height:parent.height;radius:2;color:theme.accent}
        }
        handle: Rectangle{width:12;height:12;radius:6;color:"white";x:slider.visualPosition*(slider.availableWidth-width);anchors.verticalCenter:parent.verticalCenter}
    }

    Item {
        id: canvas
        anchors.left: parent.left; anchors.top: parent.top; anchors.bottom: parent.bottom; anchors.right: side.left
        clip:true
        VideoSurface {anchors.fill:parent}
        Rectangle {
            anchors.fill:parent; visible: !root.activeMedia
            gradient: Gradient { GradientStop{position:0;color:"#181a21"} GradientStop{position:1;color:"#101116"} }
            ColumnLayout {
                width: Math.min(parent.width-56,384); anchors.centerIn:parent; spacing:14
                Image {source:"icons/mark.svg"; Layout.alignment:Qt.AlignHCenter; sourceSize:Qt.size(180,180);Layout.preferredWidth:90;Layout.preferredHeight:90}
                TextLabel {text:Qt.application.displayName; font.pixelSize:27; font.weight:Font.DemiBold;Layout.alignment:Qt.AlignHCenter}
                TextLabel {text:"将视频或链接拖到此处"; color:"#9396a5";Layout.alignment:Qt.AlignHCenter}
                RowLayout {
                    Layout.alignment:Qt.AlignHCenter;Layout.topMargin:12;spacing:10
                    ActionButton {symbol:"folder";text:"打开文件";selected:true; onClicked:mediaDialog.open()}
                    ActionButton {symbol:"link";text:"打开链接"; onClicked:root.openLink(false)}
                }
                ColumnLayout {
                    visible:player.recent.length>0 && canvas.height>510; Layout.fillWidth:true;Layout.topMargin:14;spacing:3
                    TextLabel {text:"最近播放";color:"#8e919d";font.pixelSize:12;Layout.bottomMargin:4}
                    Repeater {
                        model:player.recent.slice(0,3)
                        delegate: ItemDelegate {
                            id: recent
                            required property string modelData
                            Layout.fillWidth:true;implicitHeight:32
                            background: Rectangle{radius:6;color:recent.hovered?"#242733":"transparent"}
                            contentItem: TextLabel {text:recent.modelData.split(/[\\/]/).pop();verticalAlignment:Text.AlignVCenter}
                            onClicked:root.openSource(modelData)
                        }
                    }
                }
            }
        }
        DanmakuLayer {
            id:dm;anchors.fill:parent; position:root.clockTime; playing:player.playing; speed:player.speed
            visible:prefs.showComments && root.activeMedia; opacity:prefs.alpha; fontSize:prefs.fontSize
            density:prefs.density; area:prefs.area; blocked:prefs.blocked; avoidSubtitles:prefs.protectSub
            bold:prefs.bold;outlined:prefs.outline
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
                    ActionButton{symbol:"comments";hint:"弹幕设置";selected:root.panel==="comments";onClicked:root.showPanel("comments")}
                    ActionButton{symbol:"list";hint:"播放列表与音轨";selected:root.panel==="list";onClicked:root.showPanel("list")}
                    ActionButton{symbol:"sliders";hint:"渲染配置  F2";selected:root.panel==="render";onClicked:root.showPanel("render")}
                }
            }
        }
        Rectangle {
            id:bar; objectName: "playbackBar"; width:Math.min(canvas.width-30,620); height:86; radius:16
            anchors.horizontalCenter:parent.horizontalCenter; anchors.bottom:parent.bottom;anchors.bottomMargin:20
            color:"#ed1b1d24"; border.color:"#36ffffff"
            opacity:root.activeMedia && (root.controls||!player.playing) ? 1:0;visible:opacity>0
            Behavior on opacity{NumberAnimation{duration:160}}
            ColumnLayout {
                anchors.fill:parent;anchors.margins:12;spacing:3
                RowLayout {
                    Layout.fillWidth:true
                    TextLabel{text:root.stamp(player.position);font.pixelSize:11}
                    ScaleBar {
                        id:progress; objectName: "progress"; Layout.fillWidth:true; from:0; to:Math.max(1,player.duration)
                        enabled:player.duration>0
                        value:player.position
                        live:false
                        onPressedChanged:if(!pressed)player.seek(valueAt(position))
                        ToolTip.visible:progressHover.hovered&&enabled
                        ToolTip.text:root.stamp(valueAt(Math.max(0,Math.min(1,progressHover.point.position.x/width))))
                        HoverHandler{id:progressHover}
                    }
                    TextLabel{text:player.duration?root.stamp(player.duration):"直播";font.pixelSize:11}
                }
                RowLayout {
                    Layout.fillWidth:true;spacing:3
                    ActionButton {symbol:"previous";hint:"上一个或后退 5 秒";onClicked:root.step(-1)}
                    ActionButton {symbol:player.playing?"pause":"play";iconSize:23;hint:"播放 / 暂停";onClicked:player.toggle()}
                    ActionButton {symbol:"next";hint:"下一个或快进 5 秒";onClicked:root.step(1)}
                    ActionButton {symbol:"volume";visible:bar.width>470;hint:"静音";onClicked:player.setVolume(player.volume?0:65)}
                    ScaleBar {id:volumeSlider;visible:bar.width>470;Layout.preferredWidth:80;from:0;to:130;value:player.volume;onMoved:player.setVolume(value)}
                    Item {Layout.fillWidth:true}
                    ActionButton {
                        id: speedButton
                        objectName: "speedButton"
                        text: player.speed + "×"
                        visible: bar.width > 360
                        selected: speeds.visible
                        hint: speeds.visible ? "" : "播放速度"
                        onClicked: speeds.visible ? speeds.close() : speeds.open()
                        onVisibleChanged: if (!visible) speeds.close()
                        Menu {
                            id: speeds
                            objectName: "speedMenu"
                            parent: speedButton
                            y: -height
                            popupType: Popup.Item
                            modal: false
                            // Leave a press on the trigger for its click handler to toggle.
                            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                            Repeater {
                                model: [0.5, 0.75, 1, 1.25, 1.5, 2, 3]
                                delegate: MenuItem {
                                    required property real modelData
                                    text: modelData + "×"
                                    checkable: true
                                    autoExclusive: true
                                    checked: player.speed === modelData
                                    onTriggered: player.setSpeed(modelData)
                                }
                            }
                        }
                    }
                    ActionButton{symbol:"comments";selected:prefs.showComments;visible:bar.width>360;hint:"弹幕开关  D";onClicked:prefs.showComments=!prefs.showComments}
                    ActionButton{symbol:"pin";selected:root.compact;hint:"迷你窗口";onClicked:root.mini()}
                    ActionButton{symbol:"screen";hint:"全屏";onClicked:root.full()}
                }
            }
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
                        Switch{text:"显示弹幕  ·  "+dm.count+" 条";checked:prefs.showComments;onToggled:prefs.showComments=checked}
                        RowLayout {
                            ActionButton{text:"导入 XML";symbol:"folder";onClicked:extrasDialog.open()}
                            ActionButton{text:"关联视频";symbol:"link";onClicked:root.openLink(true)}
                        }
                        Repeater {
                            model:[["字号","fontSize",12,60,1],["不透明度","alpha",0.05,1,0.05],["弹幕密度","density",0,1,0.05],["显示区域","area",0.1,1,0.05]]
                            delegate:ColumnLayout {
                                id:opt
                                required property var modelData
                                Layout.fillWidth:true
                                RowLayout {
                                    TextLabel{text:opt.modelData[0];Layout.fillWidth:true}
                                    TextLabel{text:opt.modelData[1]==="fontSize"?prefs.fontSize+" px":Math.round(prefs[opt.modelData[1]]*100)+"%";color:theme.accent}
                                }
                                ScaleBar {Layout.fillWidth:true; from:opt.modelData[2];to:opt.modelData[3]; stepSize:opt.modelData[4]; value:prefs[opt.modelData[1]];onMoved:prefs[opt.modelData[1]]=value}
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
                        TextLabel{text:"屏蔽关键词"}
                        TextField{id:blockFilter;Layout.fillWidth:true;placeholderText:"多个词用逗号分隔";text:prefs.blocked;onTextEdited:prefs.blocked=text}
                        ActionButton{text:"清空本次弹幕";enabled:dm.count>0;onClicked:dm.clear()}
                    }
                    ColumnLayout {
                        Layout.fillWidth:true;visible:root.panel==="list";spacing:12
                        RowLayout {ActionButton{text:"打开文件";onClicked:mediaDialog.open()} ActionButton{text:"打开链接";onClicked:root.openLink(false)}}
                        TextLabel{visible:!root.queue.length;text:"还没有添加媒体";color:"#979aa9"}
                        Repeater {
                            model:root.queue
                            delegate:ItemDelegate {
                                id:entry
                                required property string modelData
                                required property int index
                                Layout.fillWidth:true
                                background:Rectangle {color:entry.index===root.current?"#2c4162":entry.hovered?"#242630":"transparent";radius:6}
                                contentItem:TextLabel{text:(entry.index+1)+"   "+entry.modelData.split(/[\\/]/).pop();verticalAlignment:Text.AlignVCenter}
                                onClicked:root.openSource(modelData)
                            }
                        }
                        ActionButton{text:account.signedIn?"哔哩哔哩 · 已登录":"哔哩哔哩扫码登录";onClicked:login.open()}
                        TextLabel{text:"分集";visible:episode.visible}
                        ComboBox{id:episode;visible:count>1;Layout.fillWidth:true;model:online.episodeTitles;currentIndex:online.episodeIndex;onActivated:i=>online.selectEpisode(i)}
                        TextLabel{text:"清晰度";visible:quality.visible}
                        ComboBox{id:quality;visible:count>0;Layout.fillWidth:true;model:online.qualityTitles;currentIndex:online.qualityIndex;onActivated:i=>online.selectQuality(i)}
                        TextLabel{text:"音轨与字幕";font.bold:true}
                        Repeater{
                            model:player.tracks
                            delegate:ItemDelegate{
                                required property string modelData
                                required property int index
                                Layout.fillWidth:true;contentItem:TextLabel{text:modelData;verticalAlignment:Text.AlignVCenter}
                                onClicked:player.selectTrack(index)
                            }
                        }
                        ActionButton{text:"加载外挂字幕";onClicked:extrasDialog.open()}
                        Switch{text:"窗口置顶";checked:root.pin;onToggled:root.pin=checked}
                        TextLabel{text:player.renderer+"  "+player.stats;Layout.fillWidth:true;wrapMode:Text.Wrap;color:"#9399ab"}
                    }
                }
            }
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
                    onClicked:{linkPopup.close(); if(root.commentsOnly){prefs.showComments=true;online.fetchComments(linkText.text.trim())}else root.openSource(linkText.text)}
                }
            }
        }
    }
    Popup {
        id:login; modal:true; focus:true; anchors.centerIn:parent; width:330;padding:22
        onClosed:account.cancelLogin()
        background:Rectangle{color:"#22242c";radius:16;border.color:"#444855"}
        contentItem:ColumnLayout {
            spacing:16
            TextLabel{text:"哔哩哔哩";font.pixelSize:theme.heading;font.weight:Font.DemiBold}
            Image {source:account.qrImage;visible:source.toString().length>0; Layout.preferredWidth:220;Layout.preferredHeight:220; Layout.alignment:Qt.AlignHCenter;smooth:false;cache:false}
            TextLabel{text:account.status;Layout.fillWidth:true;wrapMode:Text.Wrap;elide:Text.ElideNone}
            RowLayout{
                ActionButton{text:"关闭";onClicked:login.close()}
                Item{Layout.fillWidth:true}
                ActionButton{text:account.signedIn?"退出登录":account.busy?"取消扫码":"生成二维码";selected:true
                    onClicked:{if(account.signedIn)account.logout();else if(account.busy)account.cancelLogin();else account.startLogin()}
                }
            }
        }
    }
    DropArea {
        anchors.fill:parent
        onDropped:drop=>{if(drop.hasUrls)root.receive(drop.urls);else if(drop.hasText)root.openSource(drop.text);drop.acceptProposedAction()}
    }
}
