import QtQuick
import QtQuick.Effects
import QtQuick.Window

Item {
    id: root
    required property url source
    // How blurred, 0 (sharp) to 1 (Couch's strongest). A change re-blurs
    // the picture once; nothing runs between changes.
    property real blur: 1
    onBlurChanged: if (current && current.reblur) current.reblur()
    property Item current: null
    property Item incoming: null

    function load() {
        if (incoming) {
            incoming.destroy()
            incoming = null
        }
        if (current && current.url === source)
            return
        if (source.toString() === "") {
            if (current) {
                current.retiring = true
                current = null
            }
            return
        }
        incoming = frame.createObject(root, { url: source })
    }

    function present(item) {
        if (incoming !== item)
            return
        // Leave the previous image opaque underneath during the fade, so
        // a change doesn't briefly reveal the home gradient between images.
        item.previous = current
        if (current)
            current.z = 0
        current = item
        incoming = null
        item.z = 1
        item.reveal()
    }

    onSourceChanged: if (completed) load()
    property bool completed: false
    Component.onCompleted: {
        completed = true
        load()
    }

    Component {
        id: frame

        Item {
            id: frameItem
            anchors.fill: parent
            required property url url
            property Item previous: null
            property bool retiring: false
            property bool revealed: false
            readonly property bool software: GraphicsInfo.api === GraphicsInfo.Software
            // The software scene graph cannot run shaders. Its smooth,
            // thumbnail-sized image supplies a low-cost blur approximation.
            Item {
                id: imageSource
                anchors.fill: parent
                clip: true
                visible: frameItem.software && frameItem.revealed

                Image {
                    id: image
                    readonly property real cover: implicitWidth > 0 && implicitHeight > 0
                        ? Math.max(imageSource.width / implicitWidth, imageSource.height / implicitHeight) : 0
                    anchors.centerIn: parent
                    width: implicitWidth * cover
                    height: implicitHeight * cover
                    source: imageSource.width > 0 && imageSource.height > 0 ? frameItem.url : ""
                    asynchronous: true
                    cache: false
                    // Crop after decoding so wide or tall files still fit
                    // within the display-sized decode limit.
                    sourceSize: frameItem.software ? Qt.size(32, 32)
                        : Qt.size(Math.round(imageSource.width * Screen.devicePixelRatio),
                                  Math.round(imageSource.height * Screen.devicePixelRatio))
                    onStatusChanged: {
                        if (status === Image.Ready) {
                            if (frameItem.software)
                                root.present(frameItem)
                            else
                                snapshot.scheduleUpdate()
                        } else if (status === Image.Error && root.incoming === frameItem) {
                            root.incoming = null
                            frameItem.destroy()
                        }
                    }
                }
            }

            MultiEffect {
                id: blurred
                anchors.fill: parent
                visible: !frameItem.software
                source: frameItem.software ? null : imageSource
                autoPaddingEnabled: false
                blurEnabled: root.blur > 0
                blur: root.blur
                blurMax: 64
                blurMultiplier: 1.5
            }

            ShaderEffectSource {
                id: snapshot
                anchors.fill: parent
                sourceItem: frameItem.software ? null : blurred
                // The fade and the rest of the UI sample a frozen texture.
                // Only a new image or a screen resize requires another blur.
                hideSource: true
                opacity: frameItem.revealed ? 1 : 0.001
                live: false
                onScheduledUpdateCompleted: if (image.status === Image.Ready) root.present(frameItem)
            }

            Rectangle {
                anchors.fill: parent
                visible: frameItem.revealed
                color: theme.background
                opacity: 0.6
            }

            function reblur() {
                if (!software && image.status === Image.Ready)
                    snapshot.scheduleUpdate()
            }

            function reveal() {
                opacity = 0
                revealed = true
                fade.to = 1
                fade.start()
            }

            onRetiringChanged: if (retiring) {
                fade.stop()
                fade.to = 0
                fade.start()
            }

            NumberAnimation on opacity {
                id: fade
                running: false
                duration: theme.motion ? 400 : 0
                easing.type: Easing.OutCubic
                onFinished: {
                    if (frameItem.previous) {
                        frameItem.previous.destroy()
                        frameItem.previous = null
                    }
                    if (frameItem.retiring)
                        frameItem.destroy()
                }
            }
        }
    }
}
