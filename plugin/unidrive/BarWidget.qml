import QtQuick
import QtQuick.Layouts
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "Model.js" as Model

BarWidget {
  id: root
  moduleName: "unidrive.status"
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  property bool popupOpen: false
  property string syncStateOverride: ""
  property var statusData: Model.defaultStatus()
  property real openedAtMs: Date.now()

  readonly property string homeDir: Quickshell.env("HOME") || ""
  readonly property string statusPath: homeDir + "/.local/state/nas-sync/status.json"
  readonly property string unidriveBin: homeDir + "/.local/bin/unidrive"
  readonly property string syncState: syncStateOverride !== "" ? syncStateOverride : (statusData.state || "idle")
  readonly property bool isSyncing: syncState === "syncing"
  readonly property bool isOffline: syncState === "offline"
  readonly property bool isPaused: syncState === "paused" || Boolean(statusData.paused)
  readonly property bool isUrgent: syncState === "error" || syncState === "warning"

  readonly property string stateGlyph: {
    if (isSyncing) return "󰑐"
    if (syncState === "error" || syncState === "warning") return "󰀦"
    if (isPaused) return "󰏤"
    if (isOffline) return "\u{F0164}"
    return "\u{F0160}"
  }

  readonly property string headerStatusText: {
    if (isSyncing) {
      var prof = statusData.active && statusData.active.profile ? (" · " + statusData.active.profile) : ""
      return strings.t("state.syncing") + prof
    }
    if (syncState === "error") return strings.t("state.error")
    if (syncState === "warning") return strings.t("state.warning")
    if (isPaused) return strings.t("state.paused")
    if (isOffline) return strings.t("state.offline")
    return strings.t("state.idle")
  }

  readonly property string nasLineText: {
    var host = statusData.nas ? statusData.nas.host : "nas.local"
    if (statusData.nas && statusData.nas.mounted) return strings.t("nas.mounted").arg(host)
    if (statusData.nas && statusData.nas.reachable) return strings.t("nas.reachable").arg(host)
    return strings.t("nas.offline").arg(host)
  }

  readonly property string safeTooltip: {
    if (isSyncing) {
      var p = Model.sanitizeMarkup((statusData.active && statusData.active.profile) || "all")
      var pct = Commons.I18n.formatNumber((statusData.active && statusData.active.percent) || 0, 0)
      return strings.t("tooltip.syncing").arg(p).arg(pct)
    }
    if (syncState === "error") return strings.t("tooltip.error").arg(Model.sanitizeMarkup(statusData.lastError || "sync failed"))
    if (syncState === "warning") return strings.t("tooltip.warning").arg(Model.sanitizeMarkup(statusData.lastError || "check activity"))
    if (isPaused) return strings.t("tooltip.paused")
    if (isOffline) return strings.t("tooltip.offline")
    return strings.t("tooltip.idle")
  }

  function close() {
    popupOpen = false
  }

  function spawnArgv(argv) {
    if (!argv || argv.length === 0) return
    actionRunner.command = argv
    actionRunner.running = true
  }

  function syncNow(profileName) {
    var target = profileName && profileName.length > 0 ? profileName : "all"
    spawnArgv([unidriveBin, "sync", target])
  }

  function togglePause() {
    spawnArgv([unidriveBin, isPaused ? "resume" : "pause"])
  }

  function openApp() {
    popupOpen = false
    spawnArgv([unidriveBin, "open"])
  }

  function openWeb() {
    popupOpen = false
    var host = (statusData.nas && statusData.nas.host) ? statusData.nas.host : "nas.local"
    spawnArgv(["omarchy-launch-webapp", "http://" + host + ":5000/?launchApp=SYNO.SDS.Drive.Application"])
  }

  function openFolder(path) {
    if (!path || path.length === 0) return
    popupOpen = false
    spawnArgv(["xdg-open", path])
  }

  onPopupOpenChanged: {
    if (popupOpen) {
      openedAtMs = Date.now()
      statusFile.reload()
    }
  }

  Commons.Translations {
    id: strings
    directory: Qt.resolvedUrl("i18n")
  }

  FileView {
    id: statusFile
    path: root.statusPath
    blockLoading: false
    watchChanges: true
    printErrors: false
    onLoaded: root.statusData = Model.parseStatus(text())
    onLoadFailed: root.statusData = Model.defaultStatus()
    onFileChanged: reload()
  }

  Process {
    id: actionRunner
    running: false
  }

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: root.stateGlyph
    active: root.isUrgent
    dimmed: root.isOffline || root.isPaused
    tooltipText: root.safeTooltip
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.RightButton) {
        root.syncNow("all")
      } else {
        root.popupOpen = !root.popupOpen
      }
    }

    NumberAnimation on textRotation {
      from: 0
      to: 360
      duration: Style.duration(1200)
      loops: Animation.Infinite
      running: root.isSyncing && Style.duration(1200) > 0
      onRunningChanged: if (!running) button.textRotation = 0
    }
  }

  PopupCard {
    id: popup
    anchorItem: root
    bar: root.bar
    owner: root
    open: root.popupOpen
    contentWidth: popup.fittedContentWidth(Style.space(340))
    contentHeight: popup.fittedContentHeight(contentColumn.implicitHeight, Style.space(480))

    Column {
      id: contentColumn
      width: parent.width
      spacing: Style.space(10)

      RowLayout {
        width: parent.width
        spacing: Style.space(8)

        Text {
          textFormat: Text.PlainText
          text: root.stateGlyph
          color: root.isUrgent ? Commons.Color.urgent : (root.isSyncing ? Commons.Color.accent : Commons.Color.popups.text)
          font.family: Style.font.family
          font.pixelSize: Style.font.title
        }

        Column {
          Layout.fillWidth: true
          spacing: Style.space(2)

          Text {
            width: parent.width
            textFormat: Text.PlainText
            text: root.headerStatusText
            color: root.isUrgent ? Commons.Color.urgent : Commons.Color.popups.text
            font.family: Style.font.family
            font.pixelSize: Style.font.subtitle
            font.bold: true
            elide: Text.ElideRight
          }

          Text {
            width: parent.width
            textFormat: Text.PlainText
            text: root.nasLineText
            color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.72)
            font.family: Style.font.family
            font.pixelSize: Style.font.bodySmall
            elide: Text.ElideRight
          }
        }

        PanelActionButton {
          iconText: root.isPaused ? "󰐊" : "󰏤"
          tooltipText: root.isPaused ? strings.t("action.resume") : strings.t("action.pause")
          foreground: Commons.Color.popups.text
          onClicked: root.togglePause()
        }

        PanelActionButton {
          iconText: "󰑐"
          tooltipText: strings.t("action.syncNow")
          foreground: Commons.Color.popups.text
          enabled: !root.isSyncing
          onClicked: root.syncNow("all")
        }
      }

      RowLayout {
        width: parent.width
        spacing: Style.space(12)

        Text {
          Layout.fillWidth: true
          textFormat: Text.PlainText
          text: strings.t("meta.lastSync").arg(Model.formatRelative(root.statusData.lastRunAt, root.openedAtMs, strings.t, strings.tn, Commons.I18n.formatNumber))
          color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.65)
          font.family: Style.font.family
          font.pixelSize: Style.font.bodySmall
          elide: Text.ElideRight
        }

        Text {
          textFormat: Text.PlainText
          visible: Boolean(root.statusData.nextRunAt) && !root.isPaused
          text: strings.t("meta.nextSync").arg(Model.formatRelative(root.statusData.nextRunAt, root.openedAtMs, strings.t, strings.tn, Commons.I18n.formatNumber))
          color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.65)
          font.family: Style.font.family
          font.pixelSize: Style.font.bodySmall
        }
      }

      Column {
        width: parent.width
        spacing: Style.space(4)
        visible: root.isSyncing

        Rectangle {
          width: parent.width
          height: Style.space(4)
          radius: Style.space(2)
          color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.14)

          Rectangle {
            width: Math.max(Style.space(8), parent.width * ((root.statusData.active ? root.statusData.active.percent : 0) / 100))
            height: parent.height
            radius: parent.radius
            color: Commons.Color.accent
            Behavior on width { NumberAnimation { duration: Style.duration(160); easing.type: Easing.OutCubic } }
          }
        }

        RowLayout {
          width: parent.width
          spacing: Style.space(6)

          Text {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            text: (root.statusData.active && root.statusData.active.currentFile) || ""
            color: Commons.Color.popups.text
            font.family: Style.font.family
            font.pixelSize: Style.font.bodySmall
            elide: Text.ElideMiddle
          }

          Text {
            textFormat: Text.PlainText
            text: (root.statusData.active && root.statusData.active.rateText) || ""
            color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.7)
            font.family: Style.font.family
            font.pixelSize: Style.font.bodySmall
          }
        }
      }

      Rectangle {
        width: parent.width
        visible: root.isUrgent && Boolean(root.statusData.lastError)
        implicitHeight: errText.implicitHeight + Style.space(10)
        radius: Style.cornerRadius
        color: Qt.rgba(Commons.Color.urgent.r, Commons.Color.urgent.g, Commons.Color.urgent.b, 0.14)

        Text {
          id: errText
          anchors.fill: parent
          anchors.margins: Style.space(6)
          textFormat: Text.PlainText
          text: root.statusData.lastError || ""
          color: Commons.Color.urgent
          font.family: Style.font.family
          font.pixelSize: Style.font.bodySmall
          wrapMode: Text.Wrap
        }
      }

      PanelSeparator {
        width: parent.width
        foreground: Commons.Color.popups.text
      }

      RowLayout {
        width: parent.width
        spacing: Style.space(6)
        visible: root.statusData.profiles && root.statusData.profiles.length > 0

        Repeater {
          model: root.statusData.profiles || []
          delegate: Rectangle {
            required property var modelData
            Layout.fillWidth: true
            implicitHeight: Style.space(28)
            radius: Style.cornerRadius
            color: profMouse.containsMouse ? Style.hoverFill : Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.06)

            RowLayout {
              anchors.fill: parent
              anchors.leftMargin: Style.space(8)
              anchors.rightMargin: Style.space(8)
              spacing: Style.space(6)

              Text {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                text: modelData.name
                color: Commons.Color.popups.text
                font.family: Style.font.family
                font.pixelSize: Style.font.bodySmall
                font.bold: true
                elide: Text.ElideRight
              }

              Text {
                textFormat: Text.PlainText
                text: modelData.state === "syncing" ? "󰑐" : (modelData.state === "error" || modelData.state === "warning" ? "!" : "✓")
                color: modelData.state === "error" || modelData.state === "warning" ? Commons.Color.urgent : Commons.Color.accent
                font.family: Style.font.family
                font.pixelSize: Style.font.bodySmall
              }
            }

            MouseArea {
              id: profMouse
              anchors.fill: parent
              hoverEnabled: true
              cursorShape: Qt.PointingHandCursor
              onClicked: root.syncNow(modelData.name)
            }
          }
        }
      }

      Text {
        width: parent.width
        textFormat: Text.PlainText
        text: strings.t("section.recent")
        color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.65)
        font.family: Style.font.family
        font.pixelSize: Style.font.bodySmall
        font.bold: true
      }

      Text {
        width: parent.width
        visible: !root.statusData.recentEvents || root.statusData.recentEvents.length === 0
        textFormat: Text.PlainText
        text: strings.t("empty.recent")
        color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.55)
        font.family: Style.font.family
        font.pixelSize: Style.font.bodySmall
      }

      Flickable {
        width: parent.width
        height: Math.min(Style.space(185), feedColumn.implicitHeight)
        contentHeight: feedColumn.implicitHeight
        clip: true
        visible: root.statusData.recentEvents && root.statusData.recentEvents.length > 0
        boundsBehavior: Flickable.StopAtBounds

        Column {
          id: feedColumn
          width: parent.width
          spacing: Style.space(2)

          Repeater {
            model: root.statusData.recentEvents || []
            delegate: Rectangle {
              required property var modelData
              width: feedColumn.width
              implicitHeight: Style.space(34)
              radius: Style.cornerRadius
              color: rowMouse.containsMouse ? Style.hoverFill : "transparent"

              RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Style.space(6)
                anchors.rightMargin: Style.space(6)
                spacing: Style.space(8)

                Text {
                  textFormat: Text.PlainText
                  text: Model.actionGlyph(modelData.action)
                  color: (modelData.action === "failed" || modelData.action === "conflict")
                    ? Commons.Color.urgent
                    : Commons.Color.accent
                  font.family: Style.font.family
                  font.pixelSize: Style.font.body
                  font.bold: true
                }

                Column {
                  Layout.fillWidth: true
                  spacing: 0

                  Text {
                    width: parent.width
                    textFormat: Text.PlainText
                    text: Model.fileName(modelData.path)
                    color: Commons.Color.popups.text
                    font.family: Style.font.family
                    font.pixelSize: Style.font.bodySmall
                    elide: Text.ElideRight
                  }

                  Text {
                    width: parent.width
                    textFormat: Text.PlainText
                    text: modelData.profile + (Model.folderLabel(modelData.path) ? (" · " + Model.folderLabel(modelData.path)) : "")
                    color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.55)
                    font.family: Style.font.family
                    font.pixelSize: Style.font.caption
                    elide: Text.ElideMiddle
                  }
                }

                Text {
                  textFormat: Text.PlainText
                  text: Model.formatRelative(modelData.ts, root.openedAtMs, strings.t, strings.tn, Commons.I18n.formatNumber)
                  color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.55)
                  font.family: Style.font.family
                  font.pixelSize: Style.font.caption
                }
              }

              MouseArea {
                id: rowMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                  var dir = Model.targetFolder(root.statusData.profiles || [], modelData.profile, modelData.path)
                  if (dir) root.openFolder(dir)
                }
              }
            }
          }
        }
      }

      PanelSeparator {
        width: parent.width
        foreground: Commons.Color.popups.text
      }

      Column {
        width: parent.width
        spacing: Style.space(2)

        PopupMenuRow {
          text: strings.t("action.openApp")
          onTriggered: root.openApp()
        }
        PopupMenuRow {
          text: strings.t("action.openWeb")
          onTriggered: root.openWeb()
        }
        PopupMenuRow {
          text: strings.t("action.openFolder")
          onTriggered: root.openFolder(Model.primaryFolder(root.statusData.profiles || [], root.homeDir))
        }
      }
    }
  }
}
