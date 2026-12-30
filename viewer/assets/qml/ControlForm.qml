import QtQuick
import QtQuick.Controls
import "components"

Item {
    id: form
    required property var contentView
    property bool hasPAGFile: (contentView && contentView.viewModel.filePath !== "")
    property bool hasAnimation: (contentView && contentView.viewModel.hasAnimation)
    property bool isSeekable: (contentView && contentView.viewModel.isSeekable)
    property bool canSeek: hasPAGFile && hasAnimation && isSeekable

    property bool updateAvailable: false

    property bool lastPlayStatusIsPlaying: false

    property int sliderHeight: 12

    property int controlFormHeight: 76

    property int hoveredMarkerIndex: -1

    property var progressMarkers: contentView && contentView.viewModel ? contentView.viewModel.markers : []

    property var hoveredMarker: {
        if (hoveredMarkerIndex < 0 || hoveredMarkerIndex >= progressMarkers.length) {
            return null;
        }
        return progressMarkers[hoveredMarkerIndex];
    }

    property alias progressSlider: progressSlider

    property alias updateButton: updateButton

    property alias panelsButton: panelsButton

    property alias backgroundButton: backgroundButton

    property alias timeDisplayedText: timeDisplayedText

    property alias currentFrameText: currentFrameText

    property alias totalFrameText: totalFrameText

    PAGRectangle {
        height: controlFormHeight
        color: "#20202A"
        anchors.fill: parent
        radius: 5
        leftTopRadius: false
        rightTopRadius: false
        rightBottomRadius: !panelsButton.checked
    }
    Slider {
        id: progressSlider
        height: sliderHeight
        z: 1
        padding: 0
        anchors.top: parent.top
        anchors.topMargin: -4
        anchors.left: parent.left
        anchors.leftMargin: 0
        anchors.right: parent.right
        anchors.rightMargin: 0
        visible: hasAnimation && isSeekable
        enabled: canSeek
        background: Rectangle {
            x: progressSlider.leftPadding
            y: progressSlider.topPadding + progressSlider.availableHeight / 2 - height / 2
            implicitWidth: 200
            implicitHeight: 4
            width: progressSlider.availableWidth
            height: implicitHeight
            radius: 0
            color: "#7D7D7D"

            Rectangle {
                width: progressSlider.visualPosition * parent.width
                height: parent.height
                color: "#448EF9"
                radius: 0
            }
        }
        handle: Rectangle {
            x: progressSlider.leftPadding + progressSlider.visualPosition * (progressSlider.availableWidth - width)
            y: progressSlider.topPadding + progressSlider.availableHeight / 2 - height / 2
            implicitWidth: 12
            implicitHeight: 12
            radius: 12
            color: progressSlider.pressed ? "#f0f0f0" : "#f6f6f6"
            border.color: "#bdbebf"
        }
    }
    Item {
        id: markerOverlay
        z: 2
        x: progressSlider.leftPadding
        y: progressSlider.topPadding + progressSlider.availableHeight / 2 - height / 2
        width: progressSlider.availableWidth
        height: 12
        visible: progressSlider.visible
        enabled: progressSlider.enabled

        Repeater {
            model: form.progressMarkers
            delegate: Item {
                id: markerHitArea
                required property var modelData
                required property int index
                width: 16
                height: 18
                x: Math.max(0, Math.min(markerOverlay.width, modelData.progress * markerOverlay.width)) - width / 2
                y: -3

                Rectangle {
                    width: form.hoveredMarkerIndex === markerHitArea.index ? 3 : 2
                    height: 10
                    radius: 1
                    anchors.centerIn: parent
                    color: form.hoveredMarkerIndex === markerHitArea.index ? "#FFFFFF" : "#FFC857"
                }

                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton
                    cursorShape: Qt.PointingHandCursor
                    onEntered: {
                        form.hoveredMarkerIndex = markerHitArea.index;
                    }
                    onExited: {
                        if (form.hoveredMarkerIndex === markerHitArea.index) {
                            form.hoveredMarkerIndex = -1;
                        }
                    }
                    onClicked: {
                        if (contentView && contentView.viewModel) {
                            contentView.viewModel.progress = markerHitArea.modelData.progress;
                        }
                    }
                }
            }
        }
    }
    Rectangle {
        id: markerTooltip
        z: 10
        visible: form.hoveredMarker !== null
        width: Math.min(320, markerTooltipComment.implicitWidth + 24)
        height: markerTooltipContent.implicitHeight + 16
        radius: 6
        color: "#F020202A"
        border.color: "#40FFFFFF"
        border.width: 1
        x: {
            if (form.hoveredMarker === null) {
                return 0;
            }
            var markerX = Math.max(0, Math.min(progressSlider.availableWidth,
                                               form.hoveredMarker.progress * progressSlider.availableWidth));
            return Math.max(4, Math.min(form.width - width - 4, markerX - width / 2));
        }
        y: -height - 8

        Column {
            id: markerTooltipContent
            x: 12
            y: 8
            spacing: 2

            Text {
                id: markerTooltipComment
                width: Math.min(296, implicitWidth)
                text: form.hoveredMarker !== null
                      ? (form.hoveredMarker.comment !== "" ? form.hoveredMarker.comment : qsTr("No comment"))
                      : ""
                color: "#FFFFFF"
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
            Text {
                visible: form.hoveredMarker !== null
                text: form.hoveredMarker !== null ? form.hoveredMarker.startTimeText : ""
                color: "#A8FFFFFF"
                font.pixelSize: 10
            }
        }
    }
    Row {
        z: 1
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter

        Row {
            id: leftControls
            spacing: 8
            width: implicitWidth

            /* Space Holder */
            Item {
                width: 10
                height: 1
            }
            Button {
                id: playButton
                width: 48
                height: 48
                enabled: hasPAGFile && hasAnimation
                focusPolicy: Qt.NoFocus
                flat: true
                display: AbstractButton.IconOnly
                opacity: enabled ? (pressed ? 1 : hovered ? 0.9 : 0.8) : 0.3
                background: Image {
                    source: ((contentView && contentView.viewModel.isPlaying) || form.lastPlayStatusIsPlaying) ? "qrc:/images/pause.png" : "qrc:/images/play.png"
                }
                onClicked: {
                    if (contentView) {
                        contentView.viewModel.isPlaying = !contentView.viewModel.isPlaying;
                    }
                }
            }
            Button {
                id: previousButton
                width: 24
                height: 20
                enabled: canSeek
                focusPolicy: Qt.NoFocus
                display: AbstractButton.IconOnly
                flat: true
                anchors.verticalCenter: parent.verticalCenter
                opacity: enabled ? (pressed ? 1 : hovered ? 0.9 : 0.8) : 0.3
                background: Image {
                    source: "qrc:/images/previous.png"
                }
                onPressAndHold: {
                    if (contentView) {
                        contentView.viewModel.previousFrame();
                    }
                    longPressPreTimer.start();
                }
                onReleased: {
                    longPressPreTimer.stop();
                }
                onClicked: {
                    if (contentView) {
                        contentView.viewModel.previousFrame();
                    }
                }

                Timer {
                    id: longPressPreTimer
                    interval: 60
                    repeat: true
                    running: false
                    onTriggered: {
                        if (contentView) {
                            contentView.viewModel.previousFrame();
                        }
                    }
                }
            }
            Button {
                id: nextButton
                width: 24
                height: 20
                enabled: canSeek
                focusPolicy: Qt.NoFocus
                display: AbstractButton.IconOnly
                flat: true
                anchors.verticalCenter: parent.verticalCenter
                opacity: enabled ? (pressed ? 1 : hovered ? 0.9 : 0.8) : 0.3
                background: Image {
                    source: "qrc:/images/next.png"
                }
                onPressAndHold: {
                    if (contentView) {
                        contentView.viewModel.nextFrame();
                    }
                    longPressNextTimer.start();
                }
                onReleased: {
                    longPressNextTimer.stop();
                }
                onClicked: {
                    if (contentView) {
                        contentView.viewModel.nextFrame();
                    }
                }

                Timer {
                    id: longPressNextTimer
                    interval: 60
                    repeat: true
                    running: false
                    onTriggered: {
                        if (contentView) {
                            contentView.viewModel.nextFrame();
                        }
                    }
                }
            }
            Text {
                id: timeDisplayedText
                color: "#ffffff"
                visible: hasPAGFile && isSeekable
                text: qsTr("00:00")
                font.pixelSize: 12
                anchors.verticalCenterOffset: 1
                anchors.verticalCenter: parent.verticalCenter
            }
            Row {
                spacing: 2
                visible: hasPAGFile && isSeekable
                anchors.verticalCenterOffset: 1
                anchors.verticalCenter: parent.verticalCenter

                Text {
                    id: currentFrameText
                    color: "#ffffff"
                    text: qsTr("0")
                    font.pixelSize: 12
                }
                Text {
                    id: frameSeparator
                    color: "#EEEEEE"
                    text: qsTr("/")
                    font.pixelSize: 12
                }
                Text {
                    id: totalFrameText
                    color: "#ffffff"
                    text: qsTr("0")
                    font.pixelSize: 12
                }
            }
        }
        /* Space Holder */
        Item {
            id: centerSpace
            width: parent.width - leftControls.width - rightControls.width
            height: parent.height
        }
        Row {
            id: rightControls
            spacing: 2

            CheckBox {
                id: updateButton
                width: 44
                height: 44
                enabled: updateAvailable
                visible: updateAvailable
                focusPolicy: Qt.NoFocus
                opacity: mouseArea.pressed ? 0.5 : 1.0
                indicator: Image {
                    width: 44
                    height: 44
                    source: "qrc:/images/update-red.png"
                }

                MouseArea {
                    id: mouseArea
                    property bool entered: false
                    hoverEnabled: true
                    anchors.fill: parent
                    onClicked: {
                        updateButton.click();
                    }
                    onEntered: {
                        entered = true;
                    }
                    onExited: {
                        entered = false;
                    }

                    ToolTip {
                        visible: parent.entered
                        text: qsTr("Discover a new version, click to update")
                    }
                }
            }
            CheckBox {
                id: backgroundButton
                width: 44
                height: 44
                enabled: hasPAGFile
                focusPolicy: Qt.NoFocus
                anchors.verticalCenterOffset: 0
                anchors.verticalCenter: parent.verticalCenter
                indicator: Image {
                    width: 44
                    height: 44
                    source: backgroundButton.checked ? "qrc:/images/background-on.png" : "qrc:/images/background-off.png"
                }
            }
            CheckBox {
                id: panelsButton
                width: 44
                height: 44
                enabled: hasPAGFile
                focusPolicy: Qt.NoFocus
                indicator: Image {
                    width: 44
                    height: 44
                    source: panelsButton.checked ? "qrc:/images/panels-on.png" : "qrc:/images/panels-off.png"
                }
            }

            /* Space Holder */
            Item {
                width: 18
                height: 1
            }
        }
    }
}
