import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BoardGui

ApplicationWindow {
    id: window
    width: Theme.screenWidth
    height: Theme.screenHeight
    visible: true
    title: "Board GUI"
    color: Theme.background
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontBody

    // ---- Navigation -------------------------------------------------------
    // One place that knows about every screen. Screens call
    // window.navigateTo("race") etc. instead of pushing components themselves.
    readonly property var routes: ({
        "setup":    setupScreen,
        "sensor":   sensorScreen,
        "race":     raceScreen,
        "remote":   remoteScreen,
        "settings": settingsScreen
    })

    // Which screen is showing, so the SideBar can highlight it. Stack depth
    // alone can't tell us, because navigateTo replaces rather than pushes.
    property string currentRoute: "home"

    function navigateTo(name) {
        if (name === "home") { goHome(); return }
        if (name === currentRoute) return   // re-tapping the active item shouldn't reset the screen
        const comp = routes[name]
        if (!comp) {
            console.warn("Unknown route:", name)
            return
        }
        // If we're already deeper than home, replace instead of stacking forever
        if (stack.depth > 1)
            stack.replace(stack.currentItem, comp)
        else
            stack.push(comp)
        currentRoute = name
    }

    function goHome() { stack.pop(null); currentRoute = "home" }   // pop back to MainScreen
    function goBack() {
        if (stack.depth > 1) stack.pop()
        if (stack.depth === 1) currentRoute = "home"
    }

    // sidebar on the left, page header + screens on the right
    RowLayout {
        anchors.fill: parent
        spacing: 0

        SideBar {
            Layout.fillHeight: true
            Layout.preferredWidth: Theme.sidebarWidth
            currentRoute: window.currentRoute
            onNavigate: (route) => window.navigateTo(route)
            onPowerRequested: powerDialog.open()
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            PageHeader {
                Layout.fillWidth: true
                title: stack.currentItem && stack.currentItem.title ? stack.currentItem.title : ""
                subtitle: stack.currentItem && stack.currentItem.subtitle ? stack.currentItem.subtitle : ""
            }

            StackView {
                id: stack
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                initialItem: mainScreen

                // Quick crossfade instead of the default slide: with a sidebar
                // there is no "direction" to slide in, and fades feel calmer.
                pushEnter:    Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.animNormal; easing.type: Theme.easing } }
                pushExit:     Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.animFast } }
                popEnter:     Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.animNormal; easing.type: Theme.easing } }
                popExit:      Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.animFast } }
                replaceEnter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.animNormal; easing.type: Theme.easing } }
                replaceExit:  Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.animFast } }
            }
        }
    }

    // on-screen keyboard for text fields, on the board only (see KeyboardPanel.qml)
    Loader {
        anchors.fill: parent
        z: 99
        active: onScreenKeyboard
        source: "KeyboardPanel.qml"
    }

    // Sidebar power button: shut down or reboot the Pi. The firmware does it (it runs as root), so
    // it only works while the firmware is running.
    Dialog {
        id: powerDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 460
        modal: true
        padding: Theme.spacingLg
        property string sent: ""   // "" = asking, else what was sent ("off" / "reboot")
        onAboutToShow: sent = ""

        background: Rectangle {
            radius: Theme.radius
            color: Theme.surface
            border.color: Theme.border
        }

        contentItem: ColumnLayout {
            spacing: Theme.spacingMd

            Text {
                Layout.fillWidth: true
                text: powerDialog.sent === "off"    ? "Shutting down"
                    : powerDialog.sent === "reboot" ? "Restarting the Pi"
                    : "Power"
                color: Theme.textPrimary
                font.pixelSize: Theme.fontTitle
                font.bold: true
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: !backend.connected && !powerDialog.sent ? Theme.danger : Theme.textMuted
                font.pixelSize: Theme.fontBody
                text: powerDialog.sent === "off"
                      ? "Wait until the Pi's green light stops flashing (about 20 s), then it's safe to unplug."
                    : powerDialog.sent === "reboot"
                      ? "The screen goes blank and comes back in about a minute."
                    : !backend.connected
                      ? "The firmware isn't running, so the Pi can't be shut down from here. Unplugging it now could damage the SD card."
                    : backend.raceActive
                      ? "A heat is running and will be lost."
                      : "Shut the Pi down before unplugging it."
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: Theme.spacingSm
                spacing: Theme.spacingSm
                visible: !powerDialog.sent
                AppButton {
                    Layout.fillWidth: true
                    text: "Cancel"
                    onClicked: powerDialog.close()
                }
                AppButton {
                    Layout.fillWidth: true
                    text: "Restart Pi"
                    enabled: backend.connected
                    onClicked: { virtualRemote.reboot(); powerDialog.sent = "reboot" }
                }
                AppButton {
                    Layout.fillWidth: true
                    text: "Power off"
                    variant: "danger"
                    enabled: backend.connected
                    onClicked: { virtualRemote.powerOff(); powerDialog.sent = "off" }
                }
            }
        }
    }

    // Escape / hardware back button
    Shortcut { sequences: [StandardKey.Back, "Esc"]; onActivated: window.goBack() }

    // ---- Screen components --------------------------------------------------
    Component { id: mainScreen;     MainScreen     { onOpenScreen: (name) => window.navigateTo(name) } }
    Component { id: setupScreen;    SetupScreen    { onStartRace: window.navigateTo("race") } }
    Component { id: sensorScreen;   SensorScreen   {} }
    Component { id: raceScreen;     RaceScreen     {} }
    Component { id: remoteScreen;   RemoteScreen   {} }
    Component { id: settingsScreen; SettingsScreen {} }
}
