import QtQuick
import QtQuick.Controls

// Where you are, as one pill: the home's numbered sections, a sheet's tabs,
// the steps of a setup, or a folder path. The current entry sits in an
// inner pill in the accent; compact pills show the others as glyphs only.
// Each item is { glyph, label }.
Rectangle {
    id: root
    property real unit: 10
    property var items: []
    property int current: 0
    // "sections" and "steps" number their entries; "tabs" and "path" do not.
    property string mode: "sections"
    property bool compact: mode === "sections"
    // The controller is on the pill itself: a ring marks the current entry.
    property bool focused: false
    // Off for a pill that only shows where you are.
    property bool interactive: true
    signal picked(int index)
    function ms(value) { return theme.motion ? value : 0 }

    readonly property bool numbered: mode === "sections" || mode === "steps"
    implicitHeight: unit * 6.3
    // The current entry sits the same distance from every edge.
    readonly property real inset: (implicitHeight - unit * 4.6) / 2
    implicitWidth: line.implicitWidth + 2 * inset
    // Pills are fully round, as in Omarchy's shell; square only when
    // Hyprland's rounding is off.
    radius: theme.radius > 0 ? height / 2 : 0
    color: theme.panel
    border.color: theme.panelBorder
    border.width: theme.borderWidth

    Row {
        id: line
        anchors.verticalCenter: parent.verticalCenter
        x: root.inset
        spacing: root.unit * 0.4

        Repeater {
            model: root.items
            delegate: Rectangle {
                id: entry
                required property int index
                required property var modelData
                readonly property bool isCurrent: index === root.current
                readonly property bool full: isCurrent || !root.compact
                height: root.unit * 4.6
                width: content.implicitWidth + root.unit * (full ? 4 : 3)
                radius: theme.radius > 0 ? height / 2 : 0
                color: isCurrent ? theme.accent : "transparent"
                Behavior on color { ColorAnimation { duration: root.ms(160) } }

                // On the pill: a thin gap in the pill's color, then a ring in
                // the foreground.
                Rectangle {
                    readonly property real gap: Math.max(2, theme.borderWidth)
                    anchors.fill: parent
                    anchors.margins: -2 * gap
                    visible: entry.isCurrent && root.focused
                    radius: theme.radius > 0 ? height / 2 : 0
                    color: "transparent"
                    border.color: theme.foreground
                    border.width: gap
                }

                Row {
                    id: content
                    anchors.centerIn: parent
                    spacing: root.unit * 0.9
                    readonly property color ink: entry.isCurrent ? theme.accentForeground : theme.textMuted
                    Label {
                        visible: root.numbered && entry.full
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.mode === "path" ? "" : String(entry.index + 1)
                        color: entry.isCurrent ? theme.accentForeground : theme.textFaint
                        font.pixelSize: Math.round(root.unit * 2.2)
                        font.weight: Font.ExtraBold
                    }
                    Label {
                        // A compact pill shows the others as glyphs; the
                        // current one has its number and name instead.
                        visible: !!entry.modelData.glyph && !entry.full
                        anchors.verticalCenter: parent.verticalCenter
                        text: entry.modelData.glyph ? theme.glyph(entry.modelData.glyph) : ""
                        textFormat: Text.PlainText
                        font.family: theme.fontFamily
                        font.pixelSize: Math.round(root.unit * 2.6)
                        color: content.ink
                    }
                    Label {
                        visible: entry.full
                        anchors.verticalCenter: parent.verticalCenter
                        text: (root.mode === "path" && entry.index > 0 ? "›  " : "") + (entry.modelData.label || "")
                        textFormat: Text.PlainText
                        color: entry.isCurrent ? theme.accentForeground : theme.textMuted
                        font.pixelSize: Math.round(root.unit * 2.2)
                        font.weight: entry.isCurrent ? Font.ExtraBold : Font.Medium
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    enabled: root.interactive
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.picked(entry.index)
                }
            }
        }
    }
}
