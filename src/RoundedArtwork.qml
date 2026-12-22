import QtQuick
import QtQuick.Effects

Image {
    id: artwork
    property real radius: theme.radius
    fillMode: Image.PreserveAspectCrop
    clip: true

    // Item.clip crops to a rectangle. Mask the painted image so full-bleed
    // artwork follows the same corner as the containing card.
    layer.enabled: visible && status === Image.Ready && radius > 0 && GraphicsInfo.api !== GraphicsInfo.Software
    layer.effect: MultiEffect {
        maskEnabled: true
        maskSource: cornerMask
        autoPaddingEnabled: false
    }

    Rectangle {
        id: cornerMask
        anchors.fill: parent
        visible: false
        radius: artwork.radius
        layer.enabled: artwork.layer.enabled
    }
}
