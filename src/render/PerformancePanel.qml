pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FocusScope {
    id: panel
    required property var monitor
    property bool videoVisible: true
    implicitWidth: 1416
    implicitHeight: 348
    readonly property int columns: width >= 1328 ? 4 : width >= 672 ? 2 : 1
    readonly property var stats: monitor ? monitor.snapshot : ({})
    readonly property bool sampling: videoVisible && visible && !!Window.window && Window.window.visible
                                     && Window.window.visibility !== Window.Minimized
    readonly property color normal: "#79dfac"
    readonly property color warning: "#ffc365"
    readonly property color danger: theme.errorColor

    DesktopTheme { id: theme }
    Binding {
        target: panel.monitor
        property: "active"
        when: !!panel.monitor
        value: panel.sampling
    }
    Component.onDestruction: if (monitor) monitor.active = false

    function fmt(value, digits = 0, suffix = "") {
        return Number.isFinite(value) ? value.toFixed(digits) + suffix : "-"
    }
    function percent(value) {
        return fmt(value, value > 0 && value < 10 ? 1 : 0, "%")
    }
    function level(value, warn = 80, bad = 95) {
        return !Number.isFinite(value) ? -1 : value >= bad ? 2 : value >= warn ? 1 : 0
    }
    function tint(severity) {
        return severity < 0 ? theme.quiet : severity === 0 ? normal : severity === 1 ? warning : danger
    }
    readonly property int drops: level(stats.dropDelta, 1, 3)
    readonly property int misses: level(stats.missedPct, 2, 5)
    readonly property int render: level(stats.renderPct, 80, 100)
    readonly property int sync: level(Math.abs(stats.avMs), 50, 100)
    readonly property int load: Math.max(render, level(stats.cpuPct), level(stats.gpuPct),
                                         level(stats.interpolationPct, 80, 100))
    readonly property int overall: !Number.isFinite(stats.videoLive) && Math.max(render, drops) < 0
                                   ? -1 : Math.max(drops, misses, sync, load)
    readonly property string status: {
        if (overall < 0) return "暂无数据"
        if (overall === 0) return "运行正常"
        const reason = drops === overall ? "丢帧" : misses === overall ? "呈现"
                     : sync === overall ? "音画同步" : "负载"
        return reason + (overall === 1 ? "预警" : "异常")
    }

    component LabelText: Text {
        property string help: ""
        color: theme.fg
        font.family: Qt.platform.os === "windows" ? "Microsoft YaHei UI" : Qt.application.font.family
        font.pixelSize: 14
        textFormat: Text.PlainText
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        HoverHandler { id: hover }
        ToolTip.delay: 450
        ToolTip.visible: hover.hovered && (help.length > 0 || truncated)
        ToolTip.text: (help || text).replace(/&/g, "&amp;").replace(/</g, "&lt;")
    }

    component Section: Rectangle {
        id: section
        required property string title
        property string summary: ""
        property string summaryName: ""
        property color summaryColor: theme.muted
        property string help: ""
        default property alias body: area.data
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumWidth: 0
        implicitWidth: 316
        implicitHeight: Math.max(314, stack.implicitHeight + 28)
        radius: theme.radius
        color: theme.surface
        border.color: theme.line
        ColumnLayout {
            id: stack
            anchors.fill: parent
            anchors.margins: 14
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                Layout.minimumHeight: 24
                Layout.maximumHeight: 24
                LabelText {
                    text: section.title
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                }
                LabelText {
                    objectName: section.summaryName
                    text: section.summary
                    color: section.summaryColor
                    help: section.help
                    horizontalAlignment: Text.AlignRight
                    Layout.fillWidth: true
                    font.pixelSize: 12
                }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: theme.line }
            ColumnLayout {
                id: area
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.maximumHeight: Infinity
                spacing: 4
            }
        }
    }

    component Pair: RowLayout {
        id: pair
        required property string name
        required property string value
        property color valueColor: theme.fg
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.maximumHeight: Infinity
        spacing: 10
        LabelText { text: pair.name; color: theme.muted }
        LabelText {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignRight
            text: pair.value || "-"
            color: text === "-" ? theme.quiet : pair.valueColor
            font.weight: Font.Medium
        }
    }

    component Timing: RowLayout {
        id: timing
        required property string title
        required property var cost
        property bool detail: false
        Layout.fillWidth: true
        spacing: 8
        LabelText {
            Layout.preferredWidth: timing.detail ? 128 : 86
            text: timing.title
            font.pixelSize: timing.detail ? 12 : 13
            color: timing.detail ? theme.muted : theme.fg
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: timing.detail ? 4 : 6
            color: theme.border
            radius: 3
            Rectangle {
                height: parent.height
                width: panel.stats.totalMs > 0 && Number.isFinite(timing.cost)
                       ? parent.width * Math.min(1, timing.cost / panel.stats.totalMs) : 0
                radius: 3
                color: timing.detail ? theme.accent : panel.warning
            }
        }
        LabelText {
            Layout.preferredWidth: 79
            text: panel.fmt(timing.cost, 2, " ms")
            font.family: Qt.platform.os === "windows" ? "Consolas" : Qt.application.font.family
            color: text === "-" ? theme.quiet : theme.fg
            font.pixelSize: timing.detail ? 12 : 13
            horizontalAlignment: Text.AlignRight
        }
    }

    component Group: ColumnLayout {
        id: group
        required property string key
        required property string title
        property string buttonName: ""
        readonly property var entry: panel.stats.groups?.[key] || ({})
        readonly property var parts: entry.passes || []
        Layout.fillWidth: true
        spacing: 2
        Button {
            id: toggle
            objectName: group.buttonName
            Layout.fillWidth: true
            implicitHeight: 34
            padding: 0
            checkable: true
            enabled: group.parts.length > 0
            hoverEnabled: true
            Accessible.name: group.title + (checked ? "，折叠明细" : "，展开明细")
            background: Rectangle {
                radius: 4
                color: toggle.hovered || toggle.visualFocus ? theme.hover : "transparent"
                border.width: toggle.visualFocus ? 1 : 0
                border.color: theme.accent
            }
            contentItem: RowLayout {
                spacing: 4
                LabelText {
                    Layout.preferredWidth: 12
                    color: theme.muted
                    text: !toggle.enabled ? "" : toggle.checked ? "▾" : "▸"
                }
                Timing {
                    title: group.title + (group.parts.length > 1 || group.key === "filter" || group.key === "scale"
                                          ? (group.parts.length ? " (" + group.parts.length + ")" : "") : "")
                    cost: group.entry.ms
                }
            }
        }
        Repeater {
            model: toggle.checked ? group.parts : []
            Timing {
                required property var modelData
                Layout.leftMargin: 16
                Layout.preferredHeight: 25
                detail: true
                title: modelData.name || "未命名"
                cost: modelData.ms
            }
        }
    }

    component Rate: ColumnLayout {
        id: rate
        required property string name
        required property string unit
        required property var live
        required property var nominal
        required property var history
        property int severity: 0
        readonly property color ink: Number.isFinite(live) ? panel.tint(severity) : theme.quiet
        Layout.fillWidth: true
        Layout.preferredWidth: 140
        spacing: 2
        LabelText { text: rate.name; color: theme.muted; Layout.fillWidth: true }
        LabelText {
            text: panel.fmt(rate.live, 2, " " + rate.unit)
            color: rate.ink
            Layout.fillWidth: true
            font.family: Qt.platform.os === "windows" ? "Consolas" : Qt.application.font.family
            font.pixelSize: 23
            font.weight: Font.DemiBold
            minimumPixelSize: 15
            fontSizeMode: Text.HorizontalFit
        }
        LabelText {
            text: "标称 " + panel.fmt(rate.nominal, 2, " " + rate.unit)
            color: theme.quiet
            font.pixelSize: 12
            Layout.fillWidth: true
        }
        Canvas {
            id: trend
            Layout.fillWidth: true
            Layout.preferredHeight: 42
            property var samples: rate.history || []
            property color stroke: rate.ink
            property real target: rate.nominal || 0
            onSamplesChanged: requestPaint()
            onTargetChanged: requestPaint()
            onStrokeChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.clearRect(0, 0, width, height)
                const origin = target || rate.live
                if (!(origin > 0)) return
                const mid = height / 2
                ctx.strokeStyle = theme.border
                ctx.lineWidth = 1
                ctx.beginPath()
                for (let x = 0; x < width; x += 7) {
                    ctx.moveTo(x, mid)
                    ctx.lineTo(x + 4, mid)
                }
                ctx.stroke()
                let range = origin * 0.05
                for (const n of samples)
                    if (Number.isFinite(n)) range = Math.max(range, Math.abs(n - origin))
                ctx.beginPath()
                ctx.strokeStyle = stroke
                ctx.lineWidth = 2
                let connected = false
                for (let i = 0; i < samples.length; ++i) {
                    const n = samples[i]
                    if (!Number.isFinite(n)) { connected = false; continue }
                    const x = width - 1 - (samples.length - 1 - i) * (width - 2) / 59
                    const y = mid - (n - origin) / range * (mid - 2)
                    if (!connected) ctx.moveTo(x - 1, y)
                    ctx.lineTo(x, y)
                    connected = true
                }
                ctx.stroke()
            }
        }
    }

    component Gauge: ColumnLayout {
        id: gauge
        required property string name
        required property var progress
        required property string help
        property string value: panel.percent(progress)
        property int severity: panel.level(progress)
        readonly property color ink: panel.tint(severity)
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.maximumHeight: Infinity
        Layout.preferredWidth: 88
        spacing: 5
        Accessible.name: name + " " + value + "，" + help
        Item {
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: 72
            Layout.preferredHeight: 72
            Canvas {
                anchors.fill: parent
                property real ratio: Number.isFinite(gauge.progress) ? Math.min(gauge.progress / 100, 1) : 0
                property color stroke: gauge.ink
                onRatioChanged: requestPaint()
                onStrokeChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    const r = width / 2, start = -Math.PI / 2
                    ctx.lineWidth = 6
                    ctx.lineCap = "round"
                    ctx.beginPath()
                    ctx.strokeStyle = theme.border
                    ctx.arc(r, r, r - 4, 0, 2 * Math.PI)
                    ctx.stroke()
                    if (ratio <= 0) return
                    ctx.strokeStyle = stroke
                    ctx.beginPath()
                    ctx.arc(r, r, r - 4, start, start + ratio * 2 * Math.PI)
                    ctx.stroke()
                }
            }
            LabelText {
                anchors.centerIn: parent
                width: 58
                text: gauge.value
                font.family: Qt.platform.os === "windows" ? "Consolas" : Qt.application.font.family
                font.pixelSize: 17
                minimumPixelSize: 10
                fontSizeMode: Text.HorizontalFit
                font.weight: Font.DemiBold
                color: gauge.ink
                horizontalAlignment: Text.AlignHCenter
                help: gauge.help
            }
        }
        LabelText {
            Layout.fillWidth: true
            text: gauge.name
            help: gauge.help
            horizontalAlignment: Text.AlignHCenter
            color: theme.muted
        }
    }

    Rectangle { anchors.fill: parent; color: "#121318" }
    Flickable {
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: grid.height + 24
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        GridLayout {
            id: grid
            x: 12
            y: 12
            width: parent.width - 24
            height: Math.max(implicitHeight, panel.height - 24)
            columns: panel.columns
            uniformCellWidths: true
            columnSpacing: 10
            rowSpacing: 10

            Section {
                title: "信号"
                Pair { name: "输入"; value: panel.stats.input || "" }
                Pair { name: "解码"; value: panel.stats.decode || "" }
                Pair { name: "画面"; value: panel.stats.picture || "" }
                Pair { name: "色彩"; value: panel.stats.color || "" }
                Pair { name: "显示"; value: panel.stats.display || "" }
                Pair { name: "同步"; value: panel.stats.sync || "" }
                Pair { name: "缓冲"; value: panel.stats.cache || "" }
                Pair { name: "音频"; value: panel.stats.audio || "" }
            }
            Section {
                title: "GPU 渲染耗时"
                summary: "合计 " + panel.fmt(panel.stats.totalMs, 2) + " / 预算 " + panel.fmt(panel.stats.budgetMs, 2, " ms")
                summaryColor: panel.render > 0 ? panel.tint(panel.render) : theme.muted
                help: "条长表示占合计耗时的比例。合并执行的步骤只计一次，可展开查看。预算按视频标称帧率和当前倍速计算。"
                Group { key: "input"; title: "输入" }
                Group { key: "filter"; title: "滤镜"; buttonName: "performanceFilter" }
                Group { key: "scale"; title: "缩放"; buttonName: "performanceScale" }
                Group { key: "deband"; title: "去色带" }
                Group { key: "color"; title: "色彩" }
                Item { Layout.fillHeight: true }
            }
            Section {
                title: "帧率与节奏"
                summary: "渲染峰值 " + panel.fmt(panel.stats.peakMs, 2, " ms")
                help: "最近 60 次采样的最大渲染总耗时。虚线对应标称值，实线对应实时测量值。"
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    Rate {
                        name: "视频实时帧率"; unit: "fps"
                        live: panel.stats.videoLive; nominal: panel.stats.videoNominal
                        history: panel.stats.videoHistory
                    }
                    Rate {
                        name: "屏幕实时刷新率"; unit: "Hz"
                        live: panel.stats.screenLive; nominal: panel.stats.screenNominal
                        history: panel.stats.screenHistory
                        severity: panel.misses
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    LabelText {
                        text: panel.drops < 0 ? "丢帧 -" : panel.drops === 0 ? "无新增丢帧" : "新增丢帧 " + panel.stats.dropDelta
                        color: panel.tint(panel.drops)
                    }
                    Item { Layout.fillWidth: true }
                    LabelText {
                        text: "掉拍 " + panel.percent(panel.stats.missedPct)
                        color: panel.tint(panel.misses)
                        help: "实测刷新率低于屏幕标称值的比例"
                    }
                }
                Pair { name: "丢帧 / 解码丢帧"; value: panel.fmt(panel.stats.renderDrops) + " / " + panel.fmt(panel.stats.decodeDrops) }
                Pair { name: "延迟帧 / 错时帧"; value: panel.fmt(panel.stats.delayed) + " / " + panel.fmt(panel.stats.mistimed) }
                Pair { name: "音画差"; value: panel.fmt(panel.stats.avMs, 1, " ms"); valueColor: panel.sync > 0 ? panel.tint(panel.sync) : theme.fg }
            }
            Section {
                title: "各环节负载"
                summary: panel.status
                summaryName: "performanceSummary"
                summaryColor: panel.tint(panel.overall)
                GridLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.maximumHeight: Infinity
                    columns: 3
                    uniformCellWidths: true
                    rowSpacing: 8
                    Gauge {
                        name: "补帧"; progress: panel.stats.interpolationPct
                        severity: panel.level(progress, 80, 100)
                        help: "补帧渲染耗时占单帧预算的比例"
                    }
                    Gauge {
                        name: "渲染"; progress: panel.stats.renderPct
                        severity: panel.render
                        help: "GPU 渲染耗时占单帧预算的比例"
                    }
                    Gauge {
                        name: "呈现掉拍"; progress: panel.stats.missedPct
                        severity: panel.misses
                        help: "实测刷新率低于屏幕标称值的比例"
                    }
                    Gauge {
                        name: "GPU 占用"; progress: panel.stats.gpuPct
                        help: "本进程最忙的 GPU 引擎占用率"
                    }
                    Gauge {
                        name: "CPU 占用"; progress: panel.stats.cpuPct
                        help: "本进程占所有逻辑处理器的比例"
                    }
                    Gauge {
                        name: "丢帧"; progress: panel.stats.dropPct
                        value: panel.fmt(panel.stats.dropDelta)
                        severity: panel.drops
                        help: "本次采样新增的渲染与解码丢帧总数。圆环按这段时间的应播帧数计算。"
                    }
                }
            }
        }
    }
}
