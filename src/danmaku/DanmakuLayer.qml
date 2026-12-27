// SPDX-License-Identifier: GPL-3.0-only
import QtQuick
import Player.Danmaku 1.0

Item {
    id: root

    // The player owns the media clock. A fixed position freezes the overlay,
    // and the clock's rate is already reflected in the supplied position.
    property real position: 0
    property bool playing: false
    property real speed: 1
    property real scrollSpeed: 1
    property bool mergeEnabled: false
    property int mergeMinimum: 2
    property real mergeInterval: 5
    property real offset: 0
    property real fontSize: 24
    property string fontFamily: comments.defaultFontFamily
    property bool bold: true
    property bool outlined: true
    property color outlineColor: "#cc111820"
    property real density: 0.8
    property real area: 0.66
    property string blocked: ""
    property bool avoidSubtitles: true

    readonly property int count: comments.count
    readonly property bool loading: comments.loading
    readonly property int densityRevision: comments.revision
    readonly property bool hasScrolling: items.scrolling > 0
    readonly property string errorString: comments.errorString
    readonly property real timelinePosition: isFinite(position - offset) ? position - offset : 0
    property bool initialized: false

    clip: true

    signal loadFinished(url source, bool success, string error)

    function load(source: url): bool {
        return comments.load(source)
    }

    function loadXml(xml: string): bool {
        return comments.loadXml(xml)
    }

    function loadAsync(source: url) {
        comments.loadAsync(source)
    }

    function loadXmlAsync(xml: var) {
        comments.loadXmlAsync(xml)
    }

    function importRules(source: url): string {
        return comments.importRules(source)
    }

    function exportRules(target: url, rules: string): bool {
        return comments.exportRules(target, rules)
    }

    function densityBins(duration: real, bins: int): var {
        return comments.densityBins(duration, bins, offset)
    }

    function pushLive(text: string): bool {
        return comments.pushLive(text)
    }

    function queueLive(text: string) {
        comments.queueLive(text)
    }

    function clear() {
        comments.clear()
    }

    function resync() {
        comments.resync()
    }

    function configureModel() {
        comments.configure(width, height, fontSize, visible ? density : 0, area, blocked,
                           avoidSubtitles, fontFamily, bold, scrollSpeed,
                           mergeEnabled, mergeMinimum, mergeInterval)
    }

    function scheduleConfiguration() {
        if (initialized)
            Qt.callLater(configureModel)
    }

    Component.onCompleted: {
        configureModel()
        comments.setPosition(timelinePosition)
        initialized = true
    }

    onWidthChanged: scheduleConfiguration()
    onScrollSpeedChanged: scheduleConfiguration()
    onMergeEnabledChanged: scheduleConfiguration()
    onMergeMinimumChanged: scheduleConfiguration()
    onMergeIntervalChanged: scheduleConfiguration()
    onOffsetChanged: ++comments.revision
    onHeightChanged: scheduleConfiguration()
    onFontSizeChanged: scheduleConfiguration()
    onDensityChanged: scheduleConfiguration()
    onAreaChanged: scheduleConfiguration()
    onBlockedChanged: scheduleConfiguration()
    onAvoidSubtitlesChanged: scheduleConfiguration()
    onFontFamilyChanged: scheduleConfiguration()
    onBoldChanged: scheduleConfiguration()
    onVisibleChanged: scheduleConfiguration()

    onTimelinePositionChanged: {
        if (initialized)
            comments.setPosition(timelinePosition)
    }

    DanmakuModel {
        id: comments
        property int revision: 0
        onDensityChanged: ++revision
        onLoadFinished: (source, success, error) => root.loadFinished(source, success, error)
    }

    Repeater {
        id: items
        property int scrolling: 0
        model: comments
        onItemAdded: (index, item) => { if (item.commentVelocity !== 0) ++scrolling }
        onItemRemoved: (index, item) => { if (item && item.commentVelocity !== 0) --scrolling }

        Text {
            required property string commentText
            required property color commentColor
            required property int commentPixelSize
            required property real commentY
            required property real commentStart
            required property real commentStartX
            required property real commentVelocity

            x: commentStartX + (commentVelocity === 0 ? 0 : commentVelocity * (root.timelinePosition - commentStart))
            y: commentY
            text: commentText
            textFormat: Text.PlainText
            font.family: root.fontFamily
            font.pixelSize: commentPixelSize
            font.bold: root.bold
            color: commentColor
            style: root.outlined ? Text.Outline : Text.Normal
            styleColor: (0.2126 * color.r + 0.7152 * color.g + 0.0722 * color.b) < 0.18
                        ? "#aaffffff" : root.outlineColor
            renderType: Text.QtRendering
        }
    }
}
