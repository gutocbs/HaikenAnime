import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

// Page of any plugin, always in the same order: state, account, options, test. Parts the plugin does not have
// are left out.
ColumnLayout {
    id: page

    /// PluginSettingsController with a plugin open.
    required property var controller

    readonly property Theme theme: Theme {}
    readonly property var plugin: controller.openPlugin
    readonly property var form: controller.page
    readonly property bool readable: plugin.readable !== false

    spacing: 16

    function takeFocus(reason) {
        backButton.forceActiveFocus(reason)
    }

    AppButton {
        id: backButton
        objectName: "backButton"
        variant: "flat"
        text: qsTr("‹  Plugins")
        // Lines the text up with the page; the padding only shows on hover.
        Layout.leftMargin: -leftPadding
        onClicked: page.controller.ClosePlugin()
    }

    RowLayout {
        spacing: 14
        Layout.fillWidth: true

        ColumnLayout {
            spacing: 6
            Layout.fillWidth: true
            Label {
                objectName: "pluginName"
                text: page.plugin.displayName || ""
                textFormat: Text.PlainText
                color: page.theme.ink
                font.pixelSize: 20
                font.weight: Font.Bold
            }
            PluginStatusBadge {
                plugin: page.plugin
                Layout.fillWidth: true
            }
        }
        Switch {
            objectName: "enabledSwitch"
            enabled: page.readable
            checked: page.plugin.enabled === true
            onToggled: {
                page.controller.SetEnabled(page.plugin.id, checked)
                // The saved state wins: a switch that could not be saved goes back.
                checked = Qt.binding(() => page.plugin.enabled === true)
            }
            Accessible.name: qsTr("Ligar %1").arg(page.plugin.displayName || "")
            Accessible.description: page.plugin.enabledLabel || ""
        }
    }

    ColumnLayout {
        spacing: 3
        Layout.fillWidth: true
        Label {
            text: page.plugin.enabledLabel || ""
            color: page.theme.ink
            font.pixelSize: 12
            font.weight: Font.DemiBold
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        Label {
            visible: text.length > 0
            text: page.plugin.enabledDescription || ""
            color: page.theme.muted
            font.pixelSize: 11
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        Label {
            objectName: "switchError"
            visible: text.length > 0
            text: page.plugin.error || ""
            textFormat: Text.PlainText
            color: page.theme.danger
            font.pixelSize: 11
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
    }

    Loader {
        objectName: "accountLoader"
        active: page.plugin.hasAccount === true
        visible: active
        Layout.fillWidth: true
        sourceComponent: PluginAccountSection { controller: page.controller }
    }

    Rectangle {
        visible: !page.readable || page.form.fields.length > 0
        Layout.fillWidth: true
        implicitHeight: optionsColumn.implicitHeight + 34
        color: page.theme.surfaceSoft
        radius: 7
        border.color: page.theme.line

        ColumnLayout {
            id: optionsColumn
            anchors.fill: parent
            anchors.margins: 17
            spacing: 14

            Label {
                objectName: "unreadableText"
                visible: !page.readable
                text: qsTr("As opções estão bloqueadas para não apagar o que está salvo. Reabra o Haiken Anime para tentar de novo.")
                color: page.theme.ink
                font.pixelSize: 12
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Repeater {
                model: page.form.fields.length
                delegate: PluginSettingField {
                    required property int index
                    field: page.form.fields[index] || ({})
                    controller: page.form
                    optionsController: page.controller
                }
            }
        }
    }

    PluginFormActions {
        form: page.form

        AppButton {
            objectName: "testButton"
            enabled: page.readable && !page.controller.busy
            text: page.controller.busy ? qsTr("Testando…") : qsTr("Testar conexão")
            variant: "secondary"
            onClicked: page.controller.TestConnection()
        }
    }
}
