import QtQuick
import QtQuick.Controls.Basic

// The selected layer's camera impact: the camera shakes when the layer
// hits, and for a frame or two the screen can flash (an impact frame).
Item {
    id: root

    property var info
    property int controlIndex: -1
    readonly property var impact: info.impact || ({ has: false })

    // Kept here so the panel answers at once; the app is told on each change.
    property string play: impact.play || "start"
    property string place: impact.flashPlace || "behind"
    property bool showMore: false

    implicitHeight: column.implicitHeight

    Column {
        id: column
        width: parent.width
        spacing: 8

        // None yet: the offer of one.
        Column {
            visible: !root.impact.has
            width: parent.width
            spacing: 4
            ControlHeader {
                width: parent.width
                label: "Camera impact"
            }
            Text {
                width: parent.width
                text: "Shake the camera when this layer hits, with an impact flash if you like."
                color: theme.dim
                font.pixelSize: theme.smallFontSize
                wrapMode: Text.WordWrap
            }
            VButton {
                objectName: "addImpactButton"
                text: "Add camera shake"
                onClicked: app.addImpact()
            }
        }

        // One is set.
        Column {
            visible: root.impact.has
            width: parent.width
            spacing: 8

            Item {
                width: parent.width
                height: Math.max(removeButton.height, title.implicitHeight)
                Text {
                    id: title
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Camera impact"
                    color: theme.text
                    font.pixelSize: theme.fontSize
                    font.weight: Font.DemiBold
                }
                VButton {
                    id: removeButton
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    text: "✕"
                    quiet: true
                    tip: "Take the camera impact off this layer"
                    onClicked: app.clearImpact()
                }
            }

            // When it hits.
            Flow {
                width: parent.width
                spacing: 6
                VButton {
                    text: "When the layer starts"
                    checked: root.play === "start"
                    onClicked: { root.play = "start"; app.setImpactChoice("play", "start") }
                }
                VButton {
                    text: "Every burst"
                    checked: root.play === "bursts"
                    tip: "At each burst of this layer's particles. A layer with no bursts never hits."
                    onClicked: { root.play = "bursts"; app.setImpactChoice("play", "bursts") }
                }
            }

            Repeater {
                model: {
                    var basic = [
                        { key: "shake", label: "Shake", unit: "units the camera is thrown", from: 0, to: 1, decimals: 2 },
                        { key: "shakeTime", label: "Shake time", unit: "seconds to settle", from: 0.05, to: 1.5, decimals: 2 },
                        { key: "flash", label: "Flash", unit: "0 for none", from: 0, to: 1, decimals: 2 },
                        { key: "flashFrames", label: "Flash frames", unit: "frames it lasts", from: 1, to: 6, decimals: 0 }
                    ]
                    var more = [
                        { key: "shakeSpeed", label: "Shake speed", unit: "shakes a second: low rumbles, high jolts", from: 4, to: 60, decimals: 0 },
                        { key: "shakeTurn", label: "Shake turn", unit: "degrees it rolls", from: 0, to: 6, decimals: 1 },
                        { key: "delay", label: "Delay", unit: "seconds after the hit", from: -0.5, to: 1, decimals: 2 }
                    ]
                    return root.showMore ? basic.concat(more) : basic
                }
                delegate: Column {
                    id: slot
                    required property var modelData
                    width: column.width
                    spacing: 2
                    property real value: root.impact[modelData.key] !== undefined ? root.impact[modelData.key] : 0
                    function apply(v) {
                        slot.value = slot.modelData.decimals === 0 ? Math.round(v) : Number(v.toFixed(slot.modelData.decimals + 1))
                        app.setImpactNumber(slot.modelData.key, slot.value)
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

            // The flash: its colour and where it goes.
            Column {
                visible: (root.impact.flash || 0) > 0
                width: parent.width
                spacing: 6
                ControlHeader {
                    width: parent.width
                    label: "Flash color"
                }
                Row {
                    spacing: 6
                    Repeater {
                        model: ["#ffffff", "#000000", "#fff1b0", "#ff5a3c", "#7fd4ff", "#c38bff"]
                        delegate: Rectangle {
                            required property string modelData
                            width: theme.controlHeight
                            height: theme.controlHeight
                            radius: 5
                            color: modelData
                            readonly property bool chosen: root.impact.flashColor !== undefined &&
                                                           Qt.colorEqual(root.impact.flashColor, modelData)
                            border.width: chosen ? 2 : 1
                            border.color: chosen ? theme.accent : theme.line
                            MouseArea {
                                anchors.fill: parent
                                onClicked: app.setImpactColor(parent.modelData)
                            }
                        }
                    }
                }
                Flow {
                    width: parent.width
                    spacing: 6
                    VButton {
                        text: "Behind the effect"
                        checked: root.place === "behind"
                        tip: "The background flashes and the effect stands out against it, as in an anime impact frame."
                        onClicked: { root.place = "behind"; app.setImpactChoice("flashPlace", "behind") }
                    }
                    VButton {
                        text: "Over everything"
                        checked: root.place === "over"
                        onClicked: { root.place = "over"; app.setImpactChoice("flashPlace", "over") }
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
