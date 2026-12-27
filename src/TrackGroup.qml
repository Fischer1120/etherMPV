pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "render"

ColumnLayout {
    id: group
    required property bool subtitles
    required property var session
    readonly property var tracks: subtitles ? session.subtitleTracks : session.audioTracks
    readonly property int selectedId: subtitles ? session.selectedSubtitle : session.selectedAudio
    signal loadSubtitle()
    Layout.fillWidth: true
    spacing: 4
    DesktopTheme { id: theme }

    SectionHeader {
        id: header
        objectName: group.subtitles ? "subtitleHeader" : "audioHeader"
        text: group.subtitles ? "字幕" : "音轨"
        count: group.tracks.length
    }
    Repeater {
        model: header.expanded ? group.tracks : []
        delegate: ItemDelegate {
            id: row
            required property var modelData
            objectName: (group.subtitles ? "subtitleTrack" : "audioTrack") + modelData.id
            Layout.fillWidth: true
            implicitHeight: 34
            highlighted: group.selectedId === modelData.id
            background: Rectangle {
                radius: theme.radius
                color: row.highlighted ? theme.accentSurface : row.hovered ? theme.hover : "transparent"
            }
            contentItem: Text {
                text: (row.highlighted ? "✓  " : "     ") + row.modelData.label
                font.pixelSize: 13
                color: row.highlighted ? theme.accent : theme.fg
                textFormat: Text.PlainText
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }
            onClicked: group.subtitles ? group.session.selectSubtitle(modelData.id) : group.session.selectAudio(modelData.id)
        }
    }
    RowLayout {
        visible: header.expanded && group.subtitles
        ActionButton { text: "隐藏字幕"; selected: group.selectedId === 0; onClicked: group.session.selectSubtitle(0) }
        ActionButton { text: "加载外挂字幕"; onClicked: group.loadSubtitle() }
    }
}
