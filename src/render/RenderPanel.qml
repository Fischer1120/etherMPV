pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs as Native
import QtQuick.Layouts

FocusScope {
    id: panel

    implicitWidth: 372
    implicitHeight: 640
    property bool floating: false
    signal detachRequested()
    signal closeRequested()

    DesktopTheme { id: theme }

    readonly property var upscalers: [
        ["ewa_lanczossharp", "EWA Lanczos 锐化型"], ["ewa_lanczos", "EWA Lanczos"],
        ["spline36", "Spline36"], ["lanczos", "Lanczos"], ["bicubic", "双三次"],
        ["bilinear", "双线性"], ["nearest", "最近邻"]
    ]
    readonly property var downscalers: [
        ["mitchell", "米切尔"], ["hermite", "Hermite"], ["catmull_rom", "Catmull–Rom"],
        ["spline36", "Spline36"], ["bilinear", "双线性"], ["nearest", "最近邻"]
    ]
    readonly property var pipelineSteps: {
        const value = String(player.pipeline || "").trim()
        return value.length ? value.split(/\s*(?:[→›➝]|\n)\s*/).filter(s => s.length > 0) : []
    }

    function option(key, fallback) {
        const value = profiles.options[key]
        return value === undefined ? fallback : value
    }

    function confirmAction(title, description, actionLabel, action) {
        confirmBox.title = title
        confirmBox.description = description
        confirmBox.actionLabel = actionLabel
        confirmBox.action = action
        confirmBox.open()
    }

    onVisibleChanged: {
        if (!visible)
            profiles.comparing = false
    }

    Connections {
        target: panel.Window.window
        function onActiveChanged() {
            if (!panel.Window.window.active)
                profiles.comparing = false
        }
    }

    Rectangle { anchors.fill: parent; color: theme.surface }

    component Caption: Text {
        color: theme.muted
        font.pixelSize: 11
        lineHeight: 1.18
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }

    component FieldTitle: Text {
        color: theme.fg
        font.pixelSize: 13
        font.weight: Font.Medium
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }

    component Action: Button {
        id: control
        property bool prominent: false
        property bool compact: false
        property bool plain: false
        property string help: ""
        hoverEnabled: true
        font.pixelSize: compact ? 13 : 12
        font.weight: prominent ? Font.DemiBold : Font.Medium
        leftPadding: compact ? 5 : 10
        rightPadding: leftPadding
        topPadding: 1
        bottomPadding: topPadding
        implicitHeight: compact ? 26 : 32
        opacity: enabled ? 1 : 0.38
        Accessible.name: help.length ? help : text
        ToolTip.text: help
        ToolTip.delay: 550
        ToolTip.visible: hovered && help.length > 0
        contentItem: Text {
            text: control.text
            font: control.font
            color: control.prominent ? "#0f1c34" : theme.fg
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        background: Rectangle {
            radius: 5
            color: control.prominent ? (control.down ? "#72a2ee" : theme.accent) :
                   control.down ? theme.border : control.hovered ? theme.hover : control.plain ? "transparent" : theme.raised
            border.width: control.visualFocus || !control.plain && !control.prominent ? 1 : 0
            border.color: control.visualFocus ? theme.accent : theme.border
        }
    }

    component Drop: ComboBox {
        id: control
        property string accessibleLabel: ""
        Accessible.name: accessibleLabel
        hoverEnabled: true
        implicitHeight: 31
        leftPadding: 9
        rightPadding: 30
        topPadding: 0
        bottomPadding: 0
        font.pixelSize: 12
        indicator: Text {
            anchors.right: parent.right
            anchors.rightMargin: 9
            anchors.verticalCenter: parent.verticalCenter
            color: theme.muted
            text: control.popup.visible ? "⌃" : "⌄"
            font.pixelSize: 16
        }
        contentItem: Text {
            text: control.displayText
            font: control.font
            color: theme.fg
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        background: Rectangle {
            radius: 5
            color: control.hovered ? theme.hover : theme.raised
            border.width: 1
            border.color: control.visualFocus || control.popup.visible ? theme.accent : theme.border
        }
        delegate: ItemDelegate {
            id: choice
            required property int index
            width: control.width
            implicitHeight: 31
            highlighted: control.highlightedIndex === index
            contentItem: Text {
                text: control.textAt(index)
                color: control.currentIndex === index ? theme.accent : theme.fg
                font: control.font
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
            }
            background: Rectangle {
                radius: 4
                color: choice.highlighted ? theme.hover : "transparent"
            }
        }
        popup: Popup {
            y: control.height + 4
            width: control.width
            padding: 4
            implicitHeight: Math.min(list.contentHeight, 246) + topPadding + bottomPadding
            contentItem: ListView {
                id: list
                clip: true
                model: control.popup.visible ? control.delegateModel : null
                currentIndex: control.highlightedIndex
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            }
            background: Rectangle { color: theme.raised; radius: 6; border.color: theme.border }
        }
    }

    component PopMenu: Menu {
        id: menu
        padding: 5
        font.pixelSize: 12
        delegate: MenuItem {
            id: entry
            implicitHeight: 31
            contentItem: Text {
                text: entry.text
                color: theme.fg
                opacity: entry.enabled ? 1 : 0.45
                font: entry.font
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle { radius: 4; color: entry.highlighted ? theme.hover : "transparent" }
        }
        background: Rectangle { color: theme.raised; radius: 6; border.color: theme.border }
    }

    component Toggle: Switch {
        id: control
        property string accessibleLabel: ""
        Accessible.name: accessibleLabel
        hoverEnabled: true
        padding: 0
        spacing: 0
        implicitWidth: 36
        implicitHeight: 20
        opacity: enabled ? 1 : 0.45
        indicator: Rectangle {
            x: 0
            y: Math.round((control.height - height) / 2)
            width: 36
            height: 20
            radius: 10
            color: control.checked ? theme.accent : control.hovered ? "#4b4b54" : "#414149"
            border.width: control.visualFocus ? 1 : 0
            border.color: theme.fg
            Behavior on color { ColorAnimation { duration: 100 } }
            Rectangle {
                x: control.checked ? 19 : 3
                y: 3
                width: 14
                height: 14
                radius: 7
                color: control.checked ? "#0f1c34" : "#dad9df"
                Behavior on x { NumberAnimation { duration: 100; easing.type: Easing.OutCubic } }
            }
        }
    }

    component Section: Column {
        id: section
        required property string heading
        default property alias fields: rows.data
        width: parent.width
        spacing: 12
        Rectangle { width: section.width; height: 1; color: theme.line }
        FieldTitle {
            width: section.width
            text: section.heading
            font.pixelSize: 14
            font.weight: Font.DemiBold
        }
        Column { id: rows; width: section.width; spacing: 13 }
    }

    component ChoiceField: Column {
        id: field
        required property string label
        required property string setting
        required property var choices
        property string detail: ""
        width: parent.width
        spacing: 5
        FieldTitle { width: field.width; text: field.label }
        Drop {
            width: field.width
            accessibleLabel: field.label
            model: field.choices.map(pair => pair[1])
            currentIndex: field.choices.findIndex(pair => pair[0] === panel.option(field.setting, ""))
            onActivated: index => profiles.setOption(field.setting, field.choices[index][0])
        }
        Caption { width: field.width; visible: field.detail.length > 0; text: field.detail }
    }

    component ToggleField: Column {
        id: field
        required property string label
        required property string setting
        property string detail: ""
        property bool available: true
        width: parent.width
        spacing: 3
        RowLayout {
            width: field.width
            spacing: 8
            FieldTitle { Layout.fillWidth: true; text: field.label }
            Toggle {
                Layout.alignment: Qt.AlignVCenter
                accessibleLabel: field.label
                enabled: field.available || checked
                checked: Boolean(panel.option(field.setting, false))
                onToggled: profiles.setOption(field.setting, checked)
            }
        }
        Caption { width: field.width; visible: field.detail.length > 0; text: field.detail }
    }

    component RangeField: Column {
        id: field
        required property string label
        required property string setting
        property real minimum: 0
        property real maximum: 100
        property real step: 1
        property int decimals: step < 1 ? 2 : 0
        width: parent.width
        spacing: 0
        RowLayout {
            width: field.width
            spacing: 7
            FieldTitle { Layout.fillWidth: true; text: field.label }
            Text {
                color: theme.muted
                font.pixelSize: 11
                font.family: Qt.platform.os === "osx" ? "Menlo" : "monospace"
                text: slider.value.toFixed(field.decimals)
            }
            Action {
                text: "↺"
                help: "恢复「" + field.label + "」默认值"
                plain: true
                compact: true
                implicitHeight: 22
                implicitWidth: 23
                onClicked: profiles.resetOption(field.setting)
            }
        }
        Slider {
            id: slider
            width: field.width
            height: 21
            Accessible.name: field.label
            leftPadding: 6
            rightPadding: 6
            topPadding: 0
            bottomPadding: 0
            from: field.minimum
            to: field.maximum
            value: Number(panel.option(field.setting, field.minimum))
            stepSize: field.step
            snapMode: Slider.SnapAlways
            hoverEnabled: true
            onMoved: profiles.setOption(field.setting, value)
            background: Rectangle {
                x: slider.leftPadding
                y: Math.round((slider.height - height) / 2)
                width: slider.availableWidth
                height: 4
                radius: 2
                color: "#414148"
                Rectangle { width: parent.width * slider.visualPosition; height: parent.height; radius: 2; color: theme.accent }
            }
            handle: Rectangle {
                x: slider.leftPadding + slider.visualPosition * slider.availableWidth - width / 2
                y: Math.round((slider.height - height) / 2)
                width: 12
                height: 12
                radius: 6
                color: slider.pressed || slider.hovered ? "#b9d5ff" : theme.accent
                border.width: slider.visualFocus ? 1 : 0
                border.color: theme.fg
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 69
            color: theme.surface
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: theme.gutter
                anchors.rightMargin: theme.gutter
                spacing: 10
                Rectangle { width: 3; height: 31; radius: 1.5; color: theme.accent }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    FieldTitle { text: "专业渲染"; font.pixelSize: theme.heading; font.weight: Font.DemiBold }
                    Caption {
                        Layout.fillWidth: true
                        text: String(player.renderer || "渲染后端尚未就绪")
                        elide: Text.ElideRight
                        wrapMode: Text.NoWrap
                        color: theme.quiet
                    }
                }
                Action {
                    text: "•••"
                    help: "档位与配置操作"
                    compact: true
                    implicitWidth: 32
                    onClicked: mainMenu.open()
                    PopMenu {
                        id: mainMenu
                        x: parent.width - width
                        y: parent.height + 4
                        width: 175
                        MenuItem {
                            text: "导入画质档位…"
                            onTriggered: {
                                if (profiles.changeCount > 0)
                                    panel.confirmAction("导入画质档位", "导入后会切换到新档位，当前未保存的修改将丢失。", "继续导入", () => importDialog.open())
                                else
                                    importDialog.open()
                            }
                        }
                        MenuItem { text: "导出当前档位…"; onTriggered: exportDialog.open() }
                        MenuItem {
                            text: "编辑 mpv.conf…"
                            onTriggered: {
                                const text = profiles.readConfig()
                                if (!profiles.failed) {
                                    editor.text = text
                                    configDialog.open()
                                }
                            }
                        }
                        MenuSeparator {}
                        MenuItem { text: "恢复档位默认值"; onTriggered: panel.confirmAction("恢复档位默认值", "会立即预览默认值，保存后才会替换当前档位的设置。", "恢复默认值", () => profiles.resetDefaults()) }
                        MenuItem { text: "渲染统计…"; onTriggered: statsDialog.open() }
                    }
                }
                Action {
                    text: panel.floating ? "⇥" : "↗"
                    help: panel.floating ? "停靠到播放器" : "移到独立窗口"
                    compact: true
                    plain: true
                    implicitWidth: 24
                    onClicked: panel.detachRequested()
                }
                Action { text: "×"; help: "关闭专业渲染面板"; compact: true; plain: true; implicitWidth: 24; onClicked: panel.closeRequested() }
            }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.line }
        }

        Flickable {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: body.height + 29
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {
                policy: ScrollBar.AsNeeded
                width: 8
                padding: 2
                contentItem: Rectangle {
                    implicitWidth: 4
                    color: parent.pressed ? "#787883" : "#51515b"
                    radius: 2
                }
            }
            Column {
                id: body
                x: theme.gutter
                y: 14
                width: Math.max(1, scroll.width - 2 * theme.gutter)
                spacing: 16

                Column {
                    width: body.width
                    spacing: 9
                    FieldTitle { text: "处理顺序"; font.pixelSize: 14; font.weight: Font.DemiBold }
                    Caption { visible: panel.pipelineSteps.length === 0; text: "打开视频后显示实际处理链" }
                    Flow {
                        width: body.width
                        spacing: 5
                        Repeater {
                            model: panel.pipelineSteps
                            Row {
                                id: stage
                                required property string modelData
                                required property int index
                                readonly property bool enhanced: /着色器|去色带|RTX/.test(modelData) && !/[×x]\s*0\b/.test(modelData)
                                spacing: 5
                                Rectangle {
                                    width: Math.min(body.width, chip.implicitWidth + 14)
                                    height: 22
                                    radius: 4
                                    border.color: stage.enhanced ? "#3e628f" : theme.border
                                    color: stage.enhanced ? theme.accentSurface : theme.raised
                                    Text {
                                        id: chip
                                        anchors.fill: parent
                                        anchors.leftMargin: 7
                                        anchors.rightMargin: 7
                                        text: stage.modelData
                                        color: stage.enhanced ? theme.accent : theme.muted
                                        font.pixelSize: 11
                                        verticalAlignment: Text.AlignVCenter
                                        elide: Text.ElideRight
                                        textFormat: Text.PlainText
                                    }
                                }
                                Text {
                                    visible: stage.index < panel.pipelineSteps.length - 1
                                    text: "›"
                                    color: theme.quiet
                                    font.pixelSize: 14
                                    height: 22
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                        }
                    }
                }

                Section {
                    heading: "画质档位"
                    RowLayout {
                        width: parent.width
                        spacing: 8
                        Drop {
                            id: profileList
                            Layout.fillWidth: true
                            accessibleLabel: "当前画质档位"
                            model: profiles.profileNames
                            currentIndex: profiles.selectedIndex
                            onActivated: index => {
                                currentIndex = Qt.binding(() => profiles.selectedIndex)
                                if (index === profiles.selectedIndex)
                                    return
                                if (profiles.changeCount > 0)
                                    panel.confirmAction("切换档位", "切换后会丢弃当前未保存的修改。", "切换", () => profiles.select(index))
                                else
                                    profiles.select(index)
                            }
                        }
                        Action {
                            text: "删除"
                            help: "删除当前自定画质档位"
                            enabled: profiles.canDelete
                            onClicked: panel.confirmAction("删除画质档位", "确定删除「" + profiles.profileNames[profiles.selectedIndex] + "」？", "删除档位", () => profiles.removeSelected())
                        }
                    }
                }

                Section {
                    heading: "着色器链"
                    Caption {
                        width: parent.width
                        text: profiles.shaders.length ? "按列表顺序挂载，可暂停单个着色器比较效果。" : "当前档位未挂载着色器。"
                    }
                    Repeater {
                        model: profiles.shaders
                        Column {
                            id: shader
                            required property var modelData
                            required property int index
                            width: parent.width
                            spacing: 7
                            Rectangle { width: shader.width; height: 1; color: theme.line }
                            RowLayout {
                                id: shaderRow
                                width: shader.width
                                spacing: 7
                                Toggle {
                                    accessibleLabel: "启用 " + shader.modelData.title
                                    checked: shader.modelData.enabled
                                    onToggled: profiles.enableShader(shader.index, checked)
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    FieldTitle { Layout.fillWidth: true; font.pixelSize: 12; text: shader.modelData.title; elide: Text.ElideRight; wrapMode: Text.NoWrap }
                                    Caption {
                                        Layout.fillWidth: true
                                        text: shader.modelData.detail
                                        color: shader.modelData.available ? theme.quiet : theme.errorColor
                                        wrapMode: Text.NoWrap
                                        elide: Text.ElideRight
                                    }
                                }
                                RowLayout {
                                    spacing: 0
                                    Action { text: "↑"; help: "上移"; compact: true; plain: true; enabled: shader.index > 0; onClicked: profiles.moveShader(shader.index, -1) }
                                    Action { text: "↓"; help: "下移"; compact: true; plain: true; enabled: shader.index + 1 < profiles.shaders.length; onClicked: profiles.moveShader(shader.index, 1) }
                                    Action { text: "×"; help: "移除着色器"; compact: true; plain: true; onClicked: profiles.removeShader(shader.index) }
                                }
                                HoverHandler { id: shaderHover }
                                ToolTip.text: shader.modelData.path
                                ToolTip.delay: 800
                                ToolTip.visible: shaderHover.hovered
                            }
                        }
                    }
                    Action {
                        text: "+  挂载着色器"
                        onClicked: shaderMenu.open()
                        PopMenu {
                            id: shaderMenu
                            y: parent.height + 4
                            width: 216
                            MenuItem { text: "RAVU Zoom R3 · 放大"; onTriggered: profiles.addBundledShader("ravu") }
                            MenuItem { text: "SSimDownscaler · 缩小"; onTriggered: profiles.addBundledShader("ssim") }
                            MenuSeparator {}
                            MenuItem { text: "选择本地 GLSL 文件…"; onTriggered: shaderDialog.open() }
                        }
                    }
                }

                Section {
                    heading: "缩放"
                    ChoiceField { label: "亮度缩放算法"; setting: "scale"; choices: panel.upscalers }
                    ChoiceField { label: "色度缩放算法"; setting: "cscale"; choices: panel.upscalers }
                    ChoiceField { label: "缩小算法"; setting: "dscale"; choices: panel.downscalers }
                    RangeField { label: "亮度抗振铃"; setting: "scale-antiring"; maximum: 1; step: 0.01 }
                    RangeField { label: "色度抗振铃"; setting: "cscale-antiring"; maximum: 1; step: 0.01 }
                    ToggleField { label: "放大前使用 S 型亮度处理"; setting: "sigmoid-upscaling"; detail: "减轻高反差边缘过冲。" }
                    ToggleField { label: "修正缩小采样"; setting: "correct-downscaling"; detail: "缩小时修正采样范围，保留纹理。" }
                }

                Section {
                    heading: "NVIDIA RTX 视频增强"
                    ToggleField { label: "RTX 超分辨率（VSR）"; setting: "rtx-vsr"; available: player.rtxAvailable; detail: "由 NVIDIA 驱动放大视频。" }
                    ToggleField { label: "RTX Video HDR"; setting: "rtx-hdr"; available: player.rtxHdrAvailable; detail: player.rtxHdrAvailable ? "由 NVIDIA 驱动将 SDR 视频转换为 HDR。" : "当前输出为 SDR，无法使用 RTX Video HDR。" }
                    Caption { width: parent.width; text: String(player.rtxStatus || "需要支持的 Windows、NVIDIA RTX 显卡及驱动。") }
                }

                Section {
                    heading: "去色带与抖动"
                    ToggleField { label: "色带抑制"; setting: "deband"; detail: "减轻天空和暗部等渐变区域的色阶断层。" }
                    RangeField { label: "迭代次数"; setting: "deband-iterations"; minimum: 1; maximum: 8; enabled: Boolean(panel.option("deband", false)); opacity: enabled ? 1 : 0.55 }
                    RangeField { label: "识别阈值"; setting: "deband-threshold"; maximum: 128; enabled: Boolean(panel.option("deband", false)); opacity: enabled ? 1 : 0.55 }
                    RangeField { label: "作用范围"; setting: "deband-range"; minimum: 1; maximum: 64; enabled: Boolean(panel.option("deband", false)); opacity: enabled ? 1 : 0.55 }
                    RangeField { label: "补充颗粒"; setting: "deband-grain"; maximum: 128; enabled: Boolean(panel.option("deband", false)); opacity: enabled ? 1 : 0.55 }
                    ChoiceField {
                        label: "抖动输出位深"; setting: "dither-depth"
                        choices: [["auto", "自动"], ["no", "关闭"], ["8", "8 位"], ["10", "10 位"], ["12", "12 位"], ["16", "16 位"]]
                    }
                }

                Section {
                    heading: "画面调整"
                    RangeField { label: "亮度"; setting: "brightness"; minimum: -100 }
                    RangeField { label: "对比度"; setting: "contrast"; minimum: -100 }
                    RangeField { label: "饱和度"; setting: "saturation"; minimum: -100 }
                    RangeField { label: "伽马"; setting: "gamma"; minimum: -100 }
                    RangeField { label: "色相"; setting: "hue"; minimum: -100 }
                }

                Section {
                    heading: "HDR 与色彩管理"
                    ChoiceField {
                        label: "HDR 色调映射"; setting: "tone-mapping"
                        choices: [["bt.2446a", "BT.2446A"], ["auto", "自动"], ["bt.2390", "BT.2390"], ["mobius", "Möbius"],
                                  ["reinhard", "Reinhard"], ["hable", "Hable"], ["spline", "Spline"], ["clip", "裁切"]]
                    }
                    ToggleField { label: "动态计算 HDR 峰值"; setting: "hdr-compute-peak"; detail: "按画面内容估算亮度，以保留高光细节。" }
                    ChoiceField {
                        label: "广色域压缩方式"; setting: "gamut-mapping-mode"
                        choices: [["perceptual", "感知映射"], ["relative", "相对色度"], ["absolute", "绝对色度"],
                                  ["desaturate", "降低饱和度"], ["saturation", "优先饱和度"], ["clip", "裁切"]]
                    }
                    ChoiceField {
                        label: "提示目标色彩空间"; setting: "target-colorspace-hint"
                        choices: [["auto", "自动"], ["yes", "开启"], ["no", "关闭"]]
                    }
                    Column {
                        id: icc
                        width: parent.width
                        spacing: 5
                        readonly property string path: String(panel.option("icc-profile", ""))
                        FieldTitle { text: "显示器 ICC 色彩配置"; width: icc.width }
                        Drop {
                            id: iccModes
                            width: icc.width
                            accessibleLabel: "显示器 ICC 色彩配置"
                            model: ["自动使用系统 ICC", "关闭", "选择 ICC 文件…"]
                            currentIndex: Boolean(panel.option("icc-profile-auto", false)) ? 0 : icc.path.length ? 2 : 1
                            onActivated: index => {
                                currentIndex = Qt.binding(() => Boolean(panel.option("icc-profile-auto", false)) ? 0 : icc.path.length ? 2 : 1)
                                if (index === 2) {
                                    iccDialog.open()
                                } else {
                                    profiles.setOption("icc-profile", "")
                                    profiles.setOption("icc-profile-auto", index === 0)
                                }
                            }
                        }
                        Caption { width: icc.width; visible: icc.path.length > 0; text: icc.path; wrapMode: Text.WrapAnywhere }
                    }
                }

                Section {
                    heading: "同步与字幕"
                    ChoiceField {
                        label: "同步模式"; setting: "video-sync"
                        choices: [["audio", "音频时钟"], ["display-resample", "显示器刷新率 · 音频重采样"],
                                  ["display-vdrop", "显示器刷新率 · 视频丢帧"], ["display-tempo", "显示器刷新率 · 音频变速"]]
                    }
                    ToggleField { label: "时间轴插帧"; setting: "interpolation"; detail: "使用显示器同步模式时平滑帧间抖动。" }
                    ChoiceField {
                        label: "时间插值算法"; setting: "tscale"
                        choices: [["oversample", "Oversample"], ["linear", "线性"], ["mitchell", "米切尔"]]
                    }
                    ToggleField { label: "字幕与视频混合"; setting: "blend-subtitles" }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: footer.implicitHeight + 20
            color: "#1f2129"
            Rectangle { width: parent.width; height: 1; color: theme.line }
            ColumnLayout {
                id: footer
                x: theme.gutter
                y: 10
                width: parent.width - 2 * theme.gutter
                spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 7
                    Rectangle {
                        width: 6; height: 6; radius: 3
                        color: profiles.failed ? theme.errorColor : profiles.changeCount > 0 || profiles.comparing ? theme.accent : theme.quiet
                    }
                    Caption {
                        Layout.fillWidth: true
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        color: profiles.failed ? theme.errorColor : profiles.changeCount > 0 || profiles.comparing ? theme.accent : theme.muted
                        text: profiles.comparing ? "正在比较未增强画面 · 松开恢复" :
                              profiles.failed ? profiles.notice :
                              profiles.changeCount > 0 ? "已预览 " + profiles.changeCount + " 项未保存的修改" :
                              profiles.notice || "设置实时生效"
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Action {
                        text: profiles.comparing ? "松开恢复" : "按住对比"
                        help: "按住预览未增强画面"
                        onPressed: profiles.comparing = true
                        onReleased: profiles.comparing = false
                        onCanceled: profiles.comparing = false
                    }
                    Action {
                        text: "↺"
                        help: "撤销未保存的修改"
                        compact: true
                        plain: true
                        enabled: profiles.changeCount > 0
                        onClicked: profiles.revert()
                    }
                    Item { Layout.fillWidth: true }
                    Action { text: "另存为…"; onClicked: { nameField.text = ""; saveDialog.open(); nameField.forceActiveFocus() } }
                    Action { text: "保存"; prominent: true; enabled: profiles.changeCount > 0; onClicked: profiles.save() }
                }
            }
        }
    }

    component PanelDialog: Dialog {
        id: popup
        parent: Overlay.overlay
        x: (parent.width - width) / 2
        y: (parent.height - height) / 2
        width: Math.min(parent.width - 28, 455)
        modal: true
        padding: 15
        header: FieldTitle {
            width: popup.width
            leftPadding: 15
            rightPadding: 15
            topPadding: 14
            bottomPadding: 8
            text: popup.title
            font.pixelSize: 16
            font.weight: Font.DemiBold
        }
        background: Rectangle { color: theme.raised; radius: 8; border.color: theme.border }
        Overlay.modal: Rectangle { color: "#9a09090b" }
    }

    PanelDialog {
        id: confirmBox
        property string description: ""
        property string actionLabel: ""
        property var action
        contentItem: Caption { text: confirmBox.description }
        footer: RowLayout {
            spacing: 8
            Item { Layout.fillWidth: true }
            Action { text: "取消"; Layout.bottomMargin: 14; onClicked: confirmBox.close() }
            Action {
                text: confirmBox.actionLabel
                prominent: true
                Layout.rightMargin: 15
                Layout.bottomMargin: 14
                onClicked: { confirmBox.close(); confirmBox.action() }
            }
        }
    }

    PanelDialog {
        id: saveDialog
        title: "另存为画质档位"
        contentItem: TextField {
            id: nameField
            placeholderText: "输入档位名称"
            maximumLength: 60
            implicitHeight: 33
            padding: 7
            color: theme.fg
            placeholderTextColor: theme.quiet
            selectionColor: theme.accentSurface
            background: Rectangle { color: theme.surface; radius: 5; border.color: nameField.activeFocus ? theme.accent : theme.border }
            onAccepted: { if (text.trim().length && profiles.saveAs(text)) saveDialog.close() }
        }
        footer: RowLayout {
            spacing: 8
            Item { Layout.fillWidth: true }
            Action { text: "取消"; Layout.bottomMargin: 14; onClicked: saveDialog.close() }
            Action {
                text: "保存档位"
                prominent: true
                enabled: nameField.text.trim().length > 0
                Layout.rightMargin: 15
                Layout.bottomMargin: 14
                onClicked: { if (profiles.saveAs(nameField.text)) saveDialog.close() }
            }
        }
    }

    PanelDialog {
        id: statsDialog
        title: "渲染统计"
        width: Math.min(parent.width - 28, 550)
        contentItem: ScrollView {
            implicitHeight: Math.min(330, statsDialog.parent.height * 0.6)
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            TextArea {
                color: theme.fg
                text: String(player.stats || "打开视频后显示渲染统计。")
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                textFormat: TextEdit.PlainText
                font.pixelSize: 12
                background: Rectangle { color: theme.surface; radius: 5 }
            }
        }
        footer: RowLayout {
            Item { Layout.fillWidth: true }
            Action { text: "关闭"; Layout.bottomMargin: 14; Layout.rightMargin: 15; onClicked: statsDialog.close() }
        }
    }

    PanelDialog {
        id: configDialog
        title: "播放器专用 mpv.conf"
        width: Math.min(parent.width - 28, 635)
        contentItem: ColumnLayout {
            spacing: 9
            Caption {
                Layout.fillWidth: true
                text: profiles.configPath
                wrapMode: Text.WrapAnywhere
            }
            Caption {
                Layout.fillWidth: true
                text: "保存后重启播放器。画质面板的档位会覆盖同名渲染选项。"
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(100, Math.min(260, configDialog.parent.height * 0.48))
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                TextArea {
                    id: editor
                    color: theme.fg
                    selectByMouse: true
                    wrapMode: TextEdit.WrapAnywhere
                    textFormat: TextEdit.PlainText
                    font.family: Qt.platform.os === "osx" ? "Menlo" : "monospace"
                    font.pixelSize: 12
                    background: Rectangle { color: theme.surface; radius: 5; border.color: theme.border }
                }
            }
        }
        footer: RowLayout {
            spacing: 8
            Item { Layout.fillWidth: true }
            Action { text: "取消"; Layout.bottomMargin: 14; onClicked: configDialog.close() }
            Action {
                text: "保存配置"
                prominent: true
                Layout.rightMargin: 15
                Layout.bottomMargin: 14
                onClicked: { if (profiles.writeConfig(editor.text)) configDialog.close() }
            }
        }
    }

    Native.FileDialog {
        id: shaderDialog
        title: "选择 GLSL 着色器"
        nameFilters: ["GLSL 着色器 (*.glsl)"]
        onAccepted: profiles.addShader(selectedFile)
    }
    Native.FileDialog {
        id: iccDialog
        title: "选择显示器色彩配置"
        nameFilters: ["ICC 配置 (*.icc *.icm)"]
        onAccepted: profiles.setIccProfile(selectedFile)
    }
    Native.FileDialog {
        id: importDialog
        title: "导入画质档位"
        nameFilters: ["画质档位 (*.json)"]
        onAccepted: profiles.importProfile(selectedFile)
    }
    Native.FileDialog {
        id: exportDialog
        title: "导出当前档位"
        fileMode: Native.FileDialog.SaveFile
        defaultSuffix: "json"
        nameFilters: ["画质档位 (*.json)"]
        onAccepted: profiles.exportProfile(selectedFile)
    }
}
