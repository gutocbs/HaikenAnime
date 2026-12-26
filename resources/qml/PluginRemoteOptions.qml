import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

// Options of a field that come from the plugin's service: one choice or several.
ColumnLayout {
    id: remote

    property var field: ({})
    /// PluginSettingsController.
    property var controller

    readonly property Theme theme: Theme {}
    readonly property var options: (controller ? controller.remoteOptions[field.key] : undefined) || ({})
    readonly property var items: options.items || []
    readonly property bool multiple: field.type === "remoteMultiSelection"

    spacing: 6
    Layout.fillWidth: true

    function nameOf(item) {
        return item.available === false ? qsTr("Indisponível no momento (%1)").arg(item.name) : (item.name || "")
    }

    Label {
        objectName: "optionsMessage"
        visible: text.length > 0
        text: remote.options.state === "loading" ? qsTr("Carregando…")
            : remote.options.state === "ready" ? (remote.items.length === 0 ? qsTr("Nenhuma opção encontrada.") : "")
            : (remote.options.message || "")
        textFormat: Text.PlainText
        color: remote.options.state === "failed" ? remote.theme.danger : remote.theme.muted
        font.pixelSize: 12
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }
    AppButton {
        objectName: "retryButton"
        visible: remote.options.state === "failed"
        text: qsTr("Tentar de novo")
        variant: "secondary"
        onClicked: remote.controller.LoadOptions(remote.field.key)
    }

    // The model is the count: choosing an option must not recreate the controls and drop the keyboard focus.
    Flow {
        visible: !remote.multiple && remote.items.length > 0
        spacing: 12
        Layout.fillWidth: true
        Repeater {
            model: remote.multiple ? 0 : remote.items.length
            delegate: RadioButton {
                required property int index
                readonly property var item: remote.items[index] || ({})
                objectName: "option"
                text: remote.nameOf(item)
                checked: item.selected === true
                onClicked: remote.controller.SetOptionSelected(remote.field.key, item.id, true)
            }
        }
    }
    Flow {
        visible: remote.multiple && remote.items.length > 0
        spacing: 12
        Layout.fillWidth: true
        Repeater {
            model: remote.multiple ? remote.items.length : 0
            delegate: CheckBox {
                id: box
                required property int index
                readonly property var item: remote.items[index] || ({})
                objectName: "option"
                text: remote.nameOf(item)
                checked: item.selected === true
                onClicked: remote.controller.SetOptionSelected(remote.field.key, item.id, box.checked)
            }
        }
    }
}
