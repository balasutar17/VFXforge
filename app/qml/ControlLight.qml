import QtQuick
import QtQuick.Controls.Basic

// The selected layer's Effect Light: the light it casts on what is around
// it, a flash (an explosion lighting the ground) or steady (a fire on the
// walls). In the preview it lights a backdrop, the target, or the
// background; in Unity it is a real point light.
Item {
    id: root

    property var info
    property int controlIndex: -1
    readonly property var light: info.light || ({ has: false })

    // Kept here so the panel answers at once; the app is told on each change.
    property string play: light.play || "start"
    property bool showMore: false

    implicitHeight: column.implicitHeight

    Column {
        id: column
        width: parent.width
        spacing: 8

        // None yet: the offer of one.
        Column {
            visible: !root.light.has
            width: parent.width
            spacing: 4
            ControlHeader {
                width: parent.width
                label: "Effect light"
            }
            Text {
                width: parent.width
                text: "Light up what is around the effect: an explosion flashes the ground orange, a fire flickers on the walls."
                color: theme.dim
                font.pixelSize: theme.smallFontSize
                wrapMode: Text.WordWrap
            }
            VButton {
                objectName: "addLightButton"
                text: "Add a light"
                onClicked: app.addLight()
            }
        }

        // One is set.
        Column {
            visible: root.light.has
            width: parent.width
            spacing: 8

            Item {
                width: parent.width
                height: Math.max(removeButton.height, title.implicitHeight)
                Text {
                    id: title
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Effect light"
                    color: theme.text
                    font.pixelSize: theme.fontSize
                    font.weight: Font.DemiBold
                }
                VButton {
                    id: removeButton
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    text: "\u2715"
                    quiet: true
                    tip: "Take the light off this layer"
                    onClicked: app.clearLight()
                }
            }

            Flow {
                width: parent.width
                spacing: 6
                VButton {
                    text: "Flash at start"
                    checked: root.play === "start"
                    onClicked: { root.play = "start"; app.setLightChoice("play", "start") }
                }
                VButton {
                    text: "Flash every burst"
                    checked: root.play === "bursts"
                    tip: "At each burst of this layer's particles. A layer with no bursts never flashes."
                    onClicked: { root.play = "bursts"; app.setLightChoice("play", "bursts") }
                }
                VButton {
                    text: "Steady"
                    checked: root.play === "steady"
                    tip: "On for as long as the layer lasts: a fire, a glowing orb."
                    onClicked: { root.play = "steady"; app.setLightChoice("play", "steady") }
                }
            }

            ControlHeader {
                width: parent.width
                label: "Light color"
            }
            Row {
                spacing: 6
                Repeater {
                    model: ["#ffb35a", "#ff7a2a", "#fff1d0", "#ffffff", "#8fc8ff", "#b47bff", "#7dffb0"]
                    delegate: Rectangle {
                        required property string modelData
                        width: theme.controlHeight
                        height: theme.controlHeight
                        radius: 5
                        color: modelData
                        readonly property bool chosen: root.light.lightColor !== undefined &&
                                                       Qt.colorEqual(root.light.lightColor, modelData)
                        border.width: chosen ? 2 : 1
                        border.color: chosen ? theme.accent : theme.line
                        MouseArea {
                            anchors.fill: parent
                            onClicked: app.setLightColor(parent.modelData)
                        }
                    }
                }
            }

            Repeater {
                model: {
                    var basic = [
                        { key: "intensity", label: "Intensity", unit: "how bright at its strongest", from: 0, to: 8, decimals: 2 },
                        { key: "radius", label: "Radius", unit: "units it reaches", from: 0.5, to: 20, decimals: 1 },
                        { key: "fade", label: "Fade", unit: "seconds to fade away", from: 0.05, to: 2, decimals: 2 },
                        { key: "flicker", label: "Flicker", unit: "0 for an even light", from: 0, to: 1, decimals: 2 }
                    ]
                    var more = [
                        { key: "height", label: "Height", unit: "units toward the camera", from: -2, to: 4, decimals: 2 },
                        { key: "delay", label: "Delay", unit: "seconds after it is played for", from: -0.5, to: 1, decimals: 2 }
                    ]
                    return root.showMore ? basic.concat(more) : basic
                }
                delegate: Column {
                    id: slot
                    required property var modelData
                    width: column.width
                    spacing: 2
                    property real value: root.light[modelData.key] !== undefined ? root.light[modelData.key] : 0
                    function apply(v) {
                        slot.value = Number(v.toFixed(slot.modelData.decimals + 1))
                        app.setLightNumber(slot.modelData.key, slot.value)
                    }
                    ControlHeader {
                        width: parent.width
                        label: slot.modelData.label
                        unit: slot.modelData.unit
                    }
                    Item {
                        width: parent.width
                        height: theme.fieldHeight
                        VSlider {
                            anchors.left: parent.left
                            anchors.right: box.left
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            from: slot.modelData.from
                            to: slot.modelData.to
                            value: slot.value
                            onDragStarted: app.beginEdit("Change " + slot.modelData.label)
                            onDragEnded: app.endEdit()
                            onMoved: function(v) { slot.apply(v) }
                        }
                        VNumberField {
                            id: box
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            value: slot.value
                            decimals: slot.modelData.decimals
                            onEdited: function(v) { slot.apply(v) }
                        }
                    }
                }
            }

            VButton {
                text: root.showMore ? "Fewer settings" : "More settings"
                quiet: true
                onClicked: root.showMore = !root.showMore
            }
        }
    }
}
