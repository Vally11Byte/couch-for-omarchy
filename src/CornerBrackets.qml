import QtQuick
import Couch

// A bracket in each corner of the picture, where the edge margin puts it. All
// four have to show whole on the TV: one that is cut off, or missing, says the
// TV crops the picture there. Fills its parent.
Item {
    id: root
    anchors.fill: parent
    readonly property real arm: height * 0.06
    readonly property real thick: Math.max(4, height / 120)
    Repeater {
        // Built only while they show, like the screens they are part of.
        model: root.visible ? 4 : 0
        delegate: Item {
            required property int index
            readonly property bool atRight: index % 2 === 1
            readonly property bool atBottom: index >= 2
            width: root.arm; height: root.arm
            x: atRight ? root.width - width : 0
            y: atBottom ? root.height - height : 0
            Rectangle { width: root.arm; height: root.thick; radius: theme.radius; color: theme.accent
                        y: parent.atBottom ? parent.height - height : 0 }
            Rectangle { width: root.thick; height: root.arm; radius: theme.radius; color: theme.accent
                        x: parent.atRight ? parent.width - width : 0 }
        }
    }
}
