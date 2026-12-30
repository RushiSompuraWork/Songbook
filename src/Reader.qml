import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import "ui" as Ui

// The book reader, laid out as songbook-shell's: only the text at rest, in a
// calm column; Tab shows a strip of icons above and a bar below; panels open
// over a near-solid veil. The keys are songbook-shell's: Space reads aloud,
// ← → turn pages, ↑ ↓ move the reading a sentence, C chapters, V voice,
// G page or scroll, + − text size, Esc closes. Beyond it: / search, M and B
// bookmarks, [ ] reading speed, Z sleep timer, O display.
Rectangle {
    id: reader
    objectName: "reader"
    color: pageBg
    Behavior on color { ColorAnimation { duration: 200 } }
    focus: true

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    Tones { id: pal }
    readonly property alias colours: pal
    FontLoader { id: iconFont; source: "qrc:/fonts/songbook-icons.ttf" }
    readonly property string glyphs: iconFont.status === FontLoader.Ready ? iconFont.font.family : "monospace"

    // Tab (or I) shows the controls above and below the text.
    property bool chrome: false

    // The user's choices, kept between visits.
    property int textSize: prefs.value("reader/font", 19)
    property real lineHeight: prefs.value("reader/lineHeight", 1.5)
    property int columnWidth: prefs.value("reader/width", 680)
    property bool pageMode: prefs.value("reader/pageMode", false) === true || prefs.value("reader/pageMode", false) === "true"
    // The typeface, and the page: the user's theme's, or paper, sepia or night.
    readonly property var typefaces: ["sans", "serif", "mono"]
    readonly property var pages: ["theme", "paper", "sepia", "night"]
    property string typeface: typefaces.indexOf(String(prefs.value("reader/typeface", "sans"))) >= 0 ? String(prefs.value("reader/typeface", "sans")) : "sans"
    property string page: pages.indexOf(String(prefs.value("reader/page", "theme"))) >= 0 ? String(prefs.value("reader/page", "theme")) : "theme"
    readonly property string textFamily: typeface === "serif" ? "serif" : typeface === "mono" ? "monospace" : Qt.application.font.family
    readonly property color pageBg: page === "paper" ? "#f6f3ec" : page === "sepia" ? "#f1e5cb" : page === "night" ? "#000000" : pal.bg
    readonly property color pageInk: page === "paper" ? "#2b2a28" : page === "sepia" ? "#45372a" : page === "night" ? "#9a9a9a" : pal.ink
    function nameOfTypeface(t) { return t === "serif" ? qsTr("Serif") : t === "mono" ? qsTr("Mono") : qsTr("Sans") }
    function nameOfPage(p) { return p === "paper" ? qsTr("Paper") : p === "sepia" ? qsTr("Sepia") : p === "night" ? qsTr("Night") : qsTr("Your theme") }
    function keep() {
        prefs.setValue("reader/typeface", typeface)
        prefs.setValue("reader/page", page)
        prefs.setValue("reader/font", textSize)
        prefs.setValue("reader/lineHeight", lineHeight)
        prefs.setValue("reader/width", columnWidth)
        prefs.setValue("reader/pageMode", pageMode)
    }

    // A short word in the corner (a voice came, the speed changed…).
    property string noticeText: ""
    function notify(text) {
        noticeText = text
        noticeTimer.restart()
    }

    // The paragraph a page shows first: what a place is saved as.
    function topBlock() {
        const i = list.indexAt(list.width / 2, list.contentY + 2)
        return i < 0 ? Math.max(0, list.count - 1) : i
    }
    // How far through this chapter, and the whole book (0..1).
    function chapterRead() { return books.blocks.length > 0 ? topBlock() / books.blocks.length : 0 }
    function bookRead() {
        const n = books.chapters.length
        return n > 0 ? Math.max(0, Math.min(1, (books.chapter + chapterRead()) / n)) : 0
    }
    function save() {
        if (readAloud.reading || resumeAt >= 0)
            books.savePlace(books.chapter, readAloud.reading ? readAloud.block : resumeAt,
                            readAloud.reading ? readAloud.sentence : resumeSentence, true)
        else
            books.savePlace(books.chapter, topBlock(), 0, false)
    }

    // Read aloud last time: the sentence it stopped at is shown, and Space
    // goes on from it.
    property int resumeAt: books.place.reading ? (books.place.block || 0) : -1
    property int resumeSentence: books.place.reading ? (books.place.sentence || 0) : 0
    // Reading aloud carries on in a chapter newly shown: from this paragraph
    // (-1: it doesn't), paused if it was.
    property int readOnFrom: -1
    property bool readOnPaused: false
    function readAloudToggle() {
        if (!readAloud.reading) {
            const from = resumeAt >= 0 ? resumeAt : topBlock()
            const sentence = resumeAt >= 0 ? resumeSentence : 0
            resumeAt = -1
            readAloud.start(books.blocks, from, sentence)
        } else if (readAloud.paused) {
            readAloud.resume()
        } else {
            readAloud.pause()
        }
    }
    // Go to a paragraph anywhere in the book, and light it up a moment so
    // the eye finds it.
    property int flash: -1
    Timer { id: flashOff; interval: 1800; onTriggered: reader.flash = -1 }
    function jumpTo(chapter, block) {
        if (chapter === books.chapter) {
            list.positionViewAtIndex(block, ListView.Beginning)
            // Reading aloud goes there too, else it pulls the page back.
            if (readAloud.reading) {
                const paused = readAloud.paused
                readAloud.start(books.blocks, block, 0)
                if (paused)
                    readAloud.pause()
            }
            saveSoon.restart()
        } else {
            showChapter(chapter, block)
        }
        flash = block
        flashOff.restart()
    }
    // A bookmark at the paragraph the page starts with, then a note for it.
    function markHere() {
        const id = books.addBookmark(books.chapter, topBlock(), "")
        if (id !== "") {
            marker.mark = id
            marker.open()
        }
    }

    // What a word means: the panel, and the dictionary asked.
    function lookUp(word) {
        meaning.open()
        meaning.ask(word)
    }

    // Read aloud from a paragraph chosen with the pointer.
    function readFrom(block) {
        menu.visible = false
        resumeAt = -1
        readAloud.start(books.blocks, block, 0)
    }
    function readAloudStop() {
        readAloud.stop()
        resumeAt = -1
        save()
    }
    // The paragraph being read is kept in sight: only when it leaves the
    // page does the page turn to it.
    function keepInSight(block) {
        const item = list.itemAtIndex(block)
        if (!item) {
            list.positionViewAtIndex(block, ListView.Beginning)
            return
        }
        const top = item.y - list.contentY
        if (top < 0 || top + item.height > list.height)
            turnTo(item.y)
    }
    Connections {
        target: readAloud
        function onPlaceChanged() {
            if (!readAloud.reading)
                return
            reader.keepInSight(readAloud.block)
            saveSoon.restart()
        }
        function onChapterEnded() {
            // The sleep timer, set to this chapter's end: here it stops.
            if (sleep.mode === "end") {
                sleep.fall()
                return
            }
            if (books.chapter + 1 < books.chapters.length) {
                reader.readOnFrom = 0
                reader.readOnPaused = false
                reader.showChapter(books.chapter + 1, 0)
            } else {
                reader.notify(qsTr("Finished the book"))
            }
        }
    }
    Timer { id: saveSoon; interval: 1200; onTriggered: reader.save() }
    Connections {
        target: readAloud
        function onNote(text) { reader.notify(text) }
    }

    // Where a newly shown chapter opens: a saved paragraph, or its top.
    property int openAt: 0
    Connections {
        target: books
        function onChapterChanged() {
            if (books.chapter < 0)
                return    // the book is closing, and this reader with it
            const at = reader.openAt
            reader.openAt = 0
            settle.at = at
            settle.restart()
        }
    }
    Timer {
        id: settle
        property int at: 0
        interval: 0
        onTriggered: {
                list.positionViewAtIndex(Math.min(settle.at, Math.max(0, list.count - 1)), ListView.Beginning)
                // Reading aloud goes on in it: the next chapter from its top,
                // or the one the user went to from where the user went.
                if (reader.readOnFrom >= 0) {
                    const from = reader.readOnFrom
                    reader.readOnFrom = -1
                    readAloud.start(books.blocks, from, 0)
                    if (reader.readOnPaused)
                        readAloud.pause()
                }
                reader.save()
        }
    }
    Component.onCompleted: {
        openAt = books.place.block || 0
        Qt.callLater(() => list.positionViewAtIndex(Math.min(openAt, Math.max(0, list.count - 1)), ListView.Beginning))
        Qt.callLater(() => { openAt = 0 })
        if (!win.quietBook)
            forceActiveFocus()
    }

    function pageStep() { return Math.max(120, list.height - textSize * 2) }
    function maxY() { return Math.max(0, list.contentHeight - list.height) + list.originY }
    function clampY(y) { return Math.max(list.originY, Math.min(y, maxY())) }
    // Scrolling: straight there.
    function scrollTo(y) {
        list.contentY = clampY(y)
        saveSoon.restart()
    }
    // A page turn: the page slides out sideways and the next slides in.
    function turnTo(y) {
        y = clampY(y)
        if (Math.abs(y - list.contentY) < 1)
            return
        turn.stop()
        shift.x = 0
        list.opacity = 1
        const forward = y >= list.contentY
        turn.away = (forward !== rightToLeft) ? -140 : 140
        turn.toY = y
        turn.start()
        saveSoon.restart()
    }

    function showChapter(index, at) {
        if (index < 0 || index >= books.chapters.length)
            return
        save()
        openAt = at || 0
        // Reading aloud moves with the user (it would read on in the old chapter).
        if (readAloud.reading) {
            readOnFrom = openAt
            readOnPaused = readAloud.paused
        }
        // The spot reading aloud stopped at was in the chapter left.
        resumeAt = -1
        books.showChapter(index)
    }
    function nextPage() {
        if (list.contentY >= maxY() - 2)
            showChapter(books.chapter + 1, 0)    // the chapter's end: the next one, from its top
        else
            turnTo(list.contentY + pageStep())
    }
    function prevPage() {
        if (list.contentY <= list.originY + 2)
            showChapter(books.chapter - 1, 0)
        else
            turnTo(list.contentY - pageStep())
    }
    function scrollBy(dy) {
        if (pageMode)
            dy > 0 ? nextPage() : prevPage()
        else
            scrollTo(list.contentY + dy)
    }
    function showContents() { chapters.open() }
    function togglePageMode() {
        pageMode = !pageMode
        keep()
    }
    function close() {
        save()
        keepTime()
        readAloud.stop()
        books.closeBook()
    }

    // Time spent with the book, for the books list: listening while it is
    // read aloud (the user's audiobook or a voice), else reading while the user is here
    // (a key or a scroll in the last two minutes); kept apart, every half
    // minute and when the book closes.
    property double lastTouch: Date.now()
    property int unkeptRead: 0
    property int unkeptListen: 0
    function touched() { lastTouch = Date.now() }
    function keepTime() {
        if (unkeptRead + unkeptListen > 0)
            books.noteTime(unkeptRead, unkeptListen)
        unkeptRead = 0
        unkeptListen = 0
    }
    Timer {
        interval: 5000
        repeat: true
        running: true
        onTriggered: {
            if (readAloud.reading && !readAloud.paused)
                reader.unkeptListen += 5
            else if (!win.quietBook && Date.now() - reader.lastTouch < 120000)
                reader.unkeptRead += 5
            if (reader.unkeptRead + reader.unkeptListen >= 30) {
                reader.save()
                reader.keepTime()
            }
        }
    }

    Keys.onPressed: event => {
        reader.touched()
        const k = event.key
        if (chapters.opened || display.opened || voicePicker.opened || finder.opened || marker.opened || marks.opened || meaning.opened)
            return
        if (menu.visible && k === Qt.Key_Escape) { menu.visible = false; event.accepted = true; return }
        if (k === Qt.Key_Escape || k === Qt.Key_Backspace || k === Qt.Key_Q) close()
        else if (k === Qt.Key_Tab || k === Qt.Key_I) chrome = !chrome
        else if (k === Qt.Key_Slash) finder.open()
        else if (k === Qt.Key_M) markHere()
        else if (k === Qt.Key_B) marks.open()
        else if (k === Qt.Key_W) { meaning.open(); meaning.ask("") }
        else if (k === Qt.Key_Z) sleep.cycle()
        else if (k === Qt.Key_BracketLeft) { readAloud.faster(-1); notify(qsTr("Reading at %1×").arg(readAloud.speed.toFixed(1))) }
        else if (k === Qt.Key_BracketRight) { readAloud.faster(1); notify(qsTr("Reading at %1×").arg(readAloud.speed.toFixed(1))) }
        else if (k === Qt.Key_Space || k === Qt.Key_R) readAloudToggle()
        else if (k === Qt.Key_S) readAloudStop()
        else if (k === Qt.Key_V) voicePicker.open()
        else if (readAloud.reading && k === Qt.Key_Down) readAloud.skip(1)
        else if (readAloud.reading && k === Qt.Key_Up) readAloud.skip(-1)
        else if (k === Qt.Key_Right || k === Qt.Key_PageDown) nextPage()
        else if (k === Qt.Key_Left || k === Qt.Key_PageUp) prevPage()
        else if (k === Qt.Key_J || k === Qt.Key_Down) scrollBy(textSize * 3)
        else if (k === Qt.Key_K || k === Qt.Key_Up) scrollBy(-textSize * 3)
        else if (k === Qt.Key_C) chapters.open()
        else if (k === Qt.Key_O) display.open()
        else if (k === Qt.Key_G) togglePageMode()
        else if (k === Qt.Key_Plus || k === Qt.Key_Equal) { textSize = Math.min(34, textSize + 1); keep() }
        else if (k === Qt.Key_Minus) { textSize = Math.max(12, textSize - 1); keep() }
        else if (k === Qt.Key_Home) scrollTo(list.originY)
        else if (k === Qt.Key_End) scrollTo(maxY())
        else return
        event.accepted = true
    }
    // The sleep timer, said when it is set (its minute ticks stay quiet).
    property string sleepMode: sleep.mode
    Connections {
        target: sleep
        function onFell() { reader.notify(qsTr("Sleep timer: paused")) }
        function onChanged() {
            if (sleep.mode === reader.sleepMode)
                return
            reader.sleepMode = sleep.mode
            reader.notify(sleep.mode === "off" ? qsTr("Sleep timer off")
                          : sleep.mode === "end" ? qsTr("Stops at this chapter's end")
                          : qsTr("Sleeps in %Ln min", "", sleep.minutesLeft))
        }
    }

    ListView {
        id: list
        objectName: "pages"
        anchors.fill: parent
        anchors.leftMargin: Math.max(26, (parent.width - reader.columnWidth) / 2)
        anchors.rightMargin: Math.max(26, (parent.width - reader.columnWidth) / 2)
        anchors.topMargin: 44
        anchors.bottomMargin: 44
        clip: true
        model: books.blocks
        spacing: Math.round(reader.textSize * 0.95)
        // A page at a time: no free scrolling; the wheel turns pages.
        interactive: !reader.pageMode
        boundsBehavior: Flickable.StopAtBounds
        flickDeceleration: 2500
        cacheBuffer: 4000
        onMovementEnded: saveSoon.restart()
        onContentYChanged: reader.touched()
        transform: Translate { id: shift }
        WheelHandler {
            enabled: reader.pageMode
            acceptedModifiers: Qt.NoModifier
            onWheel: event => event.angleDelta.y < 0 ? reader.nextPage() : reader.prevPage()
        }
        footer: Item { height: list.height / 3 }
        LayoutMirroring.enabled: reader.rightToLeft

        delegate: Text {
            id: paragraph
            required property string modelData
            required property int index
            // The sentence being read, or where it stopped, in the accent.
            readonly property int spoken: readAloud.reading && index === readAloud.block ? readAloud.sentence
                                          : !readAloud.reading && index === reader.resumeAt ? reader.resumeSentence : -1
            function escaped(t) { return t.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;") }
            width: ListView.view.width
            text: spoken < 0 ? modelData
                  : readAloud.sentencesOf(modelData).map((s, i) => i === spoken
                        ? "<font color=\"" + pal.accent + "\">" + escaped(s) + "</font>" : escaped(s)).join(" ")
            textFormat: spoken < 0 ? Text.PlainText : Text.StyledText
            // Found by a search or a bookmark: lit up a moment.
            Rectangle {
                anchors.fill: parent
                anchors.margins: -6
                z: -1
                radius: Math.min(4, theme.radius)
                color: pal.accent
                opacity: paragraph.index === reader.flash ? 0.16 : 0
                Behavior on opacity { NumberAnimation { duration: 400 } }
            }
            wrapMode: Text.WordWrap
            color: reader.pageInk
            font.family: reader.textFamily
            font.pixelSize: reader.textSize
            lineHeight: reader.lineHeight
            horizontalAlignment: Text.AlignLeft
            // A double click reads aloud from this paragraph; a right click
            // offers to.
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onDoubleClicked: reader.readFrom(paragraph.index)
                onPressed: mouse => {
                    if (mouse.button !== Qt.RightButton)
                        return
                    const p = mapToItem(reader, mouse.x, mouse.y)
                    menu.block = paragraph.index
                    menu.word = dictionary.clean(dictionary.wordAt(paragraph.modelData, paragraph.width, reader.textSize,
                                                                   reader.lineHeight, mouse.x, mouse.y))
                    menu.x = Math.max(8, Math.min(p.x, reader.width - menu.width - 8))
                    menu.y = Math.max(8, Math.min(p.y, reader.height - menu.height - 8))
                    menu.visible = true
                }
            }
        }
    }

    // The page turn: out sideways and faded, the jump, then in from the other side.
    SequentialAnimation {
        id: turn
        property real toY: 0
        property real away: -140
        ParallelAnimation {
            NumberAnimation { target: shift; property: "x"; to: turn.away; duration: 110; easing.type: Easing.InQuad }
            NumberAnimation { target: list; property: "opacity"; to: 0.1; duration: 110 }
        }
        ScriptAction { script: { list.contentY = turn.toY; shift.x = -turn.away } }
        ParallelAnimation {
            NumberAnimation { target: shift; property: "x"; to: 0; duration: 150; easing.type: Easing.OutQuad }
            NumberAnimation { target: list; property: "opacity"; to: 1; duration: 150 }
        }
    }

    // ── the icon strip above, shown with Tab, styled like the rail ──
    Rectangle {
        id: strip
        objectName: "readerStrip"
        visible: reader.chrome
        anchors { top: parent.top; left: parent.left; right: parent.right }
        height: 44
        color: pal.bg2
        z: 5
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: pal.line }
        LayoutMirroring.enabled: reader.rightToLeft
        LayoutMirroring.childrenInherit: true

        component RIc: Item {
            id: ric
            property int glyph: 0
            property string tip: ""
            property bool on: false
            signal hit()
            // Nine and Close: narrower in a small window, so none lands on another.
            width: Math.min(36, Math.floor((strip.width - 20 - 9 * 3 - closer.width) / 9))
            height: 36
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: 1
                width: parent.width * 0.5
                height: 2
                color: ric.on ? pal.accent : "transparent"
            }
            Text {
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: String.fromCharCode(ric.glyph)
                font.family: reader.glyphs
                font.pixelSize: 16
                color: ric.on ? pal.accent : (ricArea.containsMouse ? pal.ink : pal.dim)
            }
            Rectangle {
                visible: ricArea.containsMouse
                y: 40
                anchors.horizontalCenter: parent.horizontalCenter
                width: ricTip.implicitWidth + 16
                height: 22
                radius: Math.min(5, theme.radius)
                color: pal.bg
                border.color: pal.line
                z: 20
                Text { textFormat: Text.PlainText; id: ricTip; anchors.centerIn: parent; text: ric.tip; color: pal.ink; font.pixelSize: 11 }
            }
            MouseArea { id: ricArea; anchors.fill: parent; hoverEnabled: true; onClicked: ric.hit() }
        }

        Row {
            id: tools
            objectName: "readerTools"
            anchors { left: parent.left; verticalCenter: parent.verticalCenter; leftMargin: 10 }
            spacing: 3
            RIc {
                glyph: readAloud.reading && !readAloud.paused ? 0xf04c : 0xf04b
                tip: readAloud.reading ? (readAloud.paused ? qsTr("Resume") : qsTr("Pause")) : qsTr("Read aloud")
                on: readAloud.reading && !readAloud.paused
                onHit: reader.readAloudToggle()
            }
            RIc { glyph: 0xf04d; tip: qsTr("Stop"); onHit: reader.readAloudStop() }
            RIc { glyph: 0xf028; tip: qsTr("Voice & speed"); on: voicePicker.opened; onHit: voicePicker.open() }
            RIc { glyph: 0xf0ca; tip: qsTr("Chapters & progress"); on: chapters.opened; onHit: chapters.open() }
            RIc { glyph: 0xf031; tip: qsTr("Display"); on: display.opened; onHit: display.open() }
            RIc {
                glyph: reader.pageMode ? 0xf02d : 0xf0c9
                tip: reader.pageMode ? qsTr("Pages (g)") : qsTr("Scrolling (g)")
                on: reader.pageMode
                onHit: reader.togglePageMode()
            }
            RIc { glyph: 0xf002; tip: qsTr("Search the book (/)"); on: finder.opened; onHit: finder.open() }
            RIc { glyph: 0xf02e; tip: qsTr("Bookmarks (m, b)"); on: marks.opened; onHit: marks.open() }
            RIc { glyph: 0xf186; tip: qsTr("Sleep timer (z)"); on: sleep.mode !== "off"; onHit: sleep.cycle() }
        }
        Text {
            textFormat: Text.PlainText
            objectName: "bookTitle"
            anchors.centerIn: parent
            // In the middle, between the tools and Close; not at all when
            // there is no room for it there.
            width: Math.min(parent.width * 0.4, parent.width - 2 * (tools.width + 18))
            visible: width >= 60
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: books.title
            color: pal.dim
            font.pixelSize: 11
        }
        Ui.Button {
            id: closer
            objectName: "readerClose"
            anchors { right: parent.right; verticalCenter: parent.verticalCenter; rightMargin: 10 }
            height: 28
            framed: true
            corner: Math.min(5, theme.radius)
            pal: reader.colours
            text: qsTr("Close")
            onClicked: reader.close()
        }
    }

    // ── the bar below, shown with Tab: pages, read aloud, how far ──
    Rectangle {
        visible: reader.chrome
        anchors { bottom: parent.bottom; left: parent.left; right: parent.right }
        height: 44
        color: pal.bg
        z: 5
        Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: pal.line }
        LayoutMirroring.enabled: reader.rightToLeft
        LayoutMirroring.childrenInherit: true
        Text {
            textFormat: Text.PlainText
            id: prevGlyph
            anchors { left: parent.left; verticalCenter: parent.verticalCenter; leftMargin: 14 }
            text: String.fromCharCode(reader.rightToLeft ? 0xf054 : 0xf053)
            font.family: reader.glyphs
            font.pixelSize: 12
            color: prevArea.containsMouse ? pal.accent : pal.soft
            MouseArea { id: prevArea; anchors.fill: parent; anchors.margins: -9; hoverEnabled: true; onClicked: reader.prevPage() }
        }
        Text {
            textFormat: Text.PlainText
            id: readGlyph
            anchors { left: prevGlyph.right; verticalCenter: parent.verticalCenter; leftMargin: 16 }
            text: String.fromCharCode(readAloud.reading && !readAloud.paused ? 0xf04c : 0xf04b)
            font.family: reader.glyphs
            font.pixelSize: 13
            color: readAloud.reading && !readAloud.paused ? pal.accent : (readArea.containsMouse ? pal.accent : pal.soft)
            MouseArea { id: readArea; anchors.fill: parent; anchors.margins: -9; hoverEnabled: true; onClicked: reader.readAloudToggle() }
        }
        Text {
            textFormat: Text.PlainText
            id: nextGlyph
            anchors { right: parent.right; verticalCenter: parent.verticalCenter; rightMargin: 14 }
            text: String.fromCharCode(reader.rightToLeft ? 0xf053 : 0xf054)
            font.family: reader.glyphs
            font.pixelSize: 12
            color: nextArea.containsMouse ? pal.accent : pal.soft
            MouseArea { id: nextArea; anchors.fill: parent; anchors.margins: -9; hoverEnabled: true; onClicked: reader.nextPage() }
        }
        Text {
            textFormat: Text.PlainText
            id: placeText
            objectName: "readerPlace"
            anchors { right: nextGlyph.left; verticalCenter: parent.verticalCenter; rightMargin: 14 }
            text: qsTr("ch %1 / %2").arg(books.chapter + 1).arg(books.chapters.length)
                  + (reader.pageMode ? "   ·   " + qsTr("page %1 / %2")
                        .arg(Math.floor((list.contentY - list.originY) / reader.pageStep()) + 1)
                        .arg(Math.max(1, Math.ceil(list.contentHeight / reader.pageStep()))) : "")
                  + (sleep.mode !== "off" ? "   ·   " + String.fromCharCode(0xf186) + " "
                        + (sleep.mode === "end" ? qsTr("end") : qsTr("%Ln min", "", sleep.minutesLeft)) : "")
            font.family: reader.glyphs
            color: pal.dim
            font.pixelSize: 11
        }
        // This chapter: how far through it, filled across the bar as a
        // chapter's row fills in the chapters panel, with its name over it.
        Item {
            visible: width >= 60
            objectName: "chapterFill"
            readonly property real read: list.contentHeight > list.height
                ? Math.max(0, Math.min(1, (list.contentY - list.originY) / (list.contentHeight - list.height))) : 0
            anchors { left: readGlyph.right; right: placeText.left; leftMargin: 16; rightMargin: 16; top: parent.top; bottom: parent.bottom; topMargin: 7; bottomMargin: 6 }
            clip: true
            Rectangle { anchors.fill: parent; color: pal.bg1; radius: Math.min(5, theme.radius) }
            Rectangle {
                anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
                width: parent.width * parent.read
                color: pal.accent
                opacity: 0.18
            }
            Rectangle { anchors { left: parent.left; top: parent.top; bottom: parent.bottom } width: 2; color: pal.accent }
            Text {
                textFormat: Text.PlainText
                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 14; rightMargin: 10 }
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: books.chapters[books.chapter] || qsTr("Chapter %1").arg(books.chapter + 1)
                color: pal.accent
                font.pixelSize: 13
            }
            MouseArea { anchors.fill: parent; onClicked: chapters.open() }
        }
    }

    // The sleep timer, while it runs and the controls are hidden: a quiet
    // moon in the corner (with Tab it sits in the bar below).
    Text {
        textFormat: Text.PlainText
        objectName: "readerSleep"
        visible: sleep.mode !== "off" && !reader.chrome
        anchors { left: parent.left; bottom: parent.bottom; leftMargin: 18; bottomMargin: 14 }
        text: String.fromCharCode(0xf186) + "  " + (sleep.mode === "end" ? qsTr("end of chapter") : qsTr("%Ln min", "", sleep.minutesLeft))
        font.family: reader.glyphs
        font.pixelSize: 11
        color: pal.dim
    }

    // A short word in the corner, as the main window's notice.
    Timer { id: noticeTimer; interval: 4000 }
    Rectangle {
        visible: noticeTimer.running || readAloud.error !== ""
        z: 6
        anchors { right: parent.right; bottom: parent.bottom; rightMargin: 18; bottomMargin: reader.chrome ? 54 : 10 }
        width: Math.min(notice.implicitWidth + 24, parent.width - 36)
        height: 30
        radius: Math.min(6, theme.radius)
        color: pal.bg2
        border.color: pal.line
        Text {
            textFormat: Text.PlainText
            id: notice
            objectName: "readerNotice"
            anchors.centerIn: parent
            width: parent.width - 24
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
            // A word on what's wrong with reading aloud stays while it is wrong.
            text: noticeTimer.running ? reader.noticeText : readAloud.error
            color: noticeTimer.running ? pal.ink : pal.dead
            font.pixelSize: 12
        }
    }

    // The keys, only with the controls; at rest there is only the text.
    Text {
        textFormat: Text.PlainText
        id: keysHint
        anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter; bottomMargin: 56 }
        width: Math.min(implicitWidth, parent.width - 40)
        // A window too narrow for it in two lines would have it lie over the
        // page: the keys are under ? and these controls have their tips.
        visible: parent.width >= 560
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        text: qsTr("space play/pause · ← → page · ↑ ↓ read-aloud line · double-click a paragraph to read it · c chapters · v voice · / search · m mark · b marks · w a word's meaning (or right-click it) · [ ] speed · z sleep · Tab · Esc")
        color: pal.dim
        font.pixelSize: 11
        opacity: reader.chrome ? 0.55 : 0
        Behavior on opacity { NumberAnimation { duration: 500 } }
    }

    // "Read from here": a right click on a paragraph.
    MouseArea {
        visible: menu.visible
        anchors.fill: parent
        z: 39
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onPressed: menu.visible = false
    }
    Rectangle {
        id: menu
        objectName: "readFromHere"
        property int block: 0
        property string word: ""    // the word right-clicked, for its meaning
        visible: false
        z: 40
        width: Math.max(menuText.implicitWidth, meaningText.visible ? meaningText.implicitWidth : 0) + 26
        height: meaningText.visible ? 62 : 34
        radius: Math.min(6, theme.radius)
        color: pal.bg2
        border.color: pal.line
        Text {
            textFormat: Text.PlainText
            id: menuText
            x: 13
            y: 10
            text: "▶  " + qsTr("Read from here")
            color: menuArea.containsMouse ? pal.accent : pal.ink
            font.pixelSize: 12
            MouseArea { id: menuArea; anchors.fill: parent; anchors.margins: -8; hoverEnabled: true; onClicked: reader.readFrom(menu.block) }
        }
        Text {
            textFormat: Text.PlainText
            id: meaningText
            visible: menu.word !== ""
            x: 13
            y: 38
            text: "?  " + qsTr("Meaning of “%1”").arg(menu.word)
            color: meaningArea.containsMouse ? pal.accent : pal.ink
            font.pixelSize: 12
            MouseArea {
                id: meaningArea
                anchors.fill: parent
                anchors.margins: -8
                hoverEnabled: true
                onClicked: { menu.visible = false; reader.lookUp(menu.word) }
            }
        }
    }

    // ── panels: a box over a near-solid veil, as in songbook-shell ──
    component Panel: Ui.Panel {
        id: panel
        property string title: ""
        property string summary: ""
        property int boxWidth: 560
        property int boxHeight: 640
        default property alias body: inside.data
        width: Math.min(boxWidth, reader.width - 80)
        height: Math.min(boxHeight, reader.height - 100)
        pal: reader.colours
        corner: Math.min(8, theme.radius)
        padding: 0
        enter: Transition {}
        exit: Transition {}
        onClosed: reader.forceActiveFocus()
        contentItem: Item {
            Text {
                textFormat: Text.PlainText
                anchors { top: parent.top; left: parent.left; topMargin: 14; leftMargin: 20 }
                text: panel.title
                color: pal.ink
                font.pixelSize: 13
                font.weight: Font.Medium
            }
            Text {
                textFormat: Text.PlainText
                anchors { top: parent.top; right: parent.right; topMargin: 15; rightMargin: 20 }
                width: Math.min(implicitWidth, parent.width * 0.6)
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignRight
                text: panel.summary
                color: pal.dim
                font.pixelSize: 11
            }
            Item {
                id: inside
                anchors { fill: parent; topMargin: 42; bottomMargin: 12; leftMargin: 8; rightMargin: 8 }
            }
        }
    }
    component PanelField: Ui.Field {
        pal: reader.colours
        corner: Math.min(6, theme.radius)
        selectedInk: theme.accentForeground
        takesDown: true
    }
    // A row in a panel's list, lit when chosen or under the pointer.
    component PanelRow: Rectangle {
        property bool chosen: false
        signal picked()
        radius: Math.min(5, theme.radius)
        clip: true
        color: chosen || rowArea.containsMouse ? pal.bg2 : "transparent"
        MouseArea { id: rowArea; anchors.fill: parent; hoverEnabled: true; onClicked: parent.picked() }
    }
    function escaped(t) { return String(t).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;") }

    // The chapters, each filled as far as it is read: C, or the strip's icon.
    Panel {
        id: chapters
        objectName: "chapters"
        title: qsTr("Chapters")
        summary: qsTr("whole book · %1%").arg(Math.round(reader.bookRead() * 100))
        onOpened: { chapterList.currentIndex = books.chapter; chapterList.positionViewAtIndex(books.chapter, ListView.Center); chapterList.forceActiveFocus() }
        ListView {
            id: chapterList
            anchors.fill: parent
            clip: true
            model: books.chapters
            highlightMoveDuration: 0
            keyNavigationEnabled: true
            onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
            Keys.onReturnPressed: { chapters.close(); reader.showChapter(currentIndex, 0) }
            Keys.onEnterPressed: { chapters.close(); reader.showChapter(currentIndex, 0) }
            Keys.onPressed: event => {
                if (event.key === Qt.Key_J) incrementCurrentIndex()
                else if (event.key === Qt.Key_K) decrementCurrentIndex()
                else if (event.key === Qt.Key_C) chapters.close()
                else return
                event.accepted = true
            }
            delegate: PanelRow {
                id: chapterRow
                required property string modelData
                required property int index
                readonly property bool done: index < books.chapter
                readonly property bool current: index === books.chapter
                readonly property real read: done ? 1 : current ? reader.chapterRead() : 0
                width: ListView.view.width
                height: 36
                chosen: ListView.isCurrentItem
                onPicked: { chapters.close(); reader.showChapter(chapterRow.index, 0) }
                // How far it is read, across the row, as a song plays across its own.
                Rectangle {
                    anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
                    width: parent.width * Math.max(0, Math.min(1, chapterRow.read))
                    color: chapterRow.done ? pal.aqua : pal.accent
                    opacity: chapterRow.done ? 0.14 : 0.18
                }
                Rectangle { anchors.left: parent.left; width: 2; height: parent.height; color: chapterRow.current ? pal.accent : "transparent" }
                Text {
                    textFormat: Text.PlainText
                    anchors { left: parent.left; right: hasAudio.left; verticalCenter: parent.verticalCenter; leftMargin: 16; rightMargin: 10 }
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    text: chapterRow.modelData
                    color: chapterRow.current ? pal.accent : chapterRow.done ? pal.soft : pal.ink
                    font.pixelSize: 13
                }
                // Headphones: this chapter is in the user's audiobook.
                Text {
                    textFormat: Text.PlainText
                    id: hasAudio
                    anchors { right: readText.left; verticalCenter: parent.verticalCenter; rightMargin: 8 }
                    text: audiobooks.revision >= 0 && audiobooks.hasChapter(books.openId, chapterRow.index) ? String.fromCharCode(0xf025) : ""
                    color: pal.dim
                    font.family: reader.glyphs
                    font.pixelSize: 12
                }
                Text {
                    textFormat: Text.PlainText
                    id: readText
                    anchors { right: parent.right; verticalCenter: parent.verticalCenter; rightMargin: 14 }
                    width: 34
                    horizontalAlignment: Text.AlignRight
                    text: chapterRow.done ? "100%" : chapterRow.current ? Math.round(chapterRow.read * 100) + "%" : ""
                    color: pal.dim
                    font.pixelSize: 11
                }
            }
        }
    }

    // The voice: the ones the user has first, then Piper's catalogue to hear and
    // get, and the reading speed below. Enter uses or gets one, P (or Space)
    // hears it, X deletes one got here, / looks in other languages.
    Panel {
        id: voicePicker
        objectName: "voicePicker"
        title: qsTr("Voice")
        boxWidth: 580
        boxHeight: 700
        summary: voices.error !== "" ? qsTr("couldn't read the voice list")
                 : voices.loading ? qsTr("reading the voice list…")
                 : qsTr("Piper · %1 %2 voices").arg(voiceList.count - readAloud.voices.length - (readAloud.hasAudiobook ? 1 : 0) - packRows.length).arg(voiceFilter.input.text)
        property bool filtering: false
        // The user's voices, with what the catalogue knows of them; then the rest.
        // Kokoro's packs: shown for English (all they speak) or their own name.
        readonly property var packRows: {
            const wanted = voiceFilter.input.text.trim().toLowerCase()
            const packs = "kokoro english american british".indexOf(wanted) < 0 ? [] : voices.packs.map(p => ({
                id: "", key: p.key, pack: p.key.slice(7), installed: p.installed, removable: p.installed, compatible: true,
                name: p.small ? qsTr("Kokoro small") : "Kokoro",
                info: (p.small ? qsTr("slower") : qsTr("11 voices")) + " · " + p.sizeMb + " MB" }))
            // With neither downloaded, its voices are listed to be heard.
            if (packs.length === 0 || voices.packs.some(p => p.installed))
                return packs
            return packs.concat(voices.packs[0].speakers.map(s => ({
                id: "", key: "", speaker: s.speaker, name: s.name, info: s.info, installed: false, removable: false, compatible: true })))
        }
        readonly property var rows: {
            const catalogue = voices.catalogue
            const known = {}
            for (const c of catalogue) known[c.key] = c
            const mine = {}
            const out = []
            // The user's audiobook of this book, first, where there is one.
            if (readAloud.hasAudiobook) {
                const c = audiobooks.revision >= 0 ? audiobooks.coverage(books.openId) : {}
                out.push({ id: "", key: "", name: qsTr("Audiobook"), audiobook: true,
                           info: qsTr("abogen · %1 of %2 chapters").arg(c.chapters).arg(c.total)
                                 + (readAloud.chapterHasAudio ? "" : "  ·  " + qsTr("not this chapter")),
                           installed: true, removable: false, compatible: true })
            }
            for (const v of readAloud.voices) {
                const c = known[v.name]
                mine[v.name] = true
                out.push({ id: v.id, key: c ? c.key : "", name: c ? c.name : v.name,
                           info: c ? c.language + " · " + c.quality : v.info || v.engine,
                           installed: true, removable: !!(c && c.installed), compatible: true })
            }
            out.push(...packRows)
            for (const c of catalogue) {
                if (mine[c.key])
                    continue
                out.push({ id: "", key: c.key, name: c.name,
                           info: c.language + " · " + c.quality + " · " + c.sizeMb + " MB",
                           installed: c.installed, removable: c.installed, compatible: c.compatible !== false })
            }
            return out
        }
        function hear(row) {
            if (row.audiobook) return
            if (row.speaker) voices.sample("kokoro:" + row.speaker)
            else if (row.pack) {
                if (row.installed) readAloud.preview("kokoro:" + row.pack + ":af_bella")
                else voices.sample("kokoro:af_bella")
            }
            else if (row.id !== "") readAloud.preview(row.id)
            else voices.sample(row.key)
        }
        function use(row) {
            if (row.audiobook) {
                readAloud.audiobook = true
                reader.notify(readAloud.chapterHasAudio ? qsTr("The audiobook reads") : qsTr("The audiobook reads the chapters it has"))
                return
            }
            if (row.speaker) {
                reader.notify(qsTr("Download Kokoro to read with it"))
                return
            }
            if (!row.compatible) {
                reader.notify(qsTr("%1 needs a newer Piper").arg(row.name))
                return
            }
            if (row.id === "" && !row.installed) {
                if (voices.downloading[row.key] === undefined) voices.download(row.key)
                return
            }
            let id = row.pack ? "kokoro:" + row.pack + ":af_bella" : row.id
            if (row.pack) readAloud.refreshVoices()
            if (id === "") {
                readAloud.refreshVoices()
                const found = readAloud.voices.find(x => x.name === row.key)
                id = found ? found.id : ""
            }
            if (id !== "") {
                readAloud.audiobook = false
                readAloud.useVoice(id)
                reader.notify(qsTr("Voice set"))
            }
        }
        function remove(row) {
            if (!row.removable || row.id === readAloud.voice) return
            if (row.pack && readAloud.voice.startsWith("kokoro:" + row.pack + ":")) {
                reader.notify(qsTr("Choose another voice first"))
                return
            }
            if (voices.remove(row.key)) {
                readAloud.refreshVoices()
                reader.notify(qsTr("Voice deleted"))
            }
        }
        onOpened: {
            voices.load()
            if (voiceFilter.input.text === "") voiceFilter.input.text = "English"
            voices.setFilter(voiceFilter.input.text)
            filtering = false
            voiceList.currentIndex = readAloud.audiobook && readAloud.hasAudiobook ? 0
                : Math.max(0, readAloud.voices.findIndex(v => v.id === readAloud.voice) + (readAloud.hasAudiobook ? 1 : 0))
            voiceList.forceActiveFocus()
        }
        PanelField {
            id: voiceFilter
            visible: voicePicker.filtering
            anchors { top: parent.top; left: parent.left; right: parent.right; leftMargin: 4; rightMargin: 4 }
            placeholder: qsTr("A language or a name: english, french, amy…")
            onDown: voiceList.forceActiveFocus()
        }
        Connections {
            target: voiceFilter.input
            function onTextChanged() { voices.setFilter(voiceFilter.input.text) }
            function onAccepted() { voiceList.forceActiveFocus() }
        }
        ListView {
            id: voiceList
            anchors { top: voicePicker.filtering ? voiceFilter.bottom : parent.top; topMargin: voicePicker.filtering ? 8 : 0
                      left: parent.left; right: parent.right; bottom: voiceFoot.top; bottomMargin: 8 }
            clip: true
            model: voicePicker.rows
            highlightMoveDuration: 0
            keyNavigationEnabled: true
            onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
            Keys.onReturnPressed: { const r = voicePicker.rows[currentIndex]; if (r) voicePicker.use(r) }
            Keys.onEnterPressed: { const r = voicePicker.rows[currentIndex]; if (r) voicePicker.use(r) }
            Keys.onUpPressed: event => {
                if (currentIndex === 0 && voicePicker.filtering) voiceFilter.input.forceActiveFocus()
                else decrementCurrentIndex()
            }
            Keys.onPressed: event => {
                const r = voicePicker.rows[currentIndex]
                const k = event.key
                if (k === Qt.Key_J) incrementCurrentIndex()
                else if (k === Qt.Key_K) decrementCurrentIndex()
                else if ((k === Qt.Key_P || k === Qt.Key_Space) && r) voicePicker.hear(r)
                else if ((k === Qt.Key_X || k === Qt.Key_Delete) && r) voicePicker.remove(r)
                else if (k === Qt.Key_Slash) { voicePicker.filtering = true; voiceFilter.input.selectAll(); voiceFilter.input.forceActiveFocus() }
                else if (k === Qt.Key_BracketLeft) readAloud.faster(-1)
                else if (k === Qt.Key_BracketRight) readAloud.faster(1)
                else if (k === Qt.Key_V) voicePicker.close()
                else if (k === Qt.Key_F && readAloud.hasAudiobook) readAloud.fillIn = !readAloud.fillIn
                else return
                event.accepted = true
            }
            delegate: PanelRow {
                id: voiceRow
                required property var modelData
                required property int index
                readonly property bool inUse: modelData.audiobook ? readAloud.audiobook
                                              : modelData.id !== "" && modelData.id === readAloud.voice && !(readAloud.audiobook && readAloud.hasAudiobook)
                readonly property var percent: voices.downloading[modelData.key]
                width: ListView.view.width
                height: 42
                radius: Math.min(6, theme.radius)
                chosen: ListView.isCurrentItem
                onPicked: voiceList.currentIndex = voiceRow.index
                // Coming in: an aqua fill that grows with it, as a song's download.
                Rectangle {
                    visible: voiceRow.percent !== undefined
                    anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
                    width: parent.width * Math.max(0.03, (voiceRow.percent || 0) / 100)
                    color: pal.aqua
                    opacity: 0.2
                }
                Text {
                    textFormat: Text.PlainText
                    id: hearGlyph
                    anchors { left: parent.left; verticalCenter: parent.verticalCenter; leftMargin: voiceRow.modelData.speaker ? 24 : 12 }
                    text: voiceRow.modelData.audiobook ? String.fromCharCode(0xf025) : "▶"
                    font.family: voiceRow.modelData.audiobook ? reader.glyphs : ""
                    font.pixelSize: voiceRow.modelData.audiobook ? 14 : 12
                    color: voiceRow.modelData.audiobook ? pal.accent : hearArea.containsMouse ? pal.accent : pal.soft
                    MouseArea { id: hearArea; anchors.fill: parent; anchors.margins: -9; hoverEnabled: true; onClicked: voicePicker.hear(voiceRow.modelData) }
                }
                Column {
                    anchors { left: parent.left; leftMargin: voiceRow.modelData.speaker ? 52 : 40; right: deleteText.left; rightMargin: 10; verticalCenter: parent.verticalCenter }
                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignLeft
                        text: voiceRow.modelData.name
                        color: voiceRow.inUse ? pal.accent : voiceRow.modelData.compatible ? pal.ink : pal.dim
                        font.pixelSize: 14
                        font.weight: Font.Medium
                    }
                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignLeft
                        text: (voiceRow.inUse ? qsTr("in use") + "  ·  " : "") + voiceRow.modelData.info + (voiceRow.modelData.compatible ? "" : "  ·  " + qsTr("needs a newer Piper"))
                        color: pal.dim
                        font.pixelSize: 11
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    id: deleteText
                    anchors { right: actText.left; verticalCenter: parent.verticalCenter; rightMargin: 14 }
                    text: voiceRow.modelData.removable && !voiceRow.inUse ? qsTr("Delete") : ""
                    font.pixelSize: 11
                    color: deleteArea.containsMouse ? pal.dead : pal.dim
                    MouseArea { id: deleteArea; anchors.fill: parent; anchors.margins: -8; hoverEnabled: true; enabled: deleteText.text !== ""; onClicked: voicePicker.remove(voiceRow.modelData) }
                }
                Text {
                    textFormat: Text.PlainText
                    id: actText
                    anchors { right: parent.right; verticalCenter: parent.verticalCenter; rightMargin: 16 }
                    text: voiceRow.percent !== undefined ? voiceRow.percent + "%"
                          : voiceRow.inUse ? "✓"
                          : !voiceRow.modelData.compatible || voiceRow.modelData.speaker ? ""
                          : voiceRow.modelData.installed ? qsTr("Use") : qsTr("Download")
                    font.pixelSize: 12
                    color: voiceRow.inUse ? pal.accent
                           : actArea.containsMouse ? pal.accent
                           : voiceRow.modelData.installed ? pal.soft : pal.aqua
                    MouseArea { id: actArea; anchors.fill: parent; anchors.margins: -9; hoverEnabled: true; onClicked: voicePicker.use(voiceRow.modelData) }
                }
            }
        }
        Column {
            id: voiceFoot
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 8; rightMargin: 8 }
            spacing: 8
            Rectangle { width: parent.width; height: 1; color: pal.line }
            // Chapters the user's audiobook doesn't have: the voice reads them, or not.
            Text {
                textFormat: Text.PlainText
                objectName: "fillIn"
                visible: readAloud.hasAudiobook
                width: parent.width
                wrapMode: Text.WordWrap
                text: qsTr("Not in the audiobook") + "   " + (readAloud.fillIn ? qsTr("the voice reads it") : qsTr("reading stops"))
                      + "   (f)"
                color: fillInArea.containsMouse ? pal.accent : pal.soft
                font.pixelSize: 12
                MouseArea { id: fillInArea; anchors.fill: parent; hoverEnabled: true; onClicked: readAloud.fillIn = !readAloud.fillIn }
            }
            Row {
                spacing: 14
                Text { textFormat: Text.PlainText; text: qsTr("Speed"); width: 44; color: pal.dim; font.pixelSize: 12; anchors.verticalCenter: parent.verticalCenter }
                Ui.Stepper {
                    anchors.verticalCenter: parent.verticalCenter
                    pal: reader.colours
                    corner: Math.min(5, theme.radius)
                    inputName: "speed"
                    value: readAloud.speed.toFixed(1) + "×"
                    onLess: readAloud.faster(-1)
                    onMore: readAloud.faster(1)
                }
            }
            Text {
                textFormat: Text.PlainText
                width: parent.width
                wrapMode: Text.WordWrap
                text: qsTr("Enter: use / download   ·   p: preview   ·   /: other languages   ·   [ ]: speed   ·   Esc: close")
                color: pal.dim
                font.pixelSize: 11
            }
        }
        Connections {
            target: voices
            function onDownloaded(key) { reader.notify(qsTr("%1 is ready, and reads now").arg(key.startsWith("kokoro-") ? "Kokoro" : key)) }
            function onFailed(key, why) { reader.notify(qsTr("Couldn't get %1: %2").arg(key).arg(why)) }
        }
    }

    // Text size, column width and line spacing: − and + by the mouse, or
    // ↑ ↓ to choose a row and ← → to change it.
    Panel {
        id: display
        objectName: "display"
        title: qsTr("Display")
        boxWidth: 430
        boxHeight: 300
        property int row: 0
        onOpened: { row = 0; displayRows.forceActiveFocus() }
        function change(which, by) {
            if (which === 0) reader.textSize = Math.max(12, Math.min(34, reader.textSize + by))
            else if (which === 1) reader.columnWidth = Math.max(420, Math.min(Math.max(420, reader.width), reader.columnWidth + by * 40))
            else if (which === 2) reader.lineHeight = Math.max(1.1, Math.min(2.4, Math.round((reader.lineHeight + by * 0.1) * 10) / 10))
            else if (which === 3) reader.typeface = reader.typefaces[(reader.typefaces.indexOf(reader.typeface) + by + 3) % 3]
            else reader.page = reader.pages[(reader.pages.indexOf(reader.page) + by + 4) % 4]
            reader.keep()
        }
        component DRow: Rectangle {
            id: drow
            property int which: 0
            property string label: ""
            property string value: ""
            width: parent.width
            height: 36
            radius: Math.min(5, theme.radius)
            color: display.row === which ? pal.bg2 : "transparent"
            Text { textFormat: Text.PlainText; anchors { left: parent.left; leftMargin: 10; verticalCenter: parent.verticalCenter }
                   text: drow.label; color: pal.dim; font.pixelSize: 13 }
            Ui.Stepper {
                anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                pal: reader.colours
                corner: Math.min(5, theme.radius)
                valueWidth: 76
                value: drow.value
                onLess: { display.row = drow.which; display.change(drow.which, -1) }
                onMore: { display.row = drow.which; display.change(drow.which, 1) }
            }
        }
        Column {
            id: displayRows
            anchors { fill: parent; leftMargin: 8; rightMargin: 8; topMargin: 4 }
            spacing: 8
            focus: true
            Keys.onPressed: event => {
                const k = event.key
                if (k === Qt.Key_Down || k === Qt.Key_J) display.row = Math.min(4, display.row + 1)
                else if (k === Qt.Key_Up || k === Qt.Key_K) display.row = Math.max(0, display.row - 1)
                else if (k === Qt.Key_Right || k === Qt.Key_L || k === Qt.Key_Plus || k === Qt.Key_Equal) display.change(display.row, 1)
                else if (k === Qt.Key_Left || k === Qt.Key_H || k === Qt.Key_Minus) display.change(display.row, -1)
                else if (k === Qt.Key_O || k === Qt.Key_Return) display.close()
                else return
                event.accepted = true
            }
            DRow { which: 0; label: qsTr("Font"); value: reader.textSize + " px" }
            DRow { which: 1; label: qsTr("Width"); value: reader.columnWidth + " px" }
            DRow { which: 2; label: qsTr("Line spacing"); value: reader.lineHeight.toFixed(1) }
            DRow { which: 3; label: qsTr("Typeface"); value: reader.nameOfTypeface(reader.typeface) }
            DRow { which: 4; label: qsTr("Page"); value: reader.nameOfPage(reader.page) }
            Text { textFormat: Text.PlainText; leftPadding: 10; topPadding: 4; text: qsTr("The panels follow your Omarchy theme"); color: pal.dim; font.pixelSize: 11 }
        }
    }

    // Searching the whole book: Enter searches, ↓ goes into what it found,
    // Enter there goes to it.
    Panel {
        id: finder
        objectName: "finder"
        title: qsTr("Search the book")
        summary: books.searching ? qsTr("searching every chapter…")
                 : books.hits.length >= 300 ? qsTr("the first %1 places").arg(300)
                 : findField.input.text !== "" && books.hits.length === 0 && finder.asked ? qsTr("not found in this book")
                 : books.hits.length > 0 ? qsTr("%Ln places", "", books.hits.length) : ""
        property bool asked: false
        onOpened: { findField.input.selectAll(); findField.input.forceActiveFocus() }
        PanelField {
            id: findField
            anchors { top: parent.top; left: parent.left; right: parent.right; leftMargin: 4; rightMargin: 4 }
            placeholder: qsTr("Words to find, then Enter")
            onDown: if (books.hits.length > 0) { hitList.currentIndex = 0; hitList.forceActiveFocus() }
        }
        Connections {
            target: findField.input
            function onAccepted() { finder.asked = true; books.searchBook(findField.input.text) }
            function onTextChanged() { finder.asked = false }
        }
        ListView {
            id: hitList
            anchors { top: findField.bottom; topMargin: 8; left: parent.left; right: parent.right; bottom: parent.bottom }
            clip: true
            model: books.hits
            highlightMoveDuration: 0
            keyNavigationEnabled: true
            Keys.onReturnPressed: { const h = books.hits[currentIndex]; finder.close(); reader.jumpTo(h.chapter, h.block) }
            Keys.onUpPressed: event => { if (currentIndex === 0) findField.input.forceActiveFocus(); else decrementCurrentIndex() }
            delegate: PanelRow {
                id: hit
                required property var modelData
                required property int index
                width: ListView.view.width
                height: hitText.implicitHeight + 14
                chosen: ListView.isCurrentItem && hitList.activeFocus
                onPicked: { finder.close(); reader.jumpTo(hit.modelData.chapter, hit.modelData.block) }
                Text {
                    id: hitText
                    anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 12; rightMargin: 12 }
                    wrapMode: Text.Wrap
                    textFormat: Text.StyledText
                    color: pal.ink
                    font.pixelSize: 12
                    // The words found, in the accent.
                    text: "<font color=\"" + pal.dim + "\">" + reader.escaped(hit.modelData.chapterTitle) + "</font><br>"
                          + reader.escaped(hit.modelData.snippet).replace(new RegExp(reader.escaped(hit.modelData.words).replace(/[.*+?^${}()|[\]\\]/g, "\\$&"), "ig"),
                                                                       m => "<font color=\"" + pal.accent + "\">" + m + "</font>")
                }
            }
        }
    }

    // A bookmark was set: a note for it, or Esc for none.
    Panel {
        id: marker
        objectName: "marker"
        property string mark: ""
        title: qsTr("Bookmarked")
        summary: books.chapters[books.chapter] || ""
        boxWidth: 520
        boxHeight: 130
        onOpened: { noteField.input.text = ""; noteField.input.forceActiveFocus() }
        PanelField {
            id: noteField
            anchors { top: parent.top; left: parent.left; right: parent.right; leftMargin: 4; rightMargin: 4 }
            placeholder: qsTr("A note for it (optional), then Enter")
        }
        Connections {
            target: noteField.input
            function onAccepted() {
                if (noteField.input.text.trim() !== "")
                    books.setNote(marker.mark, noteField.input.text)
                marker.close()
            }
        }
        Text {
            textFormat: Text.PlainText
            anchors { top: noteField.bottom; topMargin: 10; left: parent.left; leftMargin: 12 }
            text: qsTr("Esc: keep it without a note   ·   b: your bookmarks")
            color: pal.dim
            font.pixelSize: 11
        }
    }

    // The user's bookmarks in this book: Enter goes there, X takes one away.
    Panel {
        id: marks
        objectName: "marks"
        title: qsTr("Bookmarks")
        summary: books.bookmarks.length > 0 ? qsTr("%Ln in this book", "", books.bookmarks.length) : ""
        onOpened: { markList.currentIndex = 0; markList.forceActiveFocus() }
        Text {
            textFormat: Text.PlainText
            visible: books.bookmarks.length === 0
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
            wrapMode: Text.Wrap
            text: qsTr("None yet. M marks the paragraph a page starts with.")
            color: pal.dim
            font.pixelSize: 12
        }
        ListView {
            id: markList
            anchors { fill: parent; bottomMargin: 24 }
            clip: true
            model: books.bookmarks
            highlightMoveDuration: 0
            keyNavigationEnabled: true
            Keys.onReturnPressed: { const b = books.bookmarks[currentIndex]; if (b) { marks.close(); reader.jumpTo(b.chapter, b.block) } }
            Keys.onPressed: event => {
                if (event.key === Qt.Key_X || event.key === Qt.Key_Delete) {
                    const b = books.bookmarks[currentIndex]
                    if (b) books.removeBookmark(b.id)
                    event.accepted = true
                } else if (event.key === Qt.Key_J) {
                    incrementCurrentIndex()
                    event.accepted = true
                } else if (event.key === Qt.Key_K) {
                    decrementCurrentIndex()
                    event.accepted = true
                } else if (event.key === Qt.Key_B) {
                    marks.close()
                    event.accepted = true
                }
            }
            delegate: PanelRow {
                id: markRow
                required property var modelData
                required property int index
                width: ListView.view.width
                height: markColumn.implicitHeight + 14
                chosen: ListView.isCurrentItem
                onPicked: { marks.close(); reader.jumpTo(markRow.modelData.chapter, markRow.modelData.block) }
                Rectangle { anchors.left: parent.left; width: 2; height: parent.height; color: markRow.modelData.chapter === books.chapter ? pal.accent : "transparent" }
                Column {
                    id: markColumn
                    anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 16; rightMargin: 12 }
                    spacing: 2
                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        elide: Text.ElideRight
                        text: markRow.modelData.note !== "" ? markRow.modelData.note : markRow.modelData.chapterTitle
                        color: markRow.modelData.note !== "" ? pal.ink : pal.soft
                        font.pixelSize: 13
                        font.weight: Font.Medium
                    }
                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        elide: Text.ElideRight
                        maximumLineCount: 2
                        wrapMode: Text.Wrap
                        text: (markRow.modelData.note !== "" ? markRow.modelData.chapterTitle + "  ·  " : "") + markRow.modelData.excerpt
                        color: pal.dim
                        font.pixelSize: 11
                    }
                }
            }
        }
        Text {
            textFormat: Text.PlainText
            anchors { left: parent.left; bottom: parent.bottom; leftMargin: 12 }
            text: qsTr("Enter: go there   ·   x: delete   ·   Esc: close")
            color: pal.dim
            font.pixelSize: 11
        }
    }
    // A word's meaning, from the online dictionary: right-click a word, or W
    // and type one; Enter looks it up.
    Panel {
        id: meaning
        objectName: "meaning"
        title: qsTr("Meaning")
        boxWidth: 560
        boxHeight: 520
        summary: dictionary.loading ? qsTr("looking it up…")
                 : dictionary.error !== "" && dictionary.word === wordField.input.text.trim().toLowerCase() ? dictionary.error
                 : dictionary.word !== "" ? dictionary.word + (dictionary.phonetic !== "" ? "   " + dictionary.phonetic : "") : ""
        function ask(word) {
            wordField.input.text = word
            if (word !== "") {
                dictionary.lookUp(word)
                meaningView.forceActiveFocus()
            } else {
                wordField.input.forceActiveFocus()
            }
        }
        onOpened: if (wordField.input.text === "") wordField.input.forceActiveFocus()
        // The offline dictionary: downloaded only from here, deleted here.
        function offlineAct() {
            if (dictionary.offlineInstalled) dictionary.removeOffline()
            else dictionary.downloadOffline()
        }
        PanelField {
            id: wordField
            anchors { top: parent.top; left: parent.left; right: parent.right; leftMargin: 4; rightMargin: 4 }
            placeholder: qsTr("A word, then Enter")
            onDown: meaningView.forceActiveFocus()
        }
        Connections {
            target: wordField.input
            function onAccepted() { dictionary.lookUp(wordField.input.text); meaningView.forceActiveFocus() }
        }
        Flickable {
            id: meaningView
            anchors { top: wordField.bottom; topMargin: 10; left: parent.left; right: parent.right; bottom: offlineFoot.top; bottomMargin: 8; leftMargin: 12; rightMargin: 12 }
            clip: true
            contentHeight: meaningColumn.height
            boundsBehavior: Flickable.StopAtBounds
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Down || event.key === Qt.Key_J) contentY = Math.min(Math.max(0, contentHeight - height), contentY + 40)
                else if (event.key === Qt.Key_Up || event.key === Qt.Key_K) contentY = Math.max(0, contentY - 40)
                else if (event.key === Qt.Key_W || event.key === Qt.Key_Slash) { wordField.input.selectAll(); wordField.input.forceActiveFocus() }
                else if (event.key === Qt.Key_D && !dictionary.offlineInstalled) dictionary.downloadOffline()
                else return
                event.accepted = true
            }
            Column {
                id: meaningColumn
                width: meaningView.width
                spacing: 12
                Repeater {
                    model: dictionary.loading ? [] : dictionary.meanings
                    delegate: Column {
                        required property var modelData
                        width: meaningColumn.width
                        spacing: 6
                        Text { textFormat: Text.PlainText; text: modelData.part; color: pal.accent; font.pixelSize: 12; font.italic: true }
                        Repeater {
                            model: modelData.definitions
                            delegate: Column {
                                required property var modelData
                                required property int index
                                width: meaningColumn.width
                                spacing: 2
                                Text {
                                    textFormat: Text.PlainText
                                    width: parent.width
                                    wrapMode: Text.Wrap
                                    text: (index + 1) + ".  " + modelData.text
                                    color: pal.ink
                                    font.pixelSize: 13
                                }
                                Text {
                                    textFormat: Text.PlainText
                                    visible: modelData.example !== ""
                                    width: parent.width
                                    leftPadding: 18
                                    wrapMode: Text.Wrap
                                    text: "“" + modelData.example + "”"
                                    color: pal.dim
                                    font.pixelSize: 12
                                    font.italic: true
                                }
                            }
                        }
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    visible: !dictionary.loading && dictionary.meanings.length === 0
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: dictionary.error !== "" ? dictionary.error : (dictionary.source === "offline" ? qsTr("Right-click a word in the book, or type one above. The word stays on this computer.")
                                                                 : qsTr("Right-click a word in the book, or type one above. The word is looked up online."))
                    color: dictionary.error !== "" ? pal.dead : pal.dim
                    font.pixelSize: 12
                }
            }
        }
        Column {
            id: offlineFoot
            objectName: "offlineFoot"
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 12; rightMargin: 12 }
            spacing: 6
            Rectangle { width: parent.width; height: 1; color: pal.line }
            Item {
                width: parent.width
                height: 30
                Column {
                    anchors { left: parent.left; right: offlineText.left; rightMargin: 10; verticalCenter: parent.verticalCenter }
                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        elide: Text.ElideRight
                        text: qsTr("Offline dictionary (English)")
                        color: pal.ink
                        font.pixelSize: 12
                    }
                    Text {
                        textFormat: Text.PlainText
                        width: parent.width
                        elide: Text.ElideRight
                        text: dictionary.downloadError !== "" ? dictionary.downloadError
                              : dictionary.offlineInstalled ? "Open English WordNet · CC BY 4.0"
                              : qsTr("%1 MB").arg(dictionary.downloadMb) + " · WordNet, CC BY 4.0"
                        color: dictionary.downloadError !== "" ? pal.dead : pal.dim
                        font.pixelSize: 10
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    id: offlineText
                    anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                    text: dictionary.downloading >= 0 ? dictionary.downloading + "%"
                          : dictionary.offlineInstalled ? qsTr("Delete") : qsTr("Download")
                    color: offlineArea.containsMouse ? pal.accent : dictionary.offlineInstalled ? pal.dim : pal.aqua
                    font.pixelSize: 12
                    MouseArea { id: offlineArea; anchors.fill: parent; anchors.margins: -9; hoverEnabled: true; enabled: dictionary.downloading < 0; onClicked: meaning.offlineAct() }
                }
            }
        }
    }
}
