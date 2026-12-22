import QtQml

// Exercise the real window without a decoder, media file or online playback.
QtObject {
    property string title: "Test clip"
    property bool playing: false
    property real position: 20
    property real duration: 120
    property real speed: 1
    property real frameRate: 60
    onPositionChanged: timeChanged()
    property real volume: 65
    property var recent: []
    property var tracks: []
    property string renderer: ""
    property string pipeline: ""
    property string stats: ""
    property string rtxStatus: ""
    property bool rtxAvailable: false
    property bool rtxHdrAvailable: false
    signal stoppedForClose()
    signal timeChanged()
    signal finished()
    signal message(string text)
    function toggle() { playing = !playing }
    function setSpeed(rate) { speed = rate }
    function seek(seconds) { position = seconds }
    function open(url, audio, referrer, name) { title = name }
    function snapshotPosition() {}
    function prepareClose() { return true }

    property QtObject online: QtObject {
        property string resolved: ""
        function supportsUrl(url) { return url.startsWith("https://www.bilibili.com/video/") }
        function resolve(url) { resolved = url }
        function cancel() {}
        property bool busy: false
        property string status: ""
        property var episodeTitles: []
        property var qualityTitles: []
        property int episodeIndex: -1
        property int qualityIndex: -1
        signal stateChanged()
        signal failed(string message)
        signal streamReady(string url, string audio, string referrer, string title)
        signal xmlReady(string xml)
        signal liveComment(string text)
    }
}
