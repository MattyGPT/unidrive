import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1020
    height: 700
    minimumWidth: 740
    minimumHeight: 500
    visible: true
    title: "UniDrive"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    property int tab: 0
    property int selectedProfileIndex: 0
    property string pendingRestorePath: ""
    property string pendingRestoreLabel: ""
    property var inspectedEvent: null
    property string inspectedLogDetail: ""

    readonly property bool typing: newProfileDialog.opened
                                   || restoreDialog.opened
                                   || eventDetailDialog.opened
                                   || searchField.activeFocus
                                   || profLocalField.activeFocus
                                   || profRemoteField.activeFocus
                                   || profIgnoresArea.activeFocus
                                   || nasHostField.activeFocus
                                   || nasMountField.activeFocus

    readonly property color panelColor: theme.colors.lighter_background || theme.background
    readonly property color mutedColor: theme.colors.dark_foreground || theme.colors.muted || theme.foreground
    readonly property color dangerColor: theme.colors.red || "#e5534b"
    readonly property color okColor: theme.colors.green || "#57ab5a"
    readonly property color warnColor: theme.colors.yellow || "#d29922"

    function stateLabel(st) {
        if (st === "syncing") return qsTr("Syncing")
        if (st === "offline") return qsTr("Offline")
        if (st === "paused") return qsTr("Paused")
        if (st === "warning") return qsTr("Completed with warnings")
        if (st === "error") return qsTr("Sync error")
        return qsTr("Up to date")
    }

    function stateDotColor(st) {
        if (st === "syncing") return theme.accent
        if (st === "error") return win.dangerColor
        if (st === "warning") return win.warnColor
        if (st === "offline" || st === "paused") return win.mutedColor
        return win.okColor
    }

    function actionSymbol(act) {
        if (act === "upload" || act === "dry_upload") return "↑"
        if (act === "download" || act === "dry_download") return "↓"
        if (act === "delete" || act === "dry_delete") return "×"
        if (act === "failed" || act === "conflict") return "!"
        return "·"
    }

    function actionLabel(act) {
        if (act === "upload" || act === "dry_upload") return qsTr("Upload")
        if (act === "download" || act === "dry_download") return qsTr("Download")
        if (act === "delete" || act === "dry_delete") return qsTr("Deleted")
        if (act === "failed") return qsTr("Failed")
        if (act === "conflict") return qsTr("Conflict")
        if (act === "skipped") return qsTr("Skipped")
        return act || ""
    }

    function suggestIgnoreFolder(relPath) {
        if (!relPath) return ""
        const parts = relPath.split("/").filter(function(p) { return p.length > 0 })
        if (parts.length <= 1) return ""
        // For dotfiles like .config/google-chrome/Default/Cookies, suggest .config/google-chrome
        if ((parts[0] === ".config" || parts[0] === ".local") && parts.length >= 3) {
            if (parts[0] === ".local" && (parts[1] === "share" || parts[1] === "state") && parts.length >= 4)
                return parts[0] + "/" + parts[1] + "/" + parts[2]
            return parts[0] + "/" + parts[1]
        }
        parts.pop()
        return parts.join("/")
    }

    function diagnosisHint(detail) {
        const lower = (detail || "").toLowerCase()
        if (lower.indexOf("modified during synchronization") >= 0)
            return qsTr("A running app or browser updated this file while Unison was scanning. Exclude this file or its parent folder if you don't need live app state synced.")
        if (lower.indexOf("no such file or directory") >= 0)
            return qsTr("This temporary or lock file disappeared before Unison finished copying it. Excluding its folder prevents repeated warnings.")
        if (lower.indexOf("permission denied") >= 0)
            return qsTr("Unison could not read or write this file due to filesystem permissions.")
        return ""
    }

    function inspectEvent(ev) {
        if (!ev) return
        win.inspectedEvent = ev
        const fromLog = (ev.action === "failed" || ev.action === "conflict" || ev.action === "skipped")
            ? backend.lookupEventLogDetail(ev.profile || "", ev.path || "")
            : ""
        win.inspectedLogDetail = fromLog.length > (ev.message || "").length ? fromLog : (ev.message || "")
        eventDetailDialog.open()
    }

    function formatIso(iso) {
        if (!iso || iso.length === 0) return qsTr("Never")
        const d = new Date(iso)
        if (isNaN(d.getTime())) return iso
        void translator.language
        return d.toLocaleString(Qt.locale(), Locale.ShortFormat)
    }

    function formatBytes(bytes) {
        const n = Number(bytes) || 0
        void translator.language
        if (n < 1024) return n.toLocaleString(Qt.locale(), "f", 0) + " B"
        if (n < 1048576) return (n / 1024).toLocaleString(Qt.locale(), "f", 1) + " KiB"
        if (n < 1073741824) return (n / 1048576).toLocaleString(Qt.locale(), "f", 1) + " MiB"
        return (n / 1073741824).toLocaleString(Qt.locale(), "f", 2) + " GiB"
    }

    function loadProfileIntoEditor(idx) {
        if (idx < 0 || idx >= backend.profiles.length) return
        const p = backend.profiles[idx]
        profNameLabel.text = p.name
        profLocalField.text = p.localRoot
        profRemoteField.text = p.remoteRoot
        profModeBox.currentIndex = p.mode === "push" ? 1 : (p.mode === "pull" ? 2 : 0)
        profEnabledSwitch.checked = p.enabled
        profConfirmBigDelSwitch.checked = p.confirmBigDel
        profMaxBackupsSpin.value = p.maxBackups
        profIgnoresArea.text = p.ignoresText
    }

    function loadSettingsIntoForm() {
        nasHostField.text = backend.nasHost
        nasMountField.text = backend.nasMount
        intervalSpin.value = backend.syncIntervalMin
        notifyErrSwitch.checked = backend.notifyOnError
        notifyDoneSwitch.checked = backend.notifyOnComplete
        watchLocalSwitch.checked = backend.watchLocalChanges
        watchDebounceSpin.value = backend.watchDebounceSec
    }

    Component.onCompleted: {
        loadProfileIntoEditor(0)
        loadSettingsIntoForm()
    }

    Connections {
        target: backend
        function onProfilesChanged() {
            if (backend.profiles.length > 0) {
                if (win.selectedProfileIndex >= backend.profiles.length)
                    win.selectedProfileIndex = 0
                win.loadProfileIntoEditor(win.selectedProfileIndex)
            }
        }
        function onSettingsChanged() {
            win.loadSettingsIntoForm()
        }
        function onFolderPicked(targetField, path) {
            if (targetField === "editLocal") profLocalField.text = path
            else if (targetField === "editRemote") profRemoteField.text = path
            else if (targetField === "newLocal") newLocalField.text = path
            else if (targetField === "newRemote") newRemoteField.text = path
        }
    }

    // Keyboard shortcuts (single-key bindings disabled while typing in fields or dialogs)
    Shortcut { sequence: "1"; enabled: !win.typing; onActivated: win.tab = 0 }
    Shortcut { sequence: "2"; enabled: !win.typing; onActivated: win.tab = 1 }
    Shortcut { sequence: "3"; enabled: !win.typing; onActivated: { win.tab = 2; backend.refreshBackups() } }
    Shortcut { sequence: "4"; enabled: !win.typing; onActivated: win.tab = 3 }
    Shortcut { sequence: "S"; enabled: !win.typing && !backend.running; onActivated: backend.syncAll() }
    Shortcut { sequence: "D"; enabled: !win.typing && !backend.running; onActivated: backend.dryRunAll() }
    Shortcut { sequence: "P"; enabled: !win.typing; onActivated: backend.togglePause() }
    Shortcut { sequence: "N"; enabled: !win.typing; onActivated: newProfileDialog.open() }
    Shortcut { sequence: "R"; enabled: !win.typing; onActivated: backend.reloadAll() }
    Shortcut { sequence: "/"; enabled: !win.typing && win.tab === 0; onActivated: searchField.forceActiveFocus() }
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Escape"; enabled: searchField.activeFocus; onActivated: { searchField.text = ""; searchField.focus = false } }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            anchors.fill: parent
            spacing: 0

            // Left Navigation Rail
            Rectangle {
                Layout.preferredWidth: 224
                Layout.fillHeight: true
                color: win.panelColor

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 16
                    spacing: 12

                    // Brand + Live Status Pill
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        Label {
                            text: "UniDrive"
                            font.pixelSize: 22
                            font.bold: true
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            Rectangle {
                                Layout.preferredWidth: 9
                                Layout.preferredHeight: 9
                                radius: 5
                                color: win.stateDotColor(backend.syncState)
                            }

                            Label {
                                objectName: "statusLabel"
                                Layout.fillWidth: true
                                text: backend.running
                                    ? (backend.activePhase === "scanning"
                                        ? qsTr("Scanning…")
                                        : qsTr("Syncing %1%").arg(backend.activePercent))
                                    : win.stateLabel(backend.syncState)
                                color: win.mutedColor
                                font.pixelSize: 13
                                elide: Text.ElideRight
                            }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 1
                        color: theme.colors.selection
                    }

                    // Navigation Items
                    Repeater {
                        model: [
                            { idx: 0, key: "1", title: qsTr("Activity") },
                            { idx: 1, key: "2", title: qsTr("Profiles") },
                            { idx: 2, key: "3", title: qsTr("Backups & Issues") },
                            { idx: 3, key: "4", title: qsTr("Settings") }
                        ]
                        delegate: Rectangle {
                            required property var modelData
                            objectName: "navTab" + modelData.idx
                            Layout.fillWidth: true
                            Layout.preferredHeight: 40
                            radius: Math.min(4, theme.radius)
                            color: win.tab === modelData.idx ? theme.colors.selection : "transparent"

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                spacing: 8

                                Label {
                                    Layout.fillWidth: true
                                    text: modelData.title
                                    font.bold: win.tab === modelData.idx
                                    elide: Text.ElideRight
                                }
                                Label {
                                    text: modelData.key
                                    color: win.mutedColor
                                    font.pixelSize: 12
                                }
                            }

                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    win.tab = modelData.idx
                                    if (modelData.idx === 2) backend.refreshBackups()
                                }
                            }
                        }
                    }

                    Item { Layout.fillHeight: true }

                    // Primary Rail Controls
                    Button {
                        id: syncNowButton
                        objectName: "syncNowButton"
                        Layout.fillWidth: true
                        highlighted: true
                        enabled: !backend.running
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        text: backend.running ? qsTr("Syncing…") : qsTr("Sync Now")
                        onClicked: backend.syncAll()
                        background: Rectangle {
                            implicitHeight: 38
                            radius: theme.radius
                            color: !syncNowButton.enabled
                                ? theme.colors.selection
                                : (syncNowButton.down ? Qt.darker(theme.accent, 1.15) : theme.accent)
                        }
                        contentItem: Label {
                            text: syncNowButton.text
                            font: syncNowButton.font
                            color: syncNowButton.enabled ? theme.accentForeground : win.mutedColor
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    Button {
                        id: pauseButton
                        objectName: "pauseButton"
                        Layout.fillWidth: true
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        text: backend.paused ? qsTr("Resume Auto-Sync") : qsTr("Pause Auto-Sync")
                        onClicked: backend.togglePause()
                        background: Rectangle {
                            implicitHeight: 36
                            radius: theme.radius
                            color: pauseButton.hovered ? theme.colors.selection : "transparent"
                            border.color: theme.colors.selection
                            border.width: 1
                        }
                    }

                    Button {
                        id: webButton
                        Layout.fillWidth: true
                        flat: true
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        text: qsTr("Synology Drive Web")
                        onClicked: backend.openSynologyWeb()
                        background: Rectangle {
                            implicitHeight: 34
                            radius: theme.radius
                            color: webButton.hovered ? theme.colors.selection : "transparent"
                        }
                    }
                }
            }

            // Right Main Content Area
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // Feedback / Error Banner
                Rectangle {
                    Layout.fillWidth: true
                    visible: backend.feedbackMessage.length > 0
                    Layout.preferredHeight: visible ? feedbackRow.implicitHeight + 16 : 0
                    color: backend.feedbackIsError
                        ? Qt.rgba(win.dangerColor.r, win.dangerColor.g, win.dangerColor.b, 0.16)
                        : Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16)

                    RowLayout {
                        id: feedbackRow
                        anchors.fill: parent
                        anchors.leftMargin: 20
                        anchors.rightMargin: 12
                        spacing: 12

                        Label {
                            Layout.fillWidth: true
                            text: backend.feedbackMessage
                            color: backend.feedbackIsError ? win.dangerColor : theme.foreground
                            wrapMode: Text.Wrap
                        }

                        Button {
                            flat: true
                            text: qsTr("Dismiss")
                            Material.roundedScale: theme.radius
                            focusPolicy: Qt.NoFocus
                            onClicked: backend.clearFeedback()
                        }
                    }
                }

                StackLayout {
                    id: stack
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    currentIndex: win.tab

                    // =====================================================
                    // PAGE 0: ACTIVITY & OVERVIEW
                    // =====================================================
                    Item {
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 24
                            spacing: 16

                            // Top Bar
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 12

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4

                                    Label {
                                        text: qsTr("Activity")
                                        font.pixelSize: 24
                                        font.bold: true
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        text: qsTr("NAS %1 (%2) · Last: %3 · Next: %4")
                                            .arg(backend.nasHost)
                                            .arg(backend.nasMounted ? qsTr("Mounted") : (backend.nasReachable ? qsTr("Reachable") : qsTr("Offline")))
                                            .arg(win.formatIso(backend.lastRunAt))
                                            .arg(backend.paused ? qsTr("Paused") : win.formatIso(backend.nextRunAt))
                                        color: win.mutedColor
                                        font.pixelSize: 12
                                        elide: Text.ElideRight
                                    }
                                }

                                Button {
                                    id: dryRunButton
                                    objectName: "dryRunButton"
                                    text: qsTr("Dry Run")
                                    enabled: !backend.running
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: backend.dryRunAll()
                                    background: Rectangle {
                                        implicitWidth: 88
                                        implicitHeight: 34
                                        radius: theme.radius
                                        color: dryRunButton.hovered ? theme.colors.selection : win.panelColor
                                        border.color: theme.colors.selection
                                        border.width: 1
                                    }
                                }

                                Button {
                                    id: cancelSyncButton
                                    visible: backend.running
                                    text: qsTr("Cancel")
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: backend.cancelSync()
                                    background: Rectangle {
                                        implicitWidth: 84
                                        implicitHeight: 34
                                        radius: theme.radius
                                        color: cancelSyncButton.hovered ? theme.colors.selection : win.panelColor
                                        border.color: win.dangerColor
                                        border.width: 1
                                    }
                                }
                            }

                            // Active Sync Progress Card
                            Rectangle {
                                Layout.fillWidth: true
                                visible: backend.running
                                Layout.preferredHeight: visible ? activeCol.implicitHeight + 24 : 0
                                radius: theme.radius
                                color: win.panelColor
                                border.color: theme.accent
                                border.width: 1

                                ColumnLayout {
                                    id: activeCol
                                    anchors.fill: parent
                                    anchors.margins: 12
                                    spacing: 6

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label {
                                            Layout.fillWidth: true
                                            text: backend.activeDryRun
                                                ? qsTr("Previewing %1").arg(backend.activeProfile || "all")
                                                : (backend.activePhase === "scanning"
                                                    ? qsTr("Scanning %1 for changes…").arg(backend.activeProfile || "all")
                                                    : qsTr("Syncing %1 (%2%)").arg(backend.activeProfile || "all").arg(backend.activePercent))
                                            font.bold: true
                                        }
                                        Label {
                                            text: backend.activeRate + (backend.activeEta ? (" · " + backend.activeEta) : "")
                                            color: win.mutedColor
                                            font.pixelSize: 12
                                        }
                                    }

                                    ProgressBar {
                                        Layout.fillWidth: true
                                        from: 0
                                        to: 100
                                        value: backend.activePercent
                                        indeterminate: backend.activePhase === "scanning" && backend.activePercent === 0
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        text: backend.activeFile || backend.activePhase
                                        color: win.mutedColor
                                        font.pixelSize: 12
                                        elide: Text.ElideMiddle
                                    }
                                }
                            }

                            // Dry-Run Preview Card
                            Rectangle {
                                Layout.fillWidth: true
                                visible: backend.dryRunPreview.length > 0
                                Layout.preferredHeight: visible ? Math.min(180, dryCol.implicitHeight + 24) : 0
                                radius: theme.radius
                                color: win.panelColor
                                border.color: theme.colors.selection

                                ColumnLayout {
                                    id: dryCol
                                    anchors.fill: parent
                                    anchors.margins: 12
                                    spacing: 6

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("Dry-Run Preview (%Ln planned changes)", "", backend.dryRunPreview.length)
                                            font.bold: true
                                        }
                                        Button {
                                            flat: true
                                            text: qsTr("Clear")
                                            Material.roundedScale: theme.radius
                                            focusPolicy: Qt.NoFocus
                                            onClicked: backend.clearDryRun()
                                        }
                                    }

                                    ListView {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        clip: true
                                        model: backend.dryRunPreview
                                        delegate: RowLayout {
                                            required property var modelData
                                            width: ListView.view.width
                                            spacing: 8
                                            Label { text: win.actionSymbol(modelData.action); color: theme.accent; font.bold: true }
                                            Label { Layout.fillWidth: true; text: modelData.path; elide: Text.ElideMiddle }
                                            Label { text: modelData.profile; color: win.mutedColor; font.pixelSize: 12 }
                                        }
                                    }
                                }
                            }

                            // Per-Profile Status Cards
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 12
                                visible: backend.profiles.length > 0

                                Repeater {
                                    model: backend.profiles
                                    delegate: Rectangle {
                                        required property var modelData
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: cardCol.implicitHeight + 24
                                        radius: theme.radius
                                        color: win.panelColor
                                        border.color: theme.colors.selection

                                        ColumnLayout {
                                            id: cardCol
                                            anchors.fill: parent
                                            anchors.margins: 12
                                            spacing: 6

                                            RowLayout {
                                                Layout.fillWidth: true
                                                Rectangle {
                                                    Layout.preferredWidth: 8
                                                    Layout.preferredHeight: 8
                                                    radius: 4
                                                    color: modelData.enabled ? win.stateDotColor(modelData.state) : win.mutedColor
                                                }
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: modelData.name
                                                    font.bold: true
                                                    font.pixelSize: 15
                                                    elide: Text.ElideRight
                                                }
                                                Label {
                                                    text: modelData.mode
                                                    color: win.mutedColor
                                                    font.pixelSize: 11
                                                }
                                            }

                                            Label {
                                                Layout.fillWidth: true
                                                text: modelData.localRoot
                                                color: win.mutedColor
                                                font.pixelSize: 12
                                                elide: Text.ElideMiddle
                                            }

                                            Label {
                                                Layout.fillWidth: true
                                                text: modelData.lastSyncAt
                                                    ? qsTr("Last: %1 (%2 synced)").arg(win.formatIso(modelData.lastSyncAt)).arg(modelData.lastTransferred)
                                                    : qsTr("Not synced yet")
                                                color: win.mutedColor
                                                font.pixelSize: 12
                                                elide: Text.ElideRight
                                            }

                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 6
                                                Button {
                                                    text: qsTr("Sync")
                                                    enabled: !backend.running && modelData.enabled
                                                    Material.roundedScale: theme.radius
                                                    focusPolicy: Qt.NoFocus
                                                    onClicked: backend.syncProfile(modelData.name)
                                                }
                                                Button {
                                                    flat: true
                                                    text: qsTr("Open Folder")
                                                    Material.roundedScale: theme.radius
                                                    focusPolicy: Qt.NoFocus
                                                    onClicked: backend.openFolder(modelData.localRoot)
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            // History Filter + Search Bar
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                Repeater {
                                    model: [
                                        { id: "all", label: qsTr("All") },
                                        { id: "upload", label: qsTr("Uploads") },
                                        { id: "download", label: qsTr("Downloads") },
                                        { id: "delete", label: qsTr("Deletions") },
                                        { id: "issues", label: qsTr("Issues") }
                                    ]
                                    delegate: Button {
                                        id: filterBtn
                                        required property var modelData
                                        text: modelData.label
                                        flat: backend.historyFilter !== modelData.id
                                        highlighted: backend.historyFilter === modelData.id
                                        Material.roundedScale: theme.radius
                                        focusPolicy: Qt.NoFocus
                                        onClicked: backend.setHistoryFilter(modelData.id)
                                        background: Rectangle {
                                            implicitHeight: 32
                                            radius: theme.radius
                                            color: filterBtn.highlighted
                                                ? theme.accent
                                                : (filterBtn.hovered ? theme.colors.selection : "transparent")
                                        }
                                        contentItem: Label {
                                            text: filterBtn.text
                                            font: filterBtn.font
                                            color: filterBtn.highlighted ? theme.accentForeground : theme.foreground
                                            horizontalAlignment: Text.AlignHCenter
                                            verticalAlignment: Text.AlignVCenter
                                            leftPadding: 8
                                            rightPadding: 8
                                        }
                                    }
                                }

                                TextField {
                                    id: searchField
                                    objectName: "searchField"
                                    Layout.minimumWidth: 140
                                    Layout.preferredWidth: 190
                                    Layout.fillWidth: true
                                    placeholderText: qsTr("Filter files…")
                                    onTextChanged: backend.setHistorySearch(text)
                                }
                            }

                            // Transfer History List
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                radius: theme.radius
                                color: win.panelColor
                                border.color: theme.colors.selection

                                ListView {
                                    id: historyList
                                    objectName: "historyList"
                                    anchors.fill: parent
                                    anchors.margins: 8
                                    clip: true
                                    spacing: 2
                                    model: backend.history
                                    delegate: Rectangle {
                                        required property var modelData
                                        width: ListView.view.width
                                        height: 44
                                        radius: Math.min(4, theme.radius)
                                        color: histMouse.containsMouse ? theme.colors.selection : "transparent"

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 12
                                            anchors.rightMargin: 12
                                            spacing: 12

                                            Label {
                                                Layout.preferredWidth: 18
                                                horizontalAlignment: Text.AlignHCenter
                                                text: win.actionSymbol(modelData.action)
                                                color: (modelData.action === "failed" || modelData.action === "conflict")
                                                    ? win.dangerColor
                                                    : theme.accent
                                                font.bold: true
                                                font.pixelSize: 15
                                            }

                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                spacing: 1

                                                Label {
                                                    Layout.fillWidth: true
                                                    text: modelData.path
                                                    elide: Text.ElideMiddle
                                                }
                                                Label {
                                                    Layout.fillWidth: true
                                                    visible: Boolean(modelData.message)
                                                    text: modelData.message || ""
                                                    color: win.mutedColor
                                                    font.pixelSize: 11
                                                    elide: Text.ElideRight
                                                }
                                            }

                                            Label {
                                                text: modelData.profile
                                                color: win.mutedColor
                                                font.pixelSize: 12
                                            }

                                            Label {
                                                text: win.formatIso(modelData.ts)
                                                color: win.mutedColor
                                                font.pixelSize: 12
                                            }

                                            Label {
                                                text: "›"
                                                color: win.mutedColor
                                                font.pixelSize: 14
                                            }
                                        }

                                        MouseArea {
                                            id: histMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: win.inspectEvent(modelData)
                                        }
                                    }
                                }

                                Label {
                                    anchors.centerIn: parent
                                    visible: historyList.count === 0
                                    text: qsTr("No transfer history yet. Press S to run a sync.")
                                    color: win.mutedColor
                                }
                            }
                        }
                    }

                    // =====================================================
                    // PAGE 1: PROFILES
                    // =====================================================
                    Item {
                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: 24
                            spacing: 16

                            // Profile List Column
                            ColumnLayout {
                                Layout.minimumWidth: 200
                                Layout.preferredWidth: 220
                                Layout.maximumWidth: 220
                                Layout.fillWidth: false
                                Layout.fillHeight: true
                                spacing: 10

                                RowLayout {
                                    Layout.fillWidth: true
                                    Label {
                                        Layout.fillWidth: true
                                        text: qsTr("Profiles")
                                        font.pixelSize: 22
                                        font.bold: true
                                    }
                                    Button {
                                        text: qsTr("New")
                                        Material.roundedScale: theme.radius
                                        focusPolicy: Qt.NoFocus
                                        onClicked: newProfileDialog.open()
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    radius: theme.radius
                                    color: win.panelColor
                                    border.color: theme.colors.selection

                                    ListView {
                                        id: profileListView
                                        anchors.fill: parent
                                        anchors.margins: 6
                                        clip: true
                                        spacing: 4
                                        model: backend.profiles
                                        delegate: Rectangle {
                                            required property int index
                                            required property var modelData
                                            width: ListView.view.width
                                            height: 48
                                            radius: Math.min(4, theme.radius)
                                            color: win.selectedProfileIndex === index ? theme.colors.selection : "transparent"

                                            ColumnLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 10
                                                anchors.rightMargin: 10
                                                spacing: 2
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: modelData.name
                                                    font.bold: true
                                                    elide: Text.ElideRight
                                                }
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: modelData.enabled ? modelData.mode : qsTr("Disabled")
                                                    color: win.mutedColor
                                                    font.pixelSize: 11
                                                }
                                            }

                                            MouseArea {
                                                anchors.fill: parent
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: {
                                                    win.selectedProfileIndex = index
                                                    win.loadProfileIntoEditor(index)
                                                }
                                            }
                                        }
                                    }

                                    Label {
                                        anchors.centerIn: parent
                                        visible: backend.profiles.length === 0
                                        text: qsTr("Press N to add a profile")
                                        color: win.mutedColor
                                    }
                                }
                            }

                            // Profile Detail Editor
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                radius: theme.radius
                                color: win.panelColor
                                border.color: theme.colors.selection

                                ScrollView {
                                    id: profileScroll
                                    anchors.fill: parent
                                    anchors.margins: 16
                                    contentWidth: availableWidth
                                    clip: true
                                    visible: backend.profiles.length > 0

                                    ColumnLayout {
                                        width: profileScroll.availableWidth
                                        spacing: 12

                                        RowLayout {
                                            Layout.fillWidth: true
                                            Label {
                                                id: profNameLabel
                                                Layout.fillWidth: true
                                                font.pixelSize: 20
                                                font.bold: true
                                            }
                                            Switch {
                                                id: profEnabledSwitch
                                                text: qsTr("Enabled")
                                            }
                                        }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 8
                                            TextField {
                                                id: profLocalField
                                                Layout.fillWidth: true
                                                placeholderText: qsTr("Local folder")
                                            }
                                            Button {
                                                text: qsTr("Browse")
                                                Material.roundedScale: theme.radius
                                                focusPolicy: Qt.NoFocus
                                                onClicked: backend.pickFolder("editLocal", profLocalField.text)
                                            }
                                        }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 8
                                            TextField {
                                                id: profRemoteField
                                                Layout.fillWidth: true
                                                placeholderText: qsTr("NAS folder")
                                            }
                                            Button {
                                                text: qsTr("Browse")
                                                Material.roundedScale: theme.radius
                                                focusPolicy: Qt.NoFocus
                                                onClicked: backend.pickFolder("editRemote", profRemoteField.text)
                                            }
                                        }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 16

                                            Label { text: qsTr("Sync mode") }
                                            ComboBox {
                                                id: profModeBox
                                                model: [qsTr("Two-Way"), qsTr("Push (Local → NAS)"), qsTr("Pull (NAS → Local)")]
                                            }

                                            Item { Layout.fillWidth: true }

                                            Label { text: qsTr("Max backups") }
                                            SpinBox {
                                                id: profMaxBackupsSpin
                                                from: 1
                                                to: 20
                                                value: 3
                                            }
                                        }

                                        Switch {
                                            id: profConfirmBigDelSwitch
                                            text: qsTr("Protect against mass deletions (confirmbigdel)")
                                            checked: true
                                        }

                                        Label {
                                            text: qsTr("Ignore patterns (one Unison ignore expression per line)")
                                            color: win.mutedColor
                                            font.pixelSize: 12
                                        }

                                        ScrollView {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 160
                                            TextArea {
                                                id: profIgnoresArea
                                                wrapMode: TextEdit.NoWrap
                                            }
                                        }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 10

                                            Button {
                                                id: saveProfileBtn
                                                highlighted: true
                                                Material.roundedScale: theme.radius
                                                focusPolicy: Qt.NoFocus
                                                text: qsTr("Save Profile")
                                                onClicked: {
                                                    const modeVal = profModeBox.currentIndex === 1 ? "push" : (profModeBox.currentIndex === 2 ? "pull" : "two-way")
                                                    backend.saveProfile(profNameLabel.text,
                                                                        profLocalField.text,
                                                                        profRemoteField.text,
                                                                        modeVal,
                                                                        profIgnoresArea.text,
                                                                        profConfirmBigDelSwitch.checked,
                                                                        profMaxBackupsSpin.value,
                                                                        profEnabledSwitch.checked)
                                                }
                                                background: Rectangle {
                                                    implicitHeight: 36
                                                    radius: theme.radius
                                                    color: saveProfileBtn.down ? Qt.darker(theme.accent, 1.15) : theme.accent
                                                }
                                                contentItem: Label {
                                                    text: saveProfileBtn.text
                                                    font: saveProfileBtn.font
                                                    color: theme.accentForeground
                                                    horizontalAlignment: Text.AlignHCenter
                                                    verticalAlignment: Text.AlignVCenter
                                                    leftPadding: 14
                                                    rightPadding: 14
                                                }
                                            }

                                            Button {
                                                text: qsTr("Sync This Profile")
                                                enabled: !backend.running
                                                Material.roundedScale: theme.radius
                                                focusPolicy: Qt.NoFocus
                                                onClicked: backend.syncProfile(profNameLabel.text)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // =====================================================
                    // PAGE 2: BACKUPS & CONFLICTS
                    // =====================================================
                    Item {
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 24
                            spacing: 16

                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Backups & Issues")
                                    font.pixelSize: 24
                                    font.bold: true
                                }
                                Button {
                                    text: qsTr("Refresh")
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    onClicked: backend.refreshBackups()
                                }
                            }

                            // Recent Conflicts / Skips / Failures
                            Rectangle {
                                Layout.fillWidth: true
                                visible: backend.conflicts.length > 0
                                Layout.preferredHeight: visible ? Math.min(180, conflictCol.implicitHeight + 24) : 0
                                radius: theme.radius
                                color: win.panelColor
                                border.color: win.dangerColor

                                ColumnLayout {
                                    id: conflictCol
                                    anchors.fill: parent
                                    anchors.margins: 12
                                    spacing: 6

                                    Label {
                                        text: qsTr("Recent Conflicts & Errors (%Ln)", "", backend.conflicts.length)
                                        color: win.dangerColor
                                        font.bold: true
                                    }

                                    ListView {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        clip: true
                                        model: backend.conflicts
                                        delegate: Rectangle {
                                            required property var modelData
                                            width: ListView.view.width
                                            height: 36
                                            radius: Math.min(4, theme.radius)
                                            color: confMouse.containsMouse ? theme.colors.selection : "transparent"

                                            MouseArea {
                                                id: confMouse
                                                anchors.fill: parent
                                                hoverEnabled: true
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: win.inspectEvent(modelData)
                                            }

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 8
                                                anchors.rightMargin: 8
                                                spacing: 10
                                                Label { text: "!"; color: win.dangerColor; font.bold: true }
                                                Label { Layout.fillWidth: true; text: modelData.path + (modelData.message ? (" — " + modelData.message) : ""); elide: Text.ElideRight }
                                                Button {
                                                    flat: true
                                                    text: qsTr("Details")
                                                    Material.roundedScale: theme.radius
                                                    focusPolicy: Qt.NoFocus
                                                    onClicked: win.inspectEvent(modelData)
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            Label {
                                text: qsTr("Central Backups (~/.unison/backup)")
                                color: win.mutedColor
                                font.pixelSize: 13
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                radius: theme.radius
                                color: win.panelColor
                                border.color: theme.colors.selection

                                ListView {
                                    id: backupsList
                                    anchors.fill: parent
                                    anchors.margins: 8
                                    clip: true
                                    spacing: 4
                                    model: backend.backups
                                    delegate: Rectangle {
                                        required property var modelData
                                        width: ListView.view.width
                                        height: 52
                                        radius: Math.min(4, theme.radius)
                                        color: bakMouse.containsMouse ? theme.colors.selection : "transparent"

                                        MouseArea {
                                            id: bakMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 12
                                            anchors.rightMargin: 12
                                            spacing: 12

                                            ColumnLayout {
                                                Layout.fillWidth: true
                                                spacing: 2
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: modelData.relativePath
                                                    font.bold: true
                                                    elide: Text.ElideMiddle
                                                }
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: qsTr("%1 · %2 · %3 · %4")
                                                        .arg(modelData.profileName)
                                                        .arg(modelData.versionLabel)
                                                        .arg(win.formatBytes(modelData.sizeBytes))
                                                        .arg(win.formatIso(modelData.modifiedAt))
                                                    color: win.mutedColor
                                                    font.pixelSize: 12
                                                    elide: Text.ElideRight
                                                }
                                            }

                                            Button {
                                                flat: true
                                                text: qsTr("Open")
                                                Material.roundedScale: theme.radius
                                                focusPolicy: Qt.NoFocus
                                                onClicked: backend.openFolder(modelData.backupPath)
                                            }

                                            Button {
                                                text: qsTr("Restore")
                                                Material.roundedScale: theme.radius
                                                focusPolicy: Qt.NoFocus
                                                onClicked: {
                                                    win.pendingRestorePath = modelData.backupPath
                                                    win.pendingRestoreLabel = modelData.relativePath
                                                    restoreDialog.open()
                                                }
                                            }
                                        }
                                    }
                                }

                                Label {
                                    anchors.centerIn: parent
                                    visible: backupsList.count === 0
                                    text: qsTr("No overwritten or deleted backups stored yet.")
                                    color: win.mutedColor
                                }
                            }
                        }
                    }

                    // =====================================================
                    // PAGE 3: SETTINGS
                    // =====================================================
                    Item {
                        ScrollView {
                            id: settingsScroll
                            anchors.fill: parent
                            anchors.margins: 24
                            contentWidth: availableWidth
                            clip: true

                            ColumnLayout {
                                width: Math.min(settingsScroll.availableWidth, 640)
                                spacing: 16

                                Label {
                                    text: qsTr("Settings")
                                    font.pixelSize: 24
                                    font.bold: true
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: schedCol.implicitHeight + 24
                                    radius: theme.radius
                                    color: win.panelColor
                                    border.color: theme.colors.selection

                                    ColumnLayout {
                                        id: schedCol
                                        anchors.fill: parent
                                        anchors.margins: 14
                                        spacing: 10

                                        Label { text: qsTr("Schedule & Watching"); font.bold: true }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            Label { Layout.fillWidth: true; text: qsTr("Automatic 2-way sweep interval (minutes)") }
                                            SpinBox {
                                                id: intervalSpin
                                                from: 1
                                                to: 1440
                                                value: 15
                                            }
                                        }

                                        Switch {
                                            id: watchLocalSwitch
                                            text: qsTr("Trigger sync on local folder changes (debounced)")
                                        }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            visible: watchLocalSwitch.checked
                                            Label { Layout.fillWidth: true; text: qsTr("Local change debounce (seconds)") }
                                            SpinBox {
                                                id: watchDebounceSpin
                                                from: 5
                                                to: 300
                                                value: 15
                                            }
                                        }

                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("Note: NFSv3 does not forward remote NAS change events, so the periodic timer remains active to catch edits from other devices.")
                                            color: win.mutedColor
                                            font.pixelSize: 12
                                            wrapMode: Text.Wrap
                                        }
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: nasCol.implicitHeight + 24
                                    radius: theme.radius
                                    color: win.panelColor
                                    border.color: theme.colors.selection

                                    ColumnLayout {
                                        id: nasCol
                                        anchors.fill: parent
                                        anchors.margins: 14
                                        spacing: 10

                                        Label { text: qsTr("NAS & Safety Guards"); font.bold: true }

                                        TextField {
                                            id: nasHostField
                                            Layout.fillWidth: true
                                            placeholderText: qsTr("Synology NAS IP or hostname")
                                        }

                                        TextField {
                                            id: nasMountField
                                            Layout.fillWidth: true
                                            placeholderText: qsTr("NFS mount point")
                                        }
                                    }
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: notifCol.implicitHeight + 24
                                    radius: theme.radius
                                    color: win.panelColor
                                    border.color: theme.colors.selection

                                    ColumnLayout {
                                        id: notifCol
                                        anchors.fill: parent
                                        anchors.margins: 14
                                        spacing: 8

                                        Label { text: qsTr("Desktop Notifications"); font.bold: true }

                                        Switch {
                                            id: notifyErrSwitch
                                            text: qsTr("Notify on sync errors and conflicts")
                                        }

                                        Switch {
                                            id: notifyDoneSwitch
                                            text: qsTr("Notify when file transfers complete")
                                        }
                                    }
                                }

                                Button {
                                    id: saveSettingsBtn
                                    highlighted: true
                                    Material.roundedScale: theme.radius
                                    focusPolicy: Qt.NoFocus
                                    text: qsTr("Save Settings")
                                    onClicked: backend.saveSettings(nasHostField.text,
                                                                    nasMountField.text,
                                                                    intervalSpin.value,
                                                                    notifyErrSwitch.checked,
                                                                    notifyDoneSwitch.checked,
                                                                    watchLocalSwitch.checked,
                                                                    watchDebounceSpin.value)
                                    background: Rectangle {
                                        implicitHeight: 38
                                        radius: theme.radius
                                        color: saveSettingsBtn.down ? Qt.darker(theme.accent, 1.15) : theme.accent
                                    }
                                    contentItem: Label {
                                        text: saveSettingsBtn.text
                                        font: saveSettingsBtn.font
                                        color: theme.accentForeground
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                        leftPadding: 16
                                        rightPadding: 16
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // New Profile Dialog
    Dialog {
        id: newProfileDialog
        objectName: "newProfileDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("New Sync Profile")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: {
            newNameField.text = ""
            newLocalField.text = ""
            newRemoteField.text = backend.nasMount + "/"
            newNameField.forceActiveFocus()
        }
        onAccepted: {
            backend.saveProfile(newNameField.text, newLocalField.text, newRemoteField.text,
                                "two-way", "", true, 3, true)
        }

        ColumnLayout {
            implicitWidth: 420
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            TextField {
                id: newNameField
                Layout.fillWidth: true
                placeholderText: qsTr("Profile name (e.g. photos)")
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                TextField {
                    id: newLocalField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Local folder")
                }
                Button {
                    text: qsTr("Browse")
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    onClicked: backend.pickFolder("newLocal", newLocalField.text)
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                TextField {
                    id: newRemoteField
                    Layout.fillWidth: true
                    placeholderText: qsTr("NAS folder")
                }
                Button {
                    text: qsTr("Browse")
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    onClicked: backend.pickFolder("newRemote", newRemoteField.text)
                }
            }
        }
    }

    // Event / Issue Detail Inspector Dialog
    Dialog {
        id: eventDetailDialog
        objectName: "eventDetailDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: win.inspectedEvent
            ? qsTr("%1 · %2").arg(win.actionLabel(win.inspectedEvent.action)).arg(win.inspectedEvent.profile || "")
            : qsTr("Event Details")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        standardButtons: Dialog.Close

        readonly property bool isIssue: win.inspectedEvent !== null
            && (win.inspectedEvent.action === "failed"
                || win.inspectedEvent.action === "conflict"
                || win.inspectedEvent.action === "skipped")
        readonly property string suggestedFolder: win.inspectedEvent ? win.suggestIgnoreFolder(win.inspectedEvent.path || "") : ""
        readonly property string hintText: win.diagnosisHint(win.inspectedLogDetail)

        ColumnLayout {
            implicitWidth: 560
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                text: win.inspectedEvent ? (win.inspectedEvent.path || "") : ""
                font.bold: true
                font.pixelSize: 15
                wrapMode: Text.WrapAnywhere
            }

            Label {
                Layout.fillWidth: true
                text: win.inspectedEvent ? win.formatIso(win.inspectedEvent.ts) : ""
                color: win.mutedColor
                font.pixelSize: 12
            }

            Rectangle {
                Layout.fillWidth: true
                visible: win.inspectedLogDetail.length > 0
                Layout.preferredHeight: visible ? Math.min(180, detailText.implicitHeight + 20) : 0
                radius: Math.min(4, theme.radius)
                color: win.panelColor
                border.color: eventDetailDialog.isIssue ? win.dangerColor : theme.colors.selection

                ScrollView {
                    anchors.fill: parent
                    anchors.margins: 8
                    clip: true

                    TextArea {
                        id: detailText
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.Wrap
                        background: null
                        text: win.inspectedLogDetail
                        color: eventDetailDialog.isIssue ? win.dangerColor : theme.foreground
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                visible: eventDetailDialog.hintText.length > 0
                Layout.preferredHeight: visible ? hintLabel.implicitHeight + 16 : 0
                radius: Math.min(4, theme.radius)
                color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.12)

                Label {
                    id: hintLabel
                    anchors.fill: parent
                    anchors.margins: 8
                    text: eventDetailDialog.hintText
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                }
            }

            Flow {
                Layout.fillWidth: true
                spacing: 8

                Button {
                    id: ignoreFolderBtn
                    visible: eventDetailDialog.isIssue && eventDetailDialog.suggestedFolder.length > 0
                    highlighted: true
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    text: qsTr("Ignore Folder (%1)").arg(eventDetailDialog.suggestedFolder)
                    onClicked: {
                        if (win.inspectedEvent) {
                            backend.addProfileIgnore(win.inspectedEvent.profile, "Path " + eventDetailDialog.suggestedFolder)
                            eventDetailDialog.close()
                        }
                    }
                    background: Rectangle {
                        implicitHeight: 34
                        radius: theme.radius
                        color: ignoreFolderBtn.down ? Qt.darker(theme.accent, 1.15) : theme.accent
                    }
                    contentItem: Label {
                        text: ignoreFolderBtn.text
                        font: ignoreFolderBtn.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        leftPadding: 10
                        rightPadding: 10
                    }
                }

                Button {
                    visible: eventDetailDialog.isIssue && win.inspectedEvent && (win.inspectedEvent.path || "").length > 0
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    text: qsTr("Ignore This File")
                    onClicked: {
                        if (win.inspectedEvent) {
                            backend.addProfileIgnore(win.inspectedEvent.profile, "Path " + win.inspectedEvent.path)
                            eventDetailDialog.close()
                        }
                    }
                }

                Button {
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    text: qsTr("Open Folder")
                    onClicked: {
                        if (win.inspectedEvent)
                            backend.openEventFolder(win.inspectedEvent.profile, win.inspectedEvent.path)
                    }
                }

                Button {
                    flat: true
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    text: qsTr("Open Unison Log")
                    onClicked: {
                        if (win.inspectedEvent)
                            backend.openProfileLog(win.inspectedEvent.profile)
                    }
                }
            }
        }
    }

    // Restore Confirmation Dialog (Escape / Cancel loses nothing)
    Dialog {
        id: restoreDialog
        objectName: "restoreDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Restore Backup")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: backend.restoreBackup(win.pendingRestorePath)

        ColumnLayout {
            implicitWidth: 380
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Restore %1 from backup? Any existing file at the destination will be saved as a .pre-restore copy first.")
                    .arg(win.pendingRestoreLabel)
            }
        }
    }

    // Shortcuts Overlay (?)
    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "1–4", action: qsTr("Switch views") },
                    { keys: "S", action: qsTr("Sync all profiles now") },
                    { keys: "D", action: qsTr("Run dry-run preview") },
                    { keys: "P", action: qsTr("Pause or resume automatic sync") },
                    { keys: "N", action: qsTr("Create a new sync profile") },
                    { keys: "/", action: qsTr("Filter transfer history") },
                    { keys: "R", action: qsTr("Reload status and backups") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 64
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
