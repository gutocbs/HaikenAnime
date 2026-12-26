import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15

// Every plugin in one list, then the rules they share. Opening a plugin replaces both with its page.
// Nothing here depends on which plugins exist.
ColumnLayout {
    id: pluginScreen

    property var controller: pluginSettingsController

    readonly property Theme theme: Theme {}
    readonly property bool pageOpen: controller.openPlugin.id !== undefined
    // Plugin whose page was opened here; its row takes the focus back.
    property string lastOpened: ""

    spacing: 16

    // Coming back to this section starts on the list; drafts are kept by the controller.
    Component.onCompleted: controller.ClosePlugin()

    Loader {
        Layout.fillWidth: true
        sourceComponent: pluginScreen.pageOpen ? pageContent : listContent
        // The focused control is gone with the previous content; without this, the keyboard would be lost.
        onLoaded: if (pluginScreen.lastOpened.length > 0) item.takeFocus(Qt.TabFocusReason)
    }

    Component {
        id: pageContent
        PluginPage {
            objectName: "pluginPage"
            controller: pluginScreen.controller
        }
    }

    Component {
        id: listContent
        ColumnLayout {
            objectName: "pluginList"
            spacing: 16

            function takeFocus(reason) {
                for (let index = 0; index < rowRepeater.count; ++index) {
                    const entry = rowRepeater.itemAt(index)
                    if (entry.plugin.id === pluginScreen.lastOpened) entry.takeFocus(reason)
                }
            }

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: rows.implicitHeight + 12
                color: pluginScreen.theme.surfaceSoft
                radius: 7
                border.color: pluginScreen.theme.line

                ColumnLayout {
                    id: rows
                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 0

                    // The model is the count: a new state must not recreate the rows and drop the keyboard focus.
                    Repeater {
                        id: rowRepeater
                        model: pluginScreen.controller.plugins.length
                        delegate: ColumnLayout {
                            id: entry
                            required property int index
                            readonly property var plugin: pluginScreen.controller.plugins[index] || ({})
                            spacing: 0
                            Layout.fillWidth: true

                            function takeFocus(reason) {
                                row.forceActiveFocus(reason)
                            }

                            Rectangle {
                                visible: entry.index > 0
                                Layout.fillWidth: true
                                Layout.leftMargin: 11
                                Layout.rightMargin: 11
                                implicitHeight: 1
                                color: pluginScreen.theme.line
                            }
                            PluginListRow {
                                id: row
                                plugin: entry.plugin
                                Layout.fillWidth: true
                                onClicked: {
                                    pluginScreen.lastOpened = entry.plugin.id
                                    pluginScreen.controller.OpenPlugin(entry.plugin.id)
                                }
                                onSwitched: enabled => pluginScreen.controller.SetEnabled(entry.plugin.id, enabled)
                            }
                        }
                    }
                }
            }

            Label {
                text: qsTr("Regras de reconhecimento")
                color: pluginScreen.theme.ink
                font.pixelSize: 16
                font.weight: Font.Bold
                Layout.topMargin: 8
            }
            Label {
                visible: pluginScreen.controller.rules.readOnly
                text: qsTr("As regras salvas não puderam ser lidas; as regras padrão estão em uso.")
                color: pluginScreen.theme.danger
                font.pixelSize: 12
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Rectangle {
                visible: pluginScreen.controller.rules.fields.length > 0
                Layout.fillWidth: true
                implicitHeight: rulesColumn.implicitHeight + 34
                color: pluginScreen.theme.surfaceSoft
                radius: 7
                border.color: pluginScreen.theme.line

                ColumnLayout {
                    id: rulesColumn
                    anchors.fill: parent
                    anchors.margins: 17
                    spacing: 14
                    Repeater {
                        model: pluginScreen.controller.rules.fields.length
                        delegate: PluginSettingField {
                            required property int index
                            field: pluginScreen.controller.rules.fields[index] || ({})
                            controller: pluginScreen.controller.rules
                        }
                    }
                }
            }
            PluginFormActions { form: pluginScreen.controller.rules }
        }
    }
}
