import QtQuick
import QtQuick.Controls

// The guide: its topics, and one of them. / finds words in all of them.
Panel {
    id: page
    objectName: "guide"
    property var topics: []
    property color accent: "orange"
    property string glyphs: "monospace"
    property int topic: -1      // -1: the list
    property int pick: 0
    property string words: ""
    // The topics holding what was typed, each with the line that holds it.
    readonly property var found: topics.map((t, i) => {
        const w = words.trim().toLowerCase()
        if (w === "")
            return { at: i, name: t.name, addon: t.addon, line: "" }
        const line = t.text.split("\n").find(l => l.toLowerCase().indexOf(w) >= 0)
        return line === undefined ? null : { at: i, name: t.name, addon: t.addon, line: line }
    }).filter(t => t !== null)

    function show(i) { topic = i; scroll.contentY = 0; body.forceActiveFocus() }
    function back() { topic = -1; scroll.contentY = 0; body.forceActiveFocus() }
    function search() { topic = -1; field.input.forceActiveFocus() }
    function move(by) {
        if (topic >= 0)
            scroll.contentY = Math.max(0, Math.min(scroll.contentHeight - scroll.height, scroll.contentY + by * 60))
        else if (found.length > 0)
            pick = Math.max(0, Math.min(found.length - 1, pick + by))
    }
    function open_() { if (topic < 0 && found[pick]) show(found[pick].at) }
    onFoundChanged: pick = 0
    onOpened: body.forceActiveFocus()
    onClosed: { words = ""; field.input.text = ""; topic = -1; pick = 0 }

    contentItem: Item {
        id: body
        focus: true
        Keys.onPressed: event => {
            const k = event.key
            if (k === Qt.Key_Down || k === Qt.Key_J) page.move(1)
            else if (k === Qt.Key_Up || k === Qt.Key_K) page.move(-1)
            else if (k === Qt.Key_Return || k === Qt.Key_Enter || k === Qt.Key_Right || k === Qt.Key_L) page.open_()
            else if (k === Qt.Key_Backspace || k === Qt.Key_Left || k === Qt.Key_H) page.back()
            else if (k === Qt.Key_Slash) page.search()
            else return
            event.accepted = true
        }

        Text {
            id: title
            textFormat: Text.PlainText
            text: page.topic < 0 ? qsTr("Guide") : "←  " + qsTr("Guide")
            color: page.topic < 0 ? page.pal.ink : page.pal.dim
            font.pixelSize: page.topic < 0 ? 14 : 12
            font.weight: Font.Medium
            MouseArea { anchors.fill: parent; anchors.margins: -8; enabled: page.topic >= 0; cursorShape: Qt.PointingHandCursor; onClicked: page.back() }
        }
        Field {
            id: field
            objectName: "guideSearch"
            visible: page.topic < 0
            anchors { top: title.bottom; left: parent.left; right: parent.right; topMargin: 10 }
            height: visible ? 34 : 0
            pal: page.pal
            placeholder: qsTr("Find in the guide ( / )")
            input.onTextChanged: page.words = input.text
            input.onAccepted: page.open_()
            input.Keys.onDownPressed: body.forceActiveFocus()
        }
        Text {
            id: heading
            textFormat: Text.PlainText
            visible: page.topic >= 0
            anchors { top: title.bottom; left: parent.left; right: parent.right; topMargin: 10 }
            text: page.topic < 0 ? "" : page.topics[page.topic].name
            color: page.accent
            wrapMode: Text.Wrap
            font.pixelSize: 14
            font.weight: Font.Medium
        }
        Flickable {
            id: scroll
            anchors { top: page.topic < 0 ? field.bottom : heading.bottom; bottom: hint.top; left: parent.left; right: parent.right; topMargin: 8; bottomMargin: 8 }
            clip: true
            contentHeight: column.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: scroll.contentHeight > scroll.height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded }
            Column {
                id: column
                width: scroll.width - 10
                spacing: page.topic < 0 ? 0 : 9
                Text {
                    textFormat: Text.PlainText
                    visible: page.topic < 0 && page.found.length === 0
                    text: qsTr("Nothing in the guide has that")
                    color: page.pal.dim
                    font.pixelSize: 12
                    padding: 12
                }
                Repeater {
                    model: page.topic < 0 ? page.found : []
                    delegate: Column {
                        required property var modelData
                        required property int index
                        width: column.width
                        Text {
                            textFormat: Text.PlainText
                            visible: modelData.addon !== "" && (index === 0 || page.found[index - 1].addon === "")
                            text: qsTr("Add-ons")
                            color: page.pal.dim
                            font.pixelSize: 11
                            topPadding: 12
                            bottomPadding: 4
                        }
                        Rectangle {
                            objectName: "guideTopic"
                            width: parent.width
                            height: modelData.line === "" ? 40 : 52
                            radius: Math.min(5, page.corner)
                            color: index === page.pick ? page.pal.bg2 : "transparent"
                            Rectangle { visible: index === page.pick; width: 2; height: parent.height; color: page.accent }
                            Column {
                                anchors { left: parent.left; right: parent.right; leftMargin: 14; rightMargin: 24; verticalCenter: parent.verticalCenter }
                                spacing: 2
                                Text { textFormat: Text.PlainText; width: parent.width; elide: Text.ElideRight; text: modelData.name; color: page.pal.ink; font.pixelSize: 13 }
                                Text { textFormat: Text.PlainText; visible: modelData.line !== ""; width: parent.width; elide: Text.ElideRight; text: modelData.line; color: page.pal.dim; font.pixelSize: 11 }
                            }
                            Text { textFormat: Text.PlainText; anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter } text: "›"; color: page.pal.dim; font.pixelSize: 15 }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: page.show(modelData.at) }
                        }
                    }
                }
                Repeater {
                    model: page.topic < 0 ? [] : page.topics[page.topic].blocks
                    delegate: Item {
                        required property var modelData
                        readonly property bool row: modelData.t === undefined
                        width: column.width
                        height: row ? Math.max(key.implicitHeight, does.implicitHeight) : said.implicitHeight
                        // Built in with the app, never from outside: safe as Markdown.
                        Text { id: said; visible: !parent.row; width: parent.width; wrapMode: Text.Wrap; textFormat: Text.MarkdownText; text: modelData.t || ""; color: page.pal.ink; font.pixelSize: 12 }
                        Text { id: key; textFormat: Text.PlainText; visible: parent.row; width: Math.min(120, parent.width * 0.32); wrapMode: Text.Wrap; text: modelData.k || ""; color: page.accent; font.family: page.glyphs; font.pixelSize: 12 }
                        Text { id: does; textFormat: Text.PlainText; visible: parent.row; x: key.width + 14; width: parent.width - x; wrapMode: Text.Wrap; text: modelData.a || ""; color: page.pal.ink; font.pixelSize: 12 }
                    }
                }
            }
        }
        Text {
            id: hint
            textFormat: Text.PlainText
            anchors { bottom: parent.bottom; left: parent.left; right: parent.right }
            wrapMode: Text.Wrap
            text: page.topic < 0 ? qsTr("↑ ↓ choose · Enter open · / search · Esc close") : qsTr("↑ ↓ scroll · Backspace topics · Esc close")
            color: page.pal.dim
            font.pixelSize: 10
        }
    }
}
