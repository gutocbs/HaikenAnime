import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

// State of a plugin: the sign inside the badge tells the states apart without depending on color.
RowLayout {
    id: badge

    property var plugin: ({})

    readonly property Theme theme: Theme {}
    readonly property string shownState: plugin.readable === false ? "unavailable" : (plugin.state || "off")
    readonly property color tone: shownState === "ready" ? theme.success
                                : shownState === "actionNeeded" ? theme.warning
                                : shownState === "unavailable" ? theme.danger
                                : shownState === "connecting" ? theme.accent : theme.muted

    spacing: 8

    Rectangle {
        Layout.alignment: Qt.AlignTop
        implicitWidth: 16
        implicitHeight: 16
        radius: 8
        color: badge.shownState === "off" ? "transparent" : badge.tone
        border.color: badge.tone

        Text {
            anchors.centerIn: parent
            text: badge.shownState === "ready" ? "✓"
                : badge.shownState === "actionNeeded" ? "!"
                : badge.shownState === "unavailable" ? "×"
                : badge.shownState === "connecting" ? "…" : "–"
            color: badge.shownState === "off" ? badge.tone : badge.theme.surface
            font.pixelSize: 11
            font.weight: Font.Bold
            Accessible.ignored: true
        }
    }
    Label {
        objectName: "statusText"
        text: badge.plugin.statusText || ""
        textFormat: Text.PlainText
        color: badge.shownState === "actionNeeded" || badge.shownState === "unavailable" ? badge.tone : badge.theme.muted
        font.pixelSize: 12
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }
}
