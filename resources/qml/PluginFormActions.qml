import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

// Messages and Discard/Save of one settings form. Children go to the left of the buttons.
ColumnLayout {
    id: actions

    required property var form
    default property alias leading: leadingArea.data

    readonly property Theme theme: Theme {}

    spacing: 10
    Layout.fillWidth: true

    Label {
        objectName: "formError"
        visible: text.length > 0
        text: actions.form.errorMessage
        textFormat: Text.PlainText
        color: actions.theme.danger
        font.pixelSize: 11
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }
    Label {
        objectName: "formStatus"
        visible: text.length > 0
        text: actions.form.statusMessage
        textFormat: Text.PlainText
        color: actions.theme.muted
        font.pixelSize: 11
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }
    RowLayout {
        spacing: 8
        Layout.fillWidth: true
        RowLayout { id: leadingArea }
        Item { Layout.fillWidth: true }
        AppButton {
            objectName: "discardButton"
            enabled: actions.form.dirty
            text: qsTr("Descartar")
            variant: "flat"
            onClicked: actions.form.Discard()
        }
        AppButton {
            objectName: "saveButton"
            enabled: actions.form.dirty
            text: qsTr("Salvar")
            onClicked: actions.form.Save()
        }
    }
}
