import QtQuick 2.15
import QtQuick.Controls.Basic as Basic
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

// One plugin of the list: opens its page by click, Enter or Space; the switch acts at once.
Basic.AbstractButton {
    id: row

    property var plugin: ({})
    signal switched(bool enabled)

    readonly property Theme theme: Theme {}

    objectName: "pluginRow"
    leftPadding: 17
    rightPadding: 17
    topPadding: 11
    bottomPadding: 11
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()

    Accessible.role: Accessible.Button
    Accessible.name: qsTr("%1, %2. Abrir opções").arg(plugin.displayName || "").arg(plugin.statusText || "")

    HoverHandler { cursorShape: Qt.PointingHandCursor }

    background: Rectangle {
        radius: 6
        color: row.down ? row.theme.accentSoft : row.hovered ? row.theme.surface : "transparent"
        border.width: row.activeFocus ? 2 : 0
        border.color: row.theme.ink
    }

    contentItem: RowLayout {
        spacing: 14

        Label {
            text: row.plugin.displayName || ""
            textFormat: Text.PlainText
            color: row.theme.ink
            font.pixelSize: 14
            font.weight: Font.DemiBold
            elide: Text.ElideRight
            Layout.preferredWidth: 120
        }
        ColumnLayout {
            spacing: 3
            Layout.fillWidth: true

            PluginStatusBadge {
                plugin: row.plugin
                Layout.fillWidth: true
            }
            Label {
                objectName: "unsavedText"
                visible: row.plugin.unsaved === true
                text: qsTr("Alterações não salvas")
                color: row.theme.accent
                font.pixelSize: 11
                Layout.leftMargin: 24
            }
            Label {
                objectName: "switchError"
                visible: text.length > 0
                text: row.plugin.error || ""
                textFormat: Text.PlainText
                color: row.theme.danger
                font.pixelSize: 11
                wrapMode: Text.Wrap
                Layout.leftMargin: 24
                Layout.fillWidth: true
            }
        }
        Switch {
            id: enabledSwitch
            objectName: "enabledSwitch"
            enabled: row.plugin.readable !== false
            checked: row.plugin.enabled === true
            onToggled: {
                row.switched(checked)
                // The saved state wins: a switch that could not be saved goes back.
                checked = Qt.binding(() => row.plugin.enabled === true)
            }
            Accessible.name: qsTr("Ligar %1").arg(row.plugin.displayName || "")
        }
        Text {
            text: "›"
            color: row.theme.muted
            font.pixelSize: 20
            Accessible.ignored: true
        }
    }
}
