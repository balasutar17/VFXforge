import QtQuick
import QtQuick.Controls.Basic

// The keyframe timeline of the selected layer: its animatable settings down
// the left, each with a key button and its value at the playhead; on the
// right their keys along the effect's time (the dope sheet), or one
// setting's curve with its Bezier handles (the graph editor).
//
// Keys are drawn without input of their own: one mouse area over the time
// area finds what is under the pointer. Every edit rebuilds the key lists,
// and a drag must outlive that.
Rectangle {
    id: root
    objectName: "keyframePanel"
    color: theme.panel

    readonly property var tracks: app.keyTracks
    readonly property real layerStart: app.keyLayerStart
    readonly property real layerDuration: app.keyLayerDuration
    readonly property real duration: Math.max(0.01, app.duration)
    property bool graph: false
    property string selChannel: ""
    property var selKeys: []
    readonly property real rowH: theme.touch ? 38 : 24
    readonly property real rulerH: 22
    readonly property real labelWidth: theme.touch ? 300 : 250
    readonly property real hit: 7 + theme.hitSlop

    // Settled after the change, never while a binding is reading the
    // tracks: changing the selection in the middle of that loops.
    onTracksChanged: Qt.callLater(settleSelection)
    function settleSelection() {
        if (selChannel === "" || !track(selChannel)) {
            var first = firstAnimated()
            selChannel = first ? first.key : (tracks.length > 0 ? tracks[0].key : "")
        }
        var t = track(selChannel)
        if (t)
            selKeys = selKeys.filter(function(i) { return i < t.keys.length })
        graphCanvas.requestPaint()
    }
    onSelChannelChanged: graphCanvas.requestPaint()
    onSelKeysChanged: graphCanvas.requestPaint()
    onGraphChanged: graphCanvas.requestPaint()

    // ---- helpers
    function track(key) {
        for (var i = 0; i < tracks.length; ++i)
            if (tracks[i].key === key)
                return tracks[i]
        return null
    }
    function firstAnimated() {
        for (var i = 0; i < tracks.length; ++i)
            if (tracks[i].animated)
                return tracks[i]
        return null
    }
    function copyKeys(t) {
        var out = []
        for (var i = 0; i < t.keys.length; ++i)
            out.push(Object.assign({}, t.keys[i]))
        return out
    }
    function frameTime() { return 1 / Math.max(1, app.frameRate) }
    function snapEffect(t) {
        var f = frameTime()
        return Math.round(t / f) * f
    }
    function shown(t, v) { return t && t.percent ? v * 100 : v }
    function stored(t, v) { return t && t.percent ? v / 100 : v }
    function selected(i) { return selKeys.indexOf(i) >= 0 }
    function keyHere(t) {
        var here = app.time - layerStart
        var half = frameTime() / 2
        for (var i = 0; i < t.keys.length; ++i)
            if (Math.abs(t.keys[i].t - here) < half)
                return true
        return false
    }

    // Time across the time area (effect seconds), and value up the graph.
    readonly property real pad: 12
    function xOf(effectTime) { return pad + effectTime / duration * (timeArea.width - 2 * pad) }
    function tOf(x) { return (x - pad) / Math.max(1, timeArea.width - 2 * pad) * duration }
    property real frozenLow: 0
    property real frozenHigh: 1
    property bool frozen: false
    function range() {
        if (frozen)
            return [frozenLow, frozenHigh]
        var t = track(selChannel)
        if (!t)
            return [0, 1]
        var low = Math.min(t.low, t.resting), high = Math.max(t.high, t.resting)
        if (!t.animated) {
            low = t.resting
            high = t.resting
        }
        var span = high - low
        if (span < 1e-6) {
            var around = t.percent ? 0.5 : Math.max(1, Math.abs(high) * 0.5)
            low -= around
            high += around
            span = high - low
        }
        return [low - span * 0.12, high + span * 0.12]
    }
    function yOf(v) {
        var r = range()
        var h = graphArea.height
        return h - 8 - (v - r[0]) / (r[1] - r[0]) * (h - 16)
    }
    function vOf(y) {
        var r = range()
        var h = graphArea.height
        return r[0] + (h - 8 - y) / Math.max(1, h - 16) * (r[1] - r[0])
    }

    function applyEase(name) {
        if (selChannel !== "" && selKeys.length > 0)
            app.easeKeys(selChannel, selKeys, name)
    }
    function deleteSelected() {
        if (selChannel !== "" && selKeys.length > 0) {
            app.deleteKeys(selChannel, selKeys)
            selKeys = []
        }
    }

    focus: true
    Keys.onDeletePressed: deleteSelected()
    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_Backspace) {
            deleteSelected()
            event.accepted = true
        } else if (event.key === Qt.Key_F9) {
            // As in After Effects: F9 Easy Ease, Shift-F9 ease in, Ctrl-Shift-F9 ease out.
            applyEase((event.modifiers & Qt.ShiftModifier)
                      ? ((event.modifiers & Qt.ControlModifier) ? "easeOut" : "easeIn") : "ease")
            event.accepted = true
        }
    }

    Rectangle { anchors.left: parent.left; anchors.right: parent.right; height: 1; color: theme.line }

    // ---- the bar along the top
    Row {
        id: header
        x: 8
        y: 5
        height: theme.controlHeight
        spacing: 4
        Text {
            anchors.verticalCenter: parent.verticalCenter
            width: root.labelWidth - 12
            text: "Keyframes · " + app.selectedLayerName
            color: theme.text
            font.pixelSize: theme.fontSize
            font.bold: true
            elide: Text.ElideRight
        }
        VButton {
            objectName: "keysDopeButton"
            quiet: true
            checked: !root.graph
            text: "Dope sheet"
            tip: "Every animated setting's keys along the time"
            onClicked: root.graph = false
        }
        VButton {
            objectName: "keysGraphButton"
            quiet: true
            checked: root.graph
            text: "Graph"
            tip: "One setting's curve: drag its keys up and down, and their handles to shape the easing"
            onClicked: root.graph = true
        }
        Item { width: 10; height: 1 }
        Repeater {
            model: [
                { name: "linear", text: "Linear", tip: "Straight from key to key" },
                { name: "ease", text: "Easy ease", tip: "Slow into and out of the key (F9)" },
                { name: "easeIn", text: "In", tip: "Slow into the key (Shift-F9)" },
                { name: "easeOut", text: "Out", tip: "Slow out of the key (Ctrl-Shift-F9)" },
                { name: "smooth", text: "Smooth", tip: "Bend through the key without stopping" },
                { name: "hold", text: "Hold", tip: "Keep the value until the next key, then jump" }
            ]
            delegate: VButton {
                required property var modelData
                quiet: true
                enabled: root.selKeys.length > 0
                text: modelData.text
                tip: modelData.tip
                onClicked: root.applyEase(modelData.name)
            }
        }
        VButton {
            quiet: true
            enabled: root.selKeys.length > 0
            text: "Delete"
            tip: "Delete the selected keys (Delete)"
            onClicked: root.deleteSelected()
        }
    }

    // ---- the body: settings on the left, time on the right
    Item {
        id: body
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        anchors.topMargin: 5
        clip: true

        WheelHandler {
            target: null
            onWheel: function(event) {
                var most = Math.max(0, list.contentHeight - list.height)
                list.contentY = Math.max(0, Math.min(most, list.contentY - event.angleDelta.y / 2))
            }
        }

        // The settings, one row each.
        Flickable {
            id: list
            x: 0
            y: root.rulerH
            width: root.labelWidth
            height: parent.height - root.rulerH
            contentHeight: settings.height
            interactive: false
            clip: true
            Column {
                id: settings
                width: list.width
                Repeater {
                    model: root.tracks
                    delegate: Rectangle {
                        id: settingRow
                        required property var modelData
                        required property int index
                        objectName: "keyRow_" + modelData.key
                        width: settings.width
                        height: root.rowH
                        color: root.selChannel === modelData.key ? theme.hover : "transparent"
                        readonly property bool here: (app.time, root.keyHere(modelData))

                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                root.selChannel = settingRow.modelData.key
                                root.selKeys = []
                                root.forceActiveFocus()
                            }
                        }
                        // Back a key, the key here, on a key.
                        Text {
                            id: prevKey
                            x: 6
                            anchors.verticalCenter: parent.verticalCenter
                            text: "‹"
                            color: settingRow.modelData.animated ? theme.text : theme.faint
                            font.pixelSize: theme.fontSize + 2
                            MouseArea {
                                anchors.fill: parent
                                anchors.margins: -4 - theme.hitSlop
                                enabled: settingRow.modelData.animated
                                onClicked: app.jumpToKey(settingRow.modelData.key, -1)
                            }
                        }
                        Text {
                            id: keyButton
                            objectName: "keyButton_" + settingRow.modelData.key
                            anchors.left: prevKey.right
                            anchors.leftMargin: 5
                            anchors.verticalCenter: parent.verticalCenter
                            text: settingRow.here ? "◆" : "◇"
                            color: settingRow.here ? theme.accent : (settingRow.modelData.animated ? theme.text : theme.dim)
                            font.pixelSize: theme.fontSize
                            ToolTip.visible: keyTip.hovered
                            ToolTip.text: settingRow.here ? "Take away the key here" : "Add a key here, with the value it has now"
                            HoverHandler { id: keyTip }
                            MouseArea {
                                anchors.fill: parent
                                anchors.margins: -4 - theme.hitSlop
                                onClicked: {
                                    root.selChannel = settingRow.modelData.key
                                    app.toggleKeyHere(settingRow.modelData.key)
                                }
                            }
                        }
                        Text {
                            id: nextKey
                            anchors.left: keyButton.right
                            anchors.leftMargin: 5
                            anchors.verticalCenter: parent.verticalCenter
                            text: "›"
                            color: settingRow.modelData.animated ? theme.text : theme.faint
                            font.pixelSize: theme.fontSize + 2
                            MouseArea {
                                anchors.fill: parent
                                anchors.margins: -4 - theme.hitSlop
                                enabled: settingRow.modelData.animated
                                onClicked: app.jumpToKey(settingRow.modelData.key, 1)
                            }
                        }
                        Text {
                            anchors.left: nextKey.right
                            anchors.leftMargin: 8
                            anchors.right: valueField.left
                            anchors.rightMargin: 4
                            anchors.verticalCenter: parent.verticalCenter
                            text: settingRow.modelData.label
                            color: settingRow.modelData.animated ? theme.text : theme.dim
                            font.pixelSize: theme.fontSize
                            elide: Text.ElideRight
                            ToolTip.visible: labelTip.hovered
                            ToolTip.delay: 600
                            ToolTip.text: settingRow.modelData.help
                            HoverHandler { id: labelTip }
                        }
                        VNumberField {
                            id: valueField
                            objectName: "keyValue_" + settingRow.modelData.key
                            anchors.right: clearButton.left
                            anchors.rightMargin: 2
                            anchors.verticalCenter: parent.verticalCenter
                            width: 70
                            height: Math.min(theme.fieldHeight, root.rowH - 2)
                            decimals: settingRow.modelData.percent ? 0 : (settingRow.modelData.key === "turn" ? 1 : 2)
                            suffix: settingRow.modelData.percent ? "%" : ""
                            value: (root.tracks, root.shown(settingRow.modelData,
                                    app.keyValueAt(settingRow.modelData.key, app.time - root.layerStart)))
                            onEdited: function(v) {
                                root.selChannel = settingRow.modelData.key
                                app.setValueHere(settingRow.modelData.key, root.stored(settingRow.modelData, v))
                            }
                        }
                        Text {
                            id: clearButton
                            anchors.right: parent.right
                            anchors.rightMargin: 6
                            anchors.verticalCenter: parent.verticalCenter
                            width: 12
                            text: settingRow.modelData.animated ? "×" : ""
                            color: theme.dim
                            font.pixelSize: theme.fontSize
                            ToolTip.visible: clearTip.hovered && settingRow.modelData.animated
                            ToolTip.text: "Stop animating " + settingRow.modelData.label + " (takes away all its keys)"
                            HoverHandler { id: clearTip }
                            MouseArea {
                                anchors.fill: parent
                                anchors.margins: -4 - theme.hitSlop
                                enabled: settingRow.modelData.animated
                                onClicked: app.clearKeys(settingRow.modelData.key)
                            }
                        }
                        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.line; opacity: 0.5 }
                    }
                }
            }
        }
        Rectangle { x: root.labelWidth; width: 1; height: parent.height; color: theme.line }

        // ---- time
        Item {
            id: timeArea
            objectName: "keyTimeArea"
            x: root.labelWidth + 1
            width: parent.width - x
            height: parent.height
            clip: true

            // The selected layer's own span: where it emits.
            Rectangle {
                x: root.xOf(root.layerStart)
                width: Math.max(2, root.xOf(Math.min(root.duration, root.layerStart + root.layerDuration)) - x)
                y: root.rulerH
                height: parent.height - root.rulerH
                color: theme.accent
                opacity: 0.06
            }

            // The ruler: seconds and frames.
            Canvas {
                id: ruler
                width: parent.width
                height: root.rulerH
                onWidthChanged: requestPaint()
                Connections {
                    target: app
                    function onDocumentChanged() { ruler.requestPaint() }
                }
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.reset()
                    ctx.fillStyle = theme.raised
                    ctx.fillRect(0, 0, width, height)
                    var steps = [0.05, 0.1, 0.25, 0.5, 1, 2, 5, 10]
                    var step = steps[steps.length - 1]
                    for (var i = 0; i < steps.length; ++i) {
                        if (root.xOf(steps[i]) - root.xOf(0) >= 48) {
                            step = steps[i]
                            break
                        }
                    }
                    ctx.strokeStyle = theme.line
                    ctx.fillStyle = theme.dim
                    ctx.font = (theme.smallFontSize) + "px sans-serif"
                    for (var t = 0; t <= root.duration + 1e-6; t += step) {
                        var x = Math.round(root.xOf(t)) + 0.5
                        ctx.beginPath()
                        ctx.moveTo(x, height - 7)
                        ctx.lineTo(x, height)
                        ctx.stroke()
                        ctx.fillText((step < 0.1 ? t.toFixed(2) : step < 1 ? t.toFixed(1) : t.toFixed(0)) + "s", x + 3, height - 9)
                    }
                    // Frames, when there is room for them.
                    var f = root.frameTime()
                    if (root.xOf(f) - root.xOf(0) >= 5) {
                        ctx.globalAlpha = 0.5
                        for (var g = 0; g <= root.duration + 1e-6; g += f) {
                            var gx = Math.round(root.xOf(g)) + 0.5
                            ctx.beginPath()
                            ctx.moveTo(gx, height - 3)
                            ctx.lineTo(gx, height)
                            ctx.stroke()
                        }
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    property bool resume: false
                    onPressed: function(mouse) {
                        resume = app.playing
                        app.pause()
                        app.seek(Math.max(0, Math.min(root.duration, root.tOf(mouse.x))))
                    }
                    onPositionChanged: function(mouse) {
                        app.seek(Math.max(0, Math.min(root.duration, root.tOf(mouse.x))))
                    }
                    onReleased: if (resume) app.play()
                }
            }

            // ---- the dope sheet
            Item {
                id: dope
                visible: !root.graph
                y: root.rulerH
                width: parent.width
                height: parent.height - root.rulerH
                clip: true
                Item {
                    y: -list.contentY
                    width: parent.width
                    Repeater {
                        model: root.tracks
                        delegate: Item {
                            id: dopeRow
                            required property var modelData
                            required property int index
                            y: index * root.rowH
                            width: dope.width
                            height: root.rowH
                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: theme.line; opacity: 0.5 }
                            // A thin bar between keys where the value changes.
                            Repeater {
                                model: dopeRow.modelData.keys.length > 1 ? dopeRow.modelData.keys.length - 1 : 0
                                delegate: Rectangle {
                                    required property int index
                                    readonly property var a: dopeRow.modelData.keys[index]
                                    readonly property var b: dopeRow.modelData.keys[index + 1]
                                    visible: a.v !== b.v
                                    x: root.xOf(root.layerStart + a.t)
                                    width: Math.max(0, root.xOf(root.layerStart + b.t) - x)
                                    y: dopeRow.height / 2 - 1
                                    height: 2
                                    color: theme.dim
                                    opacity: 0.5
                                }
                            }
                            Repeater {
                                model: dopeRow.modelData.keys
                                delegate: Rectangle {
                                    required property var modelData
                                    required property int index
                                    readonly property bool chosen: root.selChannel === dopeRow.modelData.key && root.selected(index)
                                    readonly property real s: theme.touch ? 13 : 10
                                    // A diamond for a straight key, a circle for an eased one, a square for a hold.
                                    readonly property bool eased: modelData.in === "bezier" || modelData.out === "bezier"
                                    readonly property bool held: modelData.out === "hold"
                                    width: s
                                    height: s
                                    x: root.xOf(root.layerStart + modelData.t) - s / 2
                                    y: dopeRow.height / 2 - s / 2
                                    rotation: eased || held ? 0 : 45
                                    radius: eased ? s / 2 : (held ? 1 : 1)
                                    color: chosen ? theme.accent : theme.text
                                    border.width: 1
                                    border.color: chosen ? theme.accentText : theme.panel
                                }
                            }
                        }
                    }
                }
            }

            // ---- the graph editor
            Item {
                id: graphArea
                visible: root.graph
                y: root.rulerH
                width: parent.width
                height: parent.height - root.rulerH
                onHeightChanged: graphCanvas.requestPaint()
                onWidthChanged: graphCanvas.requestPaint()

                Canvas {
                    id: graphCanvas
                    objectName: "graphCanvas"
                    anchors.fill: parent
                    onPaint: {
                        var ctx = getContext("2d")
                        ctx.reset()
                        var t = root.track(root.selChannel)
                        if (!t || !root.graph)
                            return
                        var r = root.range()
                        // Value lines with their numbers.
                        ctx.font = theme.smallFontSize + "px sans-serif"
                        ctx.lineWidth = 1
                        for (var i = 0; i <= 4; ++i) {
                            var v = r[0] + (r[1] - r[0]) * i / 4
                            var y = Math.round(root.yOf(v)) + 0.5
                            ctx.strokeStyle = theme.line
                            ctx.globalAlpha = 0.6
                            ctx.beginPath()
                            ctx.moveTo(0, y)
                            ctx.lineTo(width, y)
                            ctx.stroke()
                            ctx.globalAlpha = 1
                            ctx.fillStyle = theme.dim
                            var shownV = root.shown(t, v)
                            ctx.fillText((Math.abs(shownV) >= 100 ? shownV.toFixed(0) : shownV.toFixed(2)) + (t.percent ? "%" : ""), 4, y - 3)
                        }
                        // The curve itself, read from the same sums that play it.
                        var from = -root.layerStart, to = root.duration - root.layerStart
                        var n = Math.max(2, Math.min(1200, Math.round(width / 2)))
                        var values = app.sampleKeys(t.key, from, to, n)
                        ctx.strokeStyle = theme.accent
                        ctx.lineWidth = 2
                        ctx.beginPath()
                        for (var k = 0; k < values.length; ++k) {
                            var x = root.xOf(root.layerStart + from + (to - from) * k / (n - 1))
                            var yy = root.yOf(values[k])
                            if (k === 0) ctx.moveTo(x, yy)
                            else ctx.lineTo(x, yy)
                        }
                        ctx.stroke()
                        // The handles of the selected keys.
                        ctx.lineWidth = 1
                        ctx.strokeStyle = theme.text
                        for (var s = 0; s < root.selKeys.length; ++s) {
                            var at = root.selKeys[s]
                            var key = t.keys[at]
                            if (!key)
                                continue
                            var kx = root.xOf(root.layerStart + key.t), ky = root.yOf(key.v)
                            var out = t.handles[at]
                            if (out && out.curve) {
                                ctx.beginPath()
                                ctx.moveTo(kx, ky)
                                ctx.lineTo(root.xOf(root.layerStart + out.t1), root.yOf(out.v1))
                                ctx.stroke()
                            }
                            var into = at > 0 ? t.handles[at - 1] : null
                            if (into && into.curve) {
                                ctx.beginPath()
                                ctx.moveTo(kx, ky)
                                ctx.lineTo(root.xOf(root.layerStart + into.t2), root.yOf(into.v2))
                                ctx.stroke()
                            }
                        }
                    }
                }
                // Keys and handle knobs, drawn over the curve.
                Repeater {
                    model: {
                        var t = root.track(root.selChannel)
                        return root.graph && t ? t.keys : []
                    }
                    delegate: Rectangle {
                        required property var modelData
                        required property int index
                        readonly property bool chosen: root.selected(index)
                        readonly property real s: theme.touch ? 12 : 9
                        width: s
                        height: s
                        x: root.xOf(root.layerStart + modelData.t) - s / 2
                        y: (root.frozen, root.tracks, root.yOf(modelData.v)) - s / 2
                        color: chosen ? theme.accent : theme.text
                        border.width: 1
                        border.color: theme.panel
                    }
                }
                Repeater {
                    model: {
                        var out = []
                        var t = root.track(root.selChannel)
                        if (!root.graph || !t)
                            return out
                        for (var s = 0; s < root.selKeys.length; ++s) {
                            var at = root.selKeys[s]
                            if (t.handles[at] && t.handles[at].curve)
                                out.push({ t: t.handles[at].t1, v: t.handles[at].v1 })
                            if (at > 0 && t.handles[at - 1] && t.handles[at - 1].curve)
                                out.push({ t: t.handles[at - 1].t2, v: t.handles[at - 1].v2 })
                        }
                        return out
                    }
                    delegate: Rectangle {
                        required property var modelData
                        readonly property real s: theme.touch ? 12 : 8
                        width: s
                        height: s
                        radius: s / 2
                        x: root.xOf(root.layerStart + modelData.t) - s / 2
                        y: (root.frozen, root.yOf(modelData.v)) - s / 2
                        color: theme.panel
                        border.width: 2
                        border.color: theme.accent
                    }
                }
                Text {
                    anchors.centerIn: parent
                    visible: {
                        var t = root.track(root.selChannel)
                        return root.graph && !!t && !t.animated
                    }
                    width: parent.width - 40
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: "Not animated. Click ◇ beside a setting to key it at the playhead, or double-click here to add a key."
                    color: theme.dim
                    font.pixelSize: theme.smallFontSize
                }
            }

            // The playhead.
            Rectangle {
                x: Math.round(root.xOf(app.time)) - 1
                width: 2
                height: parent.height
                color: theme.accent
                opacity: 0.85
            }

            // ---- every press, drag and double-click on the keys
            MouseArea {
                id: keyMouse
                objectName: "keyMouse"
                y: root.rulerH
                width: parent.width
                height: parent.height - root.rulerH
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                pressAndHoldInterval: 600

                // What a drag is moving: "keys", "out" or "in" (a handle), or "".
                property string dragging: ""
                property var original: []
                property int anchor: -1
                property real startX: 0
                property real startY: 0
                property real lastDt: 0
                property real lastDv: 0
                property real lo: -1e9
                property real hi: 1e9

                function rowAt(y) {
                    var r = Math.floor((y + list.contentY) / root.rowH)
                    return r >= 0 && r < root.tracks.length ? r : -1
                }
                // The key under the pointer on a track, or -1.
                function keyAt(t, x, y) {
                    var best = -1, bestD = root.hit + 1
                    for (var i = 0; i < t.keys.length; ++i) {
                        var dx = Math.abs(root.xOf(root.layerStart + t.keys[i].t) - x)
                        var dy = root.graph ? Math.abs(root.yOf(t.keys[i].v) - y) : 0
                        var d = Math.max(dx, dy)
                        if (d <= root.hit && d < bestD) {
                            best = i
                            bestD = d
                        }
                    }
                    return best
                }
                function handleAt(t, x, y) {
                    for (var s = 0; s < root.selKeys.length; ++s) {
                        var at = root.selKeys[s]
                        var h = t.handles[at]
                        if (h && h.curve && Math.abs(root.xOf(root.layerStart + h.t1) - x) <= root.hit &&
                                Math.abs(root.yOf(h.v1) - y) <= root.hit)
                            return { kind: "out", key: at }
                        var p = at > 0 ? t.handles[at - 1] : null
                        if (p && p.curve && Math.abs(root.xOf(root.layerStart + p.t2) - x) <= root.hit &&
                                Math.abs(root.yOf(p.v2) - y) <= root.hit)
                            return { kind: "in", key: at }
                    }
                    return null
                }
                // How far the selected keys may move in time and stay in
                // order between the keys that are not moving.
                function limits(keys) {
                    var f = root.frameTime()
                    lo = -root.layerStart - 1e9
                    hi = 1e9
                    for (var s = 0; s < root.selKeys.length; ++s) {
                        var i = root.selKeys[s]
                        for (var p = i - 1; p >= 0; --p) {
                            if (!root.selected(p)) {
                                lo = Math.max(lo, keys[p].t + f - keys[i].t)
                                break
                            }
                        }
                        for (var q = i + 1; q < keys.length; ++q) {
                            if (!root.selected(q)) {
                                hi = Math.min(hi, keys[q].t - f - keys[i].t)
                                break
                            }
                        }
                        // Within the effect.
                        lo = Math.max(lo, -root.layerStart - keys[i].t)
                        hi = Math.min(hi, root.duration - root.layerStart - keys[i].t)
                    }
                }
                function openMenu(mouse) {
                    var p = keyMouse.mapToItem(root, mouse.x, mouse.y)
                    keyMenu.x = Math.max(4, Math.min(p.x, root.width - keyMenu.width - 4))
                    keyMenu.y = Math.max(4, Math.min(p.y - keyMenu.height, root.height - keyMenu.height - 4))
                    keyMenu.open()
                }

                onPressed: function(mouse) {
                    root.forceActiveFocus()
                    dragging = ""
                    var channel = root.selChannel
                    if (!root.graph) {
                        var r = rowAt(mouse.y)
                        if (r < 0)
                            return
                        channel = root.tracks[r].key
                    }
                    var t = root.track(channel)
                    if (!t)
                        return
                    if (channel !== root.selChannel) {
                        root.selChannel = channel
                        root.selKeys = []
                    }
                    if (root.graph) {
                        var h = handleAt(t, mouse.x, mouse.y)
                        if (h && mouse.button === Qt.LeftButton) {
                            dragging = h.kind
                            anchor = h.key
                            original = root.copyKeys(t)
                            root.frozenLow = root.range()[0]
                            root.frozenHigh = root.range()[1]
                            root.frozen = true
                            app.beginEdit("Shape Curve")
                            return
                        }
                    }
                    var k = keyAt(t, mouse.x, mouse.y)
                    if (k < 0) {
                        if (mouse.button === Qt.LeftButton && !(mouse.modifiers & Qt.ShiftModifier))
                            root.selKeys = []
                        return
                    }
                    if (mouse.modifiers & Qt.ShiftModifier) {
                        var list2 = root.selKeys.slice()
                        var at = list2.indexOf(k)
                        if (at >= 0) list2.splice(at, 1)
                        else list2.push(k)
                        root.selKeys = list2
                    } else if (!root.selected(k)) {
                        root.selKeys = [k]
                    }
                    if (mouse.button === Qt.RightButton) {
                        openMenu(mouse)
                        return
                    }
                    if (!root.selected(k))
                        return
                    dragging = "keys"
                    anchor = k
                    original = root.copyKeys(t)
                    startX = mouse.x
                    startY = mouse.y
                    lastDt = 0
                    lastDv = 0
                    limits(original)
                    if (root.graph) {
                        root.frozenLow = root.range()[0]
                        root.frozenHigh = root.range()[1]
                        root.frozen = true
                    }
                    app.beginEdit("Move Keys")
                }
                onPositionChanged: function(mouse) {
                    if (dragging === "")
                        return
                    var t = root.track(root.selChannel)
                    var keys = original.map(function(k) { return Object.assign({}, k) })
                    var key = keys[anchor]
                    if (dragging === "keys") {
                        var at = root.layerStart + original[anchor].t + (root.tOf(mouse.x) - root.tOf(startX))
                        var dt = ((mouse.modifiers & Qt.AltModifier) ? at : root.snapEffect(at)) - root.layerStart - original[anchor].t
                        dt = Math.max(lo, Math.min(hi, dt))
                        var dv = root.graph ? root.vOf(mouse.y) - root.vOf(startY) : 0
                        if (dt === lastDt && dv === lastDv)
                            return
                        lastDt = dt
                        lastDv = dv
                        for (var s = 0; s < root.selKeys.length; ++s) {
                            var i = root.selKeys[s]
                            keys[i].t = original[i].t + dt
                            if (root.graph)
                                keys[i].v = Math.max(t.minimum, Math.min(t.maximum, original[i].v + dv))
                        }
                    } else {
                        // A handle: its reach along the time to the next (or
                        // last) key is the influence, its slope the speed.
                        var ht = root.tOf(mouse.x) - root.layerStart
                        var hv = root.vOf(mouse.y)
                        if (dragging === "out" && anchor + 1 < keys.length) {
                            var span = keys[anchor + 1].t - key.t
                            var reach = Math.max(1e-4, ht - key.t)
                            var speed = (hv - key.v) / reach
                            var linked = key.in === "bezier" && Math.abs(original[anchor].inSpeed - original[anchor].outSpeed) < 1e-9
                            key.out = "bezier"
                            key.outInfluence = Math.max(0.01, Math.min(1, reach / span))
                            key.outSpeed = speed
                            if (linked)
                                key.inSpeed = speed  // a smooth key stays smooth; Alt breaks it
                            if (linked && (mouse.modifiers & Qt.AltModifier))
                                key.inSpeed = original[anchor].inSpeed
                        } else if (dragging === "in" && anchor > 0) {
                            var span2 = key.t - keys[anchor - 1].t
                            var reach2 = Math.max(1e-4, key.t - ht)
                            var speed2 = (key.v - hv) / reach2
                            var linked2 = key.out === "bezier" && Math.abs(original[anchor].inSpeed - original[anchor].outSpeed) < 1e-9
                            key.in = "bezier"
                            key.inInfluence = Math.max(0.01, Math.min(1, reach2 / span2))
                            key.inSpeed = speed2
                            if (linked2 && !(mouse.modifiers & Qt.AltModifier))
                                key.outSpeed = speed2
                        }
                    }
                    app.setKeys(root.selChannel, keys)
                }
                onReleased: {
                    if (dragging !== "")
                        app.endEdit()
                    dragging = ""
                    root.frozen = false
                    graphCanvas.requestPaint()
                }
                onCanceled: {
                    if (dragging !== "")
                        app.endEdit()
                    dragging = ""
                    root.frozen = false
                }
                onPressAndHold: function(mouse) {
                    // On a touch screen, holding a key opens its menu.
                    if (dragging === "keys" && lastDt === 0 && lastDv === 0 && root.selKeys.length > 0) {
                        app.endEdit()
                        dragging = ""
                        root.frozen = false
                        openMenu(mouse)
                    }
                }
                onDoubleClicked: function(mouse) {
                    // A new key where the pointer is: on the curve in the
                    // dope sheet, at the pointer's height in the graph.
                    var channel = root.selChannel
                    if (!root.graph) {
                        var r = rowAt(mouse.y)
                        if (r < 0)
                            return
                        channel = root.tracks[r].key
                    }
                    var t = root.track(channel)
                    if (!t)
                        return
                    if (keyAt(t, mouse.x, mouse.y) >= 0)
                        return
                    var at = Math.max(0, Math.min(root.duration, root.snapEffect(root.tOf(mouse.x)))) - root.layerStart
                    var keys = root.copyKeys(t)
                    var value = root.graph ? root.vOf(mouse.y) : app.keyValueAt(channel, at)
                    keys.push({ t: at, v: Math.max(t.minimum, Math.min(t.maximum, value)), in: "linear", out: "linear",
                                inSpeed: 0, inInfluence: 1 / 3, outSpeed: 0, outInfluence: 1 / 3 })
                    keys.sort(function(a, b) { return a.t - b.t })
                    root.selChannel = channel
                    app.setKeys(channel, keys, "Add " + t.label + " Key")
                    var again = root.track(channel)
                    if (again) {
                        for (var i = 0; i < again.keys.length; ++i)
                            if (Math.abs(again.keys[i].t - at) < 1e-6)
                                root.selKeys = [i]
                    }
                }
            }
        }
    }

    // ---- what can be done to the selected keys
    Popup {
        id: keyMenu
        objectName: "keyMenu"
        width: 190
        padding: 6
        modal: false
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle { color: theme.panel; border.color: theme.line; radius: 8 }
        contentItem: Column {
            spacing: 2
            Repeater {
                model: [
                    { name: "linear", text: "Linear" },
                    { name: "ease", text: "Easy ease (F9)" },
                    { name: "easeIn", text: "Ease in" },
                    { name: "easeOut", text: "Ease out" },
                    { name: "smooth", text: "Smooth" },
                    { name: "hold", text: "Hold" }
                ]
                delegate: VButton {
                    required property var modelData
                    width: keyMenu.availableWidth
                    quiet: true
                    text: modelData.text
                    onClicked: {
                        keyMenu.close()
                        root.applyEase(modelData.name)
                    }
                }
            }
            Rectangle { width: keyMenu.availableWidth; height: 1; color: theme.line }
            VButton {
                width: keyMenu.availableWidth
                quiet: true
                text: root.selKeys.length > 1 ? "Delete " + root.selKeys.length + " keys" : "Delete key"
                onClicked: {
                    keyMenu.close()
                    root.deleteSelected()
                }
            }
        }
    }
}
