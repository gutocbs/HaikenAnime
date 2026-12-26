import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

// Account of any plugin that has one. Texts about one service come from the plugin,
// through accountMessage.
Rectangle {
    id: accountSection

    required property var controller

    readonly property Theme theme: Theme {}
    readonly property string accountState: controller.accountState
    readonly property bool hasAccount: accountState !== "disconnected" && accountState !== "connecting"

    implicitHeight: accountColumn.implicitHeight + 34
    color: theme.surfaceSoft
    radius: 7
    border.color: theme.line

    ColumnLayout {
        id: accountColumn
        anchors.fill: parent
        anchors.margins: 17
        spacing: 12

        Label {
            objectName: "accountTitle"
            text: {
                switch (accountSection.accountState) {
                case "connecting": return qsTr("Aguardando login…")
                case "connected": return accountSection.controller.accountName.length > 0
                    ? qsTr("Conectado como %1").arg(accountSection.controller.accountName) : qsTr("Conta conectada")
                case "needsLogin": return qsTr("Entre novamente")
                case "unavailable": return qsTr("Conta indisponível no momento")
                default: return qsTr("Conta não conectada")
                }
            }
            textFormat: Text.PlainText
            color: accountSection.theme.ink
            font.pixelSize: 13
            font.weight: Font.DemiBold
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        Label {
            visible: text.length > 0
            text: accountSection.controller.accountMessage
            textFormat: Text.PlainText
            color: accountSection.theme.muted
            font.pixelSize: 11
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        RowLayout {
            spacing: 8
            AppButton {
                objectName: "connectButton"
                visible: accountSection.accountState !== "connected" && accountSection.accountState !== "connecting"
                text: qsTr("Conectar")
                onClicked: accountSection.controller.Connect()
            }
            AppButton {
                objectName: "cancelButton"
                visible: accountSection.accountState === "connecting"
                text: qsTr("Cancelar")
                variant: "secondary"
                onClicked: accountSection.controller.CancelConnect()
            }
            AppButton {
                objectName: "disconnectButton"
                visible: accountSection.hasAccount
                text: qsTr("Desconectar")
                variant: "danger"
                onClicked: accountSection.controller.Disconnect()
            }
        }
    }
}
