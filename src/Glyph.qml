import QtQuick
import QtQuick.Controls

// One of Couch's icons as a glyph of the theme's Nerd Font, the way
// Omarchy's own bar and panels draw theirs: it follows the theme's font and
// colors live, and stays sharp at any size.
Label {
    id: root
    property string name
    property real size: 24
    text: name ? theme.glyph(name) : ""
    textFormat: Text.PlainText
    font.family: theme.fontFamily
    font.pixelSize: Math.round(size)
    color: theme.foreground
    horizontalAlignment: Text.AlignHCenter
    verticalAlignment: Text.AlignVCenter

    // Nerd Font icons are drawn wider and higher than the space they claim,
    // so centering the text leaves the picture off to one side. Centre what
    // is actually drawn instead, by its ink.
    TextMetrics {
        id: ink
        font: root.font
        text: root.text
    }
    transform: Translate {
        x: root.text === "" ? 0
           : root.width / 2 - ((root.width - ink.advanceWidth) / 2 + ink.tightBoundingRect.x + ink.tightBoundingRect.width / 2)
        y: root.text === "" ? 0
           : root.height / 2 - (root.baselineOffset + ink.tightBoundingRect.y + ink.tightBoundingRect.height / 2)
    }
}
