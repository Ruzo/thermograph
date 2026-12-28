import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1120
    height: 812
    minimumWidth: 820
    minimumHeight: 620
    visible: true
    title: "Thermograph"
    color: theme.background
    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rtl: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool narrow: width < 1024
    readonly property bool wide: width >= 1840
    readonly property color fg: theme.foreground
    readonly property color sub: Qt.tint(theme.background,Qt.alpha(fg,0.65))
    readonly property color line: Qt.alpha(fg,0.12)
    readonly property color panel: theme.colors.dark_background || Qt.tint(color,Qt.alpha(fg,0.03))
    readonly property color accent: theme.accent
    readonly property color cool: theme.colors.cyan
    readonly property color warm: theme.colors.magenta
    readonly property color disk: theme.colors.blue
    // Every read of backend.snapshot converts a whole day of samples, so read it once.
    readonly property var snapshot: backend.snapshot
    readonly property var latest: snapshot.latest || ({})
    readonly property var rows: snapshot.rows || []
    readonly property bool ready: !!latest.time
    readonly property var metrics: [
        ["fan", qsTr("Fan speed"), "fan", accent, qsTr("Heat")],
        ["cpuTemp", qsTr("CPU temperature"), "chip", warm, ""],
        ["gpu1", qsTr("GPU 1"), "gpu", warm, ""],
        ["gpu2", qsTr("GPU 2"), "gpu", warm, ""],
        ["pcieTemp", qsTr("PCIe switch"), "switch", warm, ""],
        ["cpu", qsTr("CPU usage"), "pulse", cool, qsTr("Load")],
        ["memory", qsTr("Memory"), "ram", cool, ""],
        ["swap", qsTr("Swap"), "swap", cool, ""],
        ["free", qsTr("Free space"), "drive", disk, qsTr("Disk")],
        ["rate", qsTr("Free space change"), "rate", disk, ""],
        ["leftovers", qsTr("Leftovers"), "process", accent, qsTr("Processes")]
    ]
    property int choice: 0
    property int period: 1
    property int filterIndex: 0
    property double pinned: 0
    readonly property var selected: metrics[choice]
    readonly property string metric: selected[0]
    readonly property color ink: selected[3]
    // One value, so that the graphs follow a new sample once and not once for each part.
    readonly property var view: {
        const all = snapshot.samples || []
        const end = snapshot.latest?.time || 0
        const begin = Math.min(end-60,Math.max(end-[900,3600,10800,21600,86400][period],all[0]?.time || 0))
        const first = all.findIndex(s => s.time >= begin)
        return { begin: begin, end: end, samples: first < 0 ? [] : all.slice(first) }
    }
    readonly property double endTime: view.end
    readonly property double beginTime: view.begin
    readonly property var visibleSamples: view.samples
    readonly property string coverage: {
        if (!chart.summary.count) return ""
        const seconds = Math.min(chart.summary.seconds, (chart.summary.count-1)*10)
        return qsTr("%1 recorded").arg(seconds >= 60 ? age(seconds) : qsTr("%1 sec").arg(num(seconds)))
    }
    readonly property real peakPressure: visibleSamples.reduce((peak,s) => Math.max(peak,s.memoryPressure ?? -1),-1)
    readonly property var held: pinned ? visibleSamples.find(s => s.time === pinned) : null
    readonly property var focusReading: held || latest
    readonly property var candidates: Array.from(rows).filter(r => filterIndex === 0 || r.test === (filterIndex === 1))
    readonly property int testCount: Array.from(rows).filter(r => r.test).length
    readonly property bool waiting: snapshot.rowTime !== focusReading.time
    readonly property var numberLocale: Qt.locale(translator.language)
    onBeginTimeChanged: if (pinned && pinned < beginTime) pin(0)
    function pin(t) {
        pinned = t
        backend.inspect(t)
    }
    function move(step) {
        if (!visibleSamples.length) return
        const i = pinned ? visibleSamples.findIndex(s => s.time === pinned) : visibleSamples.length-1
        const j = Math.max(0,i+step)
        pin(j >= visibleSamples.length-1 ? 0 : visibleSamples[j].time)
    }
    function clock(seconds, full = false) {
        return seconds ? Qt.formatTime(new Date(seconds*1000),full ? "HH:mm:ss" : "HH:mm") : "—"
    }
    function num(n, digits = 0) { return Number(n).toLocaleString(numberLocale,"f",digits) }
    function age(s) {
        if (s < 3600) return qsTr("%1 min").arg(num(Math.floor(s/60)))
        if (s < 86400) return qsTr("%1h %2m").arg(num(Math.floor(s/3600))).arg(num(Math.floor(s/60)%60))
        return qsTr("%1d %2h").arg(num(Math.floor(s/86400))).arg(num(Math.floor(s/3600)%24))
    }
    function format(key, v, detailed = false) {
        if (v === null || v === undefined || !isFinite(v)) return "—"
        if (key === "rate") {
            const a = Math.abs(v)
            const scale = a >= 1e9 ? 1e9 : a >= 1e6 || a === 0 ? 1e6 : 1e3
            return (v > 0 ? "+" : v < 0 ? "−" : "") + num(a/scale,a/scale >= 100 || a === 0 ? 0 : 1)
                   + (scale === 1e9 ? " GB/h" : scale === 1e6 ? " MB/h" : " kB/h")
        }
        if (key === "free") return num(v/1e9,detailed ? 3 : 1) + " GB"
        if (key === "fan") return num(v) + " RPM"
        if (key === "leftovers") return num(v,detailed && v%1 ? 1 : 0)
        if (key === "pcieTemp") return num(v,v%1 ? 2 : 0) + " °C"
        if (key === "cpu" || key === "memory" || key === "swap") return num(v,1) + "%"
        return num(v,detailed && v%1 ? 1 : 0) + " °C"
    }
    function contextLabel() {
        if (!ready) return qsTr("Waiting for readings")
        const s = focusReading
        if (metric === "rate" && s.rate == null) return qsTr("Needs one minute of continuous readings")
        if (metric === "swap" && s.swapTotalBytes === 0) return qsTr("Swap disabled")
        if (s[metric] == null) return qsTr("Reading unavailable")
        switch (metric) {
        case "fan": return qsTr("Main fan")
        case "cpuTemp": return qsTr("CPU package")
        case "gpu1": case "gpu2": return s[metric+"Id"] || ""
        case "pcieTemp": return "Apple SMC  ·  " + s.pcieSensor
        case "swap": {
            const used = qsTr("%1 of %2 used").arg(format("free",s.swapUsedBytes)).arg(format("free",s.swapTotalBytes))
            if (s.memoryPressure == null) return used
            return used + "\n" + qsTr("Memory stalls (10 s) %1% · Peak %2%").arg(num(s.memoryPressure,2)).arg(num(peakPressure,2))
        }
        case "cpu": return qsTr("All cores")
        case "memory": return qsTr("%1 of %2 used").arg(format("free",s.ramBytes*s.memory/100)).arg(format("free",s.ramBytes))
        case "free": return qsTr("%1 total").arg(format("free",s.capacity))
        case "rate": return qsTr("Net change over %1").arg(age(s.span))
        default: return qsTr("Suspected leftovers")
        }
    }

    Shortcut { sequence: "?"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; onActivated: win.close() }
    Shortcut { sequence: "Up"; enabled: !help.visible; onActivated: win.choice = (win.choice+win.metrics.length-1)%win.metrics.length }
    Shortcut { sequence: "Down"; enabled: !help.visible; onActivated: win.choice = (win.choice+1)%win.metrics.length }
    Shortcut { sequence: "Left"; enabled: !help.visible; onActivated: win.move(-1) }
    Shortcut { sequence: "Right"; enabled: !help.visible; onActivated: win.move(1) }
    Shortcut { sequence: "Escape"; enabled: !help.visible; onActivated: win.pin(0) }
    Shortcut { sequence: "Space"; enabled: !help.visible; onActivated: win.pin(win.pinned ? 0 : win.endTime) }
    Shortcut { sequence: "1"; onActivated: win.period = 0 }
    Shortcut { sequence: "2"; onActivated: win.period = 1 }
    Shortcut { sequence: "3"; onActivated: win.period = 2 }
    Shortcut { sequence: "4"; onActivated: win.period = 3 }
    Shortcut { sequence: "5"; onActivated: win.period = 4 }
    Shortcut { sequence: "PgDown"; enabled: !help.visible; onActivated: table.flick(0,-1250) }
    Shortcut { sequence: "PgUp"; enabled: !help.visible; onActivated: table.flick(0,1250) }
    Shortcut { sequence: "L"; onActivated: win.choice = win.metrics.findIndex(m => m[0] === "leftovers") }

    component Txt: Text {
        font.pixelSize: 14
        color: win.fg
        textFormat: Text.PlainText
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    component Small: Txt {
        color: win.sub
        font.pixelSize: 13
    }
    component Divider: Rectangle {
        color: win.line
        implicitHeight: 1
        Layout.fillWidth: true
    }
    component Tab: Rectangle {
        id: tab
        property bool chosen: false
        property string caption
        signal clicked()
        implicitHeight: 32
        implicitWidth: Math.max(48,cap.implicitWidth+22)
        radius: Math.min(4,theme.radius)
        color: chosen ? Qt.alpha(win.fg,0.12) : area.containsMouse ? Qt.alpha(win.fg,0.06) : "transparent"
        Accessible.role: Accessible.Button
        Accessible.name: caption
        Accessible.onPressAction: clicked()
        Txt {
            id: cap
            anchors.centerIn: parent
            text: tab.caption
            color: tab.chosen || area.containsMouse ? win.fg : win.sub
            font.pixelSize: 13
            font.weight: Font.DemiBold
        }
        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: tab.clicked()
        }
    }
    component Switcher: Rectangle {
        id: control
        property var options
        property int selectedIndex
        signal picked(int i)
        color: Qt.alpha(win.fg,0.04)
        radius: theme.radius
        implicitWidth: tabs.implicitWidth+6
        implicitHeight: 38
        Row {
            id: tabs
            anchors.centerIn: parent
            Repeater {
                model: control.options
                Tab {
                    required property int index
                    required property string modelData
                    caption: modelData
                    chosen: index === control.selectedIndex
                    onClicked: control.picked(index)
                }
            }
        }
    }
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rtl
        LayoutMirroring.childrenInherit: true
        ColumnLayout {
            anchors.fill: parent
            spacing: 0
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 66
                Layout.leftMargin: 24
                Layout.rightMargin: 20
                spacing: 14
                Glyph { name: "pulse"; ink: win.accent; implicitWidth: 31 }
                Txt { text: "Thermograph"; font.pixelSize: 21; font.weight: Font.DemiBold }
                Rectangle { color: win.line; implicitWidth: 1; implicitHeight: 20 }
                Small { text: win.latest.machine || ""; font.pixelSize: 14 }
                Item { Layout.fillWidth: true }
                Rectangle {
                    color: win.pinned ? win.accent : backend.stale ? theme.colors.red : win.cool
                    implicitWidth: 8; implicitHeight: 8; radius: 4
                }
                Txt {
                    text: win.pinned ? qsTr("Pinned") : backend.stale ? qsTr("Recorder offline") : qsTr("Live")
                    font.weight: Font.Medium
                }
                Small { text: win.clock(win.focusReading.time,true) }
                Tab {
                    visible: !!win.pinned || backend.stale
                    chosen: true
                    caption: win.pinned ? qsTr("Return to live") : qsTr("Restart recorder")
                    onClicked: win.pinned ? win.pin(0) : backend.restart()
                }
                Rectangle { color: win.line; implicitWidth: 1; implicitHeight: 20 }
                Tab {
                    caption: ""
                    implicitWidth: 32
                    onClicked: help.open()
                    Accessible.name: qsTr("Keyboard shortcuts")
                    Glyph { anchors.centerIn: parent; name: "keys"; ink: win.sub; implicitWidth: 22 }
                }
            }
            Divider {}
            Txt {
                Layout.fillWidth: true
                Layout.margins: 8
                visible: !!backend.error
                text: backend.error
                color: theme.colors.red
            }
            RowLayout {
                Layout.fillHeight: true
                Layout.fillWidth: true
                spacing: 0
                Rectangle {
                    Layout.fillHeight: true
                    Layout.preferredWidth: win.narrow ? 294 : Math.min(388,win.width*0.327)
                    color: win.panel
                    Column {
                        id: sidebar
                        anchors.fill: parent
                        anchors.margins: 12
                        readonly property int rowHeight: Math.min(72,Math.floor((height-46)/(win.metrics.length+win.metrics.filter(m => !!m[4]).length)))
                        Repeater {
                            model: win.metrics
                            Column {
                                id: cell
                                required property var modelData
                                required property int index
                                property string key: modelData[0]
                                property color hue: modelData[3]
                                width: sidebar.width
                                Small {
                                    visible: !!cell.modelData[4]
                                    height: sidebar.rowHeight
                                    text: cell.modelData[4].toUpperCase()
                                    font.letterSpacing: 1.4
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                    leftPadding: 13
                                    topPadding: 5
                                }
                                Rectangle {
                                    objectName: cell.key
                                    width: parent.width
                                    height: sidebar.rowHeight
                                    radius: theme.radius
                                    color: win.choice === cell.index ? Qt.alpha(cell.hue,0.12)
                                         : mouse.containsMouse ? Qt.alpha(win.fg,0.055) : "transparent"
                                    Accessible.role: Accessible.Button
                                    Accessible.name: cell.modelData[1] + " " + valueText.text
                                    Accessible.onPressAction: win.choice = cell.index
                                    Rectangle {
                                        anchors.left: parent.left
                                        width: 3
                                        height: parent.height
                                        visible: win.choice === cell.index
                                        color: cell.hue
                                    }
                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 13
                                        anchors.rightMargin: 13
                                        spacing: 10
                                        Glyph { name: cell.modelData[2]; ink: cell.hue }
                                        Txt {
                                            Layout.fillWidth: true
                                            text: cell.modelData[1]
                                            font.pixelSize: win.narrow ? 13 : 14
                                            font.weight: win.choice === cell.index ? Font.DemiBold : Font.Medium
                                        }
                                        Trace {
                                            visible: !win.narrow && cell.key !== "rate"
                                            Layout.preferredWidth: 60
                                            Layout.preferredHeight: 28
                                            view: win.view
                                            ink: cell.hue
                                            metric: cell.key
                                            compact: true
                                        }
                                        Txt {
                                            id: valueText
                                            Layout.minimumWidth: win.narrow ? 55 : 76
                                            horizontalAlignment: Text.AlignRight
                                            text: cell.key === "swap" && win.focusReading.swap != null
                                                ? win.num(win.focusReading.swapUsedBytes/1e9,1) + " / " + win.format("free",win.focusReading.swapTotalBytes)
                                                : win.format(cell.key,win.focusReading[cell.key])
                                            font.weight: Font.DemiBold
                                            color: win.choice === cell.index ? cell.hue : win.fg
                                        }
                                    }
                                    MouseArea {
                                        id: mouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: win.choice = cell.index
                                    }
                                }
                                Column {
                                    visible: cell.key === "rate" && !!win.focusReading.capacity
                                    width: parent.width-26
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    spacing: 6
                                    topPadding: 6
                                    Rectangle {
                                        width: parent.width
                                        height: 5
                                        color: win.line
                                        Rectangle {
                                            color: win.disk
                                            height: parent.height
                                            width: parent.width * (1-win.focusReading.free/win.focusReading.capacity || 0)
                                        }
                                    }
                                    Small {
                                        text: qsTr("%1% used of %2").arg(win.num(100*(1-win.focusReading.free/win.focusReading.capacity))).arg(win.format("free",win.focusReading.capacity))
                                        font.pixelSize: 12
                                    }
                                }
                            }
                        }
                    }
                }
                Rectangle { Layout.fillHeight: true; implicitWidth: 1; color: win.line }
                GridLayout {
                    id: detail
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    columns: win.wide ? 3 : 1
                    columnSpacing: 0
                    rowSpacing: 0
                    readonly property int pad: win.narrow || win.height < 720 ? 20 : 28
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.margins: detail.pad
                        Layout.preferredWidth: win.wide ? 750 : -1
                        spacing: win.height < 720 ? 8 : 12
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 14
                            Glyph { ink: win.ink; name: win.selected[2]; implicitWidth: 24 }
                            Txt {
                                Layout.fillWidth: true
                                text: win.selected[1]
                                font.pixelSize: 21
                                font.weight: Font.DemiBold
                            }
                            Switcher {
                                options: [qsTr("15m"),qsTr("1h"),qsTr("3h"),qsTr("6h"),qsTr("24h")]
                                selectedIndex: win.period
                                onPicked: i => win.period = i
                            }
                        }
                        RowLayout {
                            spacing: 14
                            Txt {
                                objectName: "reading"
                                text: win.format(win.metric,win.focusReading[win.metric],true)
                                font.pixelSize: win.narrow ? 30 : 38
                                font.weight: Font.DemiBold
                            }
                            Small { objectName: "contextLabel"; Layout.fillWidth: true; text: win.contextLabel(); wrapMode: Text.Wrap; maximumLineCount: 2 }
                            Small { visible: !win.narrow; text: win.coverage }
                        }
                        Item {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Layout.minimumHeight: 84
                            // Time increases from left to right in every language.
                            LayoutMirroring.enabled: false
                            LayoutMirroring.childrenInherit: true
                            Item {
                                id: area
                                anchors.fill: parent
                                anchors.bottomMargin: 28
                                anchors.rightMargin: win.metric === "rate" || win.metric === "free" ? 103 : 76
                                Repeater {
                                    model: 4
                                    Item {
                                        required property int index
                                        width: area.width
                                        y: 4 + (area.height-8)*index/3
                                        Rectangle { width: parent.width; height: 1; color: win.line }
                                        Small {
                                            readonly property var info: chart.summary
                                            readonly property real v: info.max-(info.max-info.min)*parent.index/3
                                            anchors.left: parent.right
                                            anchors.leftMargin: 10
                                            anchors.verticalCenter: parent.verticalCenter
                                            font.pixelSize: 12
                                            text: !info.points.length ? "" : win.format(win.metric,v,true)
                                        }
                                    }
                                }
                                Trace {
                                    id: chart
                                    objectName: "chart"
                                    anchors.fill: parent
                                    view: win.view
                                    metric: win.metric
                                    ink: win.ink
                                }
                                Repeater {
                                    model: 5
                                    Small {
                                        required property int index
                                        readonly property real t: win.beginTime+(win.endTime-win.beginTime)*index/4
                                        x: Math.min(area.width-width,Math.max(0,chart.px(t)-width/2))
                                        y: area.height+9
                                        font.pixelSize: 12
                                        text: win.clock(t,win.endTime-win.beginTime < 240)
                                    }
                                }
                                MouseArea {
                                    id: scrub
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.CrossCursor
                                    readonly property var sample: {
                                        if (!containsMouse || !win.visibleSamples.length) return win.held
                                        const time = win.beginTime + (mouseX-4)/(width-8)*(win.endTime-win.beginTime)
                                        return win.visibleSamples.reduce((a,b) => Math.abs(a.time-time) < Math.abs(b.time-time) ? a : b)
                                    }
                                    onClicked: if (sample) win.pin(win.pinned === sample.time ? 0 : sample.time)
                                }
                                Rectangle {
                                    visible: !!scrub.sample
                                    x: chart.px(scrub.sample?.time || win.endTime)
                                    height: area.height
                                    width: 1
                                    color: Qt.alpha(win.ink,0.7)
                                    Rectangle {
                                        visible: scrub.sample?.[win.metric] != null
                                        width: 10; height: 10; radius: 5
                                        x: -5
                                        y: chart.py(scrub.sample?.[win.metric] || 0)-5
                                        color: win.ink
                                        border.color: win.fg
                                    }
                                    Rectangle {
                                        x: Math.max(-parent.x,Math.min(area.width-width-parent.x,-width/2))
                                        y: -18
                                        width: hint.implicitWidth+22
                                        height: 30
                                        radius: theme.radius
                                        color: win.fg
                                        Txt {
                                            id: hint
                                            anchors.centerIn: parent
                                            font.pixelSize: 13
                                            color: theme.background
                                            text: win.clock(scrub.sample?.time,true)+"    "+win.format(win.metric,scrub.sample?.[win.metric],true)
                                        }
                                    }
                                }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 12
                            Repeater {
                                model: [qsTr("Minimum"),qsTr("Average"),qsTr("Maximum")]
                                Column {
                                    required property string modelData
                                    required property int index
                                    Layout.fillWidth: true
                                    Layout.preferredWidth: 1
                                    spacing: 3
                                    Small { text: parent.modelData }
                                    Txt {
                                        text: win.format(win.metric,chart.summary[["low","avg","high"][parent.index]],true)
                                        font.pixelSize: win.narrow ? 15 : 17
                                        font.weight: Font.DemiBold
                                    }
                                }
                            }
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: !win.wide
                        Layout.fillHeight: win.wide
                        implicitWidth: 1
                        implicitHeight: 1
                        color: win.line
                    }
                    ColumnLayout {
                        id: processPanel
                        readonly property bool folders: width > 860
                        Layout.fillWidth: true
                        Layout.fillHeight: win.wide
                        Layout.preferredWidth: win.wide ? 730 : -1
                        Layout.preferredHeight: win.wide ? -1 : Math.min(430,(win.height-67)*0.425)
                        Layout.topMargin: 16
                        Layout.leftMargin: detail.pad
                        Layout.rightMargin: detail.pad
                        Layout.bottomMargin: 10
                        spacing: 8
                        RowLayout {
                            Layout.fillWidth: true
                            Txt { text: qsTr("Leftovers"); font.pixelSize: 20; font.weight: Font.DemiBold }
                            Item { Layout.fillWidth: true }
                            Switcher {
                                options: [qsTr("All %1").arg(win.num(win.rows.length)), qsTr("Tests %1").arg(win.num(win.testCount)), qsTr("Servers %1").arg(win.num(win.rows.length-win.testCount))]
                                selectedIndex: win.filterIndex
                                onPicked: i => { table.scrollOffset = 0; win.filterIndex = i }
                            }
                        }
                        Small {
                            Layout.fillWidth: true
                            text: win.focusReading.portsMissing ? qsTr("TCP port information unavailable") : qsTr("Possible leftovers · oldest first")
                        }
                        Item {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            ColumnLayout {
                                anchors.fill: parent
                                visible: win.candidates.length > 0 && !win.waiting
                                spacing: 4
                                RowLayout {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 26
                                    spacing: 8
                                    Small { Layout.fillWidth: true; Layout.preferredWidth: 140; text: qsTr("Process") }
                                    Small { visible: processPanel.folders; Layout.fillWidth: true; Layout.preferredWidth: 350; text: qsTr("Working folder") }
                                    Small { Layout.preferredWidth: 65; text: "PID" }
                                    Small { Layout.preferredWidth: 58; text: qsTr("Port") }
                                    Small { Layout.preferredWidth: 62; text: "CPU" }
                                    Small { Layout.preferredWidth: win.narrow ? 106 : 140; text: qsTr("Evidence") }
                                    Small { Layout.preferredWidth: 76; text: qsTr("Age") }
                                }
                                ListView {
                                    id: table
                                    objectName: "table"
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    clip: true
                                    // Preserve a long list's position across automatic samples.
                                    property real scrollOffset: 0
                                    onContentYChanged: if (moving) scrollOffset = contentY - originY
                                    onModelChanged: Qt.callLater(() => {
                                        contentY = originY + Math.min(scrollOffset,Math.max(0,contentHeight-height))
                                    })
                                    model: win.candidates
                                    ScrollBar.vertical: ScrollBar {}
                                    delegate: Rectangle {
                                        id: processRow
                                        required property var modelData
                                        readonly property var p: modelData
                                        width: table.width
                                        height: 40
                                        color: hover.hovered ? Qt.alpha(win.fg,0.05) : "transparent"
                                        Rectangle { width: parent.width; height: 1; color: win.line }
                                        HoverHandler { id: hover }
                                        ToolTip.visible: hover.hovered
                                        ToolTip.delay: 300
                                        ToolTip.text: (p.name+" · "+(p.test ? qsTr("Test") : qsTr("Server"))+" · "+p.cwd).replace(/</g,"‹")
                                        RowLayout {
                                            anchors.fill: parent
                                            spacing: 8
                                            Txt { Layout.fillWidth: true; Layout.preferredWidth: 140; text: processRow.p.name; font.weight: Font.Medium }
                                            Small {
                                                visible: processPanel.folders
                                                Layout.fillWidth: true
                                                Layout.preferredWidth: 350
                                                text: processRow.p.cwd.replace(/ \(deleted\)$/, "")
                                                elide: Text.ElideMiddle
                                            }
                                            Small { Layout.preferredWidth: 65; text: processRow.p.pid }
                                            Txt { Layout.preferredWidth: 58; text: processRow.p.port || "—" }
                                            Txt { Layout.preferredWidth: 62; text: win.format("cpu",processRow.p.cpu) }
                                            Small {
                                                Layout.preferredWidth: win.narrow ? 106 : 140
                                                text: processRow.p.gone ? qsTr("Folder deleted") : qsTr("Reparented")
                                                color: processRow.p.gone ? win.accent : win.sub
                                            }
                                            Txt { Layout.preferredWidth: 76; text: win.age(processRow.p.age) }
                                        }
                                    }
                                }
                            }
                            Small {
                                anchors.centerIn: parent
                                visible: !win.candidates.length || win.waiting
                                text: !win.ready || win.focusReading.scanError ? qsTr("Process scan unavailable")
                                    : win.waiting ? qsTr("Loading…") : qsTr("No matching processes")
                            }
                        }
                    }
                }
            }
        }
    }
    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        Overlay.modal: Rectangle { color: Qt.rgba(0,0,0,0.5) }
        focus: true
        padding: 26
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        ColumnLayout {
            spacing: 13
            LayoutMirroring.enabled: win.rtl
            LayoutMirroring.childrenInherit: true
            Txt { text: qsTr("Keyboard shortcuts"); font.pixelSize: 20; font.bold: true }
            Repeater {
                model: [
                    ["↑  ↓", qsTr("Select a reading")], ["1 – 5", qsTr("Change time range")],
                    ["←  →", qsTr("Step through samples")], ["Space", qsTr("Pin or release a sample")],
                    ["Esc", qsTr("Return to live")], ["L", qsTr("Show leftover history")],
                    ["PgUp / PgDn", qsTr("Scroll processes")], ["?", qsTr("Show or hide shortcuts")], ["Q", qsTr("Close window")]
                ]
                RowLayout {
                    required property var modelData
                    Txt { Layout.preferredWidth: 110; text: parent.modelData[0]; color: win.accent; font.bold: true }
                    Txt { text: parent.modelData[1] }
                }
            }
            Divider {}
            Small {
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                text: qsTr("Readings are saved every 10 seconds for 24 hours. Click the graph to pin a time across all readings. Hover over a process to see its folder.")
            }
            Small {
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                text: qsTr("Tests and development servers at least a minute old are flagged if their folder disappeared or their parent chain ends at the system manager. Some may be intentional.")
            }
        }
    }
}
