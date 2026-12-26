import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

// Renders one schema field generically. Plugin-specific behavior stays in C++:
// this file only presents the field and forwards edits to controller.SetValue.
ColumnLayout {
    id: fieldRoot

    property var field: ({})
    /// PluginSettingsForm of the field.
    property var controller
    /// PluginSettingsController; only for fields whose options come from the plugin's service.
    property var optionsController: null

    readonly property Theme theme: Theme {}

    spacing: 5
    Layout.fillWidth: true

    // Typing or stepping breaks the bindings below, so the inputs follow the field again on every change of it.
    function showValue() {
        if (field.type === "text") textInput.text = field.value || ""
        if (field.type === "number") {
            numberInput.from = field.minimum || 0
            numberInput.to = field.maximum || 1000000
            numberInput.value = Number(field.value)
        }
        if (field.type === "secret") secretInput.text = ""
    }
    onFieldChanged: showValue()
    Component.onCompleted: showValue()

    RowLayout {
        Layout.fillWidth: true
        Label {
            text: fieldRoot.field.label + (fieldRoot.field.required ? " *" : "")
            color: theme.ink
            font.pixelSize: 12
            font.weight: Font.DemiBold
            Layout.fillWidth: true
        }
        Switch {
            visible: fieldRoot.field.type === "boolean"
            checked: fieldRoot.field.type === "boolean" && fieldRoot.field.value === true
            onToggled: function() { fieldRoot.controller.SetValue(fieldRoot.field.key, checked) }
            Accessible.name: fieldRoot.field.label
        }
    }

    Label {
        visible: (fieldRoot.field.description || "").length > 0
        text: fieldRoot.field.description || ""
        color: theme.muted
        font.pixelSize: 11
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }

    AppTextField {
        id: textInput
        objectName: "textInput"
        visible: fieldRoot.field.type === "text"
        Layout.fillWidth: true
        onEditingFinished: if (text !== fieldRoot.field.value) fieldRoot.controller.SetValue(fieldRoot.field.key, text)
        Accessible.name: fieldRoot.field.label
    }

    AppSpinBox {
        id: numberInput
        visible: fieldRoot.field.type === "number"
        editable: true
        onValueModified: fieldRoot.controller.SetValue(fieldRoot.field.key, value)
        Accessible.name: fieldRoot.field.label
    }

    AppComboBox {
        visible: fieldRoot.field.type === "selection"
        Layout.fillWidth: true
        model: fieldRoot.field.options || []
        textRole: "label"
        valueRole: "value"
        currentIndex: Math.max(0, indexOfValue(fieldRoot.field.value))
        onActivated: fieldRoot.controller.SetValue(fieldRoot.field.key, currentValue)
        Accessible.name: fieldRoot.field.label
    }

    RowLayout {
        visible: fieldRoot.field.type === "secret"
        Layout.fillWidth: true
        spacing: 8

        // Secrets are write-only: the stored value is never shown, only whether one exists.
        AppTextField {
            id: secretInput
            Layout.fillWidth: true
            echoMode: TextInput.Password
            text: ""
            placeholderText: fieldRoot.field.hasSecret ? qsTr("Valor salvo (oculto)") : qsTr("Não configurado")
            onEditingFinished: if (text.length > 0) fieldRoot.controller.SetValue(fieldRoot.field.key, text)
            Accessible.name: fieldRoot.field.label
        }
        AppButton {
            visible: fieldRoot.field.hasSecret === true
            text: qsTr("Remover")
            variant: "flat"
            onClicked: fieldRoot.controller.ClearSecret(fieldRoot.field.key)
        }
    }

    Loader {
        active: fieldRoot.optionsController !== null && (fieldRoot.field.type === "remoteSelection"
                                                          || fieldRoot.field.type === "remoteMultiSelection")
        visible: active
        Layout.fillWidth: true
        sourceComponent: PluginRemoteOptions {
            field: fieldRoot.field
            controller: fieldRoot.optionsController
        }
    }
}
