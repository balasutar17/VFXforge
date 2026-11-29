import QtQuick

// A slider drawn by the app. It reports the start and end of a drag so the
// whole drag can be undone as one step.
Item {
    id: root

    property real value: 0
    property real from: 0
    property real to: 1
    property color fill: theme.accent
    // Optional picture behind the track (used by the colour sliders).
    property Gradient trackGradient: null

    signal dragStarted()
    signal dragEnded()
    signal moved(real newValue)

    implicitHeight: theme.touch ? 32 : 20
    implicitWidth: 120

    readonly property real span: Math.max(1e-9, to - from)
    readonly property real position: Math.max(0, Math.min(1, (value - from) / span))

    Rectangle {
        id: track
        anchors.verticalCenter: parent.verticalCenter
        x: theme.knob / 2
        width: parent.width - theme.knob
        height: root.trackGradient ? (theme.touch ? 12 : 10) : (theme.touch ? 6 : 4)
        radius: height / 2
        color: theme.field
        border.color: theme.line
        border.width: root.trackGradient ? 0 : 1
        gradient: root.trackGradient

        Rectangle {
            visible: !root.trackGradient
            width: parent.width * root.position
            height: parent.height
            radius: parent.radius
            color: root.fill
        }
    }

    Rectangle {
        x: track.x + track.width * root.position - width / 2
        anchors.verticalCenter: parent.verticalCenter
        width: theme.knob
        height: theme.knob
        radius: theme.knob / 2
        color: area.pressed ? "#ffffff" : theme.text
        border.color: "#000000"
        border.width: 1
    }

    MouseArea {
        id: area
        anchors.fill: parent
        anchors.topMargin: -theme.hitSlop
        anchors.bottomMargin: -theme.hitSlop
        // With a mouse, pressing grabs at once. With a finger the slider
        // waits to see a sideways move, so scrolling the panel up and down
        // over a slider doesn't change it.
        preventStealing: !theme.touch || dragging
        property bool dragging: false
        property real startX: 0
        property real startY: 0

        function valueAt(px) {
            var t = (px - track.x) / Math.max(1, track.width)
            t = Math.max(0, Math.min(1, t))
            return root.from + t * root.span
        }

        onPressed: function(mouse) {
            startX = mouse.x
            startY = mouse.y
            dragging = !theme.touch
            if (dragging) {
                root.dragStarted()
                root.moved(valueAt(mouse.x))
            }
        }
        onPositionChanged: function(mouse) {
            if (!pressed)
                return
            if (!dragging) {
                var dx = Math.abs(mouse.x - startX)
                var dy = Math.abs(mouse.y - startY)
                if (dx < 8 || dx < dy)
                    return
                dragging = true
                root.dragStarted()
            }
            root.moved(valueAt(mouse.x))
        }
        onReleased: function(mouse) {
            if (!dragging) {
                // A tap: set the value where the finger touched.
                root.dragStarted()
                root.moved(valueAt(mouse.x))
            }
            dragging = false
            root.dragEnded()
        }
        onCanceled: {
            if (dragging)
                root.dragEnded()
            dragging = false
        }
    }
}
