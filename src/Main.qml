import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQuick.Effects
import QtQuick.Shapes
import "ui" as Ui

ApplicationWindow {
    id: win
    // Closing the window ends Songbook; Esc only hides it.
    onClosing: Qt.quit()
    // v1's card: narrow and tall.
    width: 360
    height: 720
    minimumWidth: 360
    minimumHeight: 560
    // Docked (a side panel, or a card on the left) is set up first, then shown.
    visible: !placedByShell
    title: "Songbook"
    color: pal.bg

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    Tones { id: pal }
    // A wide window: the player on the left, the list on the right. Only the
    // right column and the lists' height then change with the size.
    readonly property bool wide: width >= 760
    readonly property int listLeft: wide ? 384 : 0
    function sideKeep(title) {
        if (radio.keepHeard(title, player.path))
            say(qsTr("Kept “%1”: it’s on the radio page and under Your music").arg(radio.songQuery(title)))
        else
            say(qsTr("“%1” is kept already").arg(radio.songQuery(title)))
    }
    // What comes next, under the player: the queue, a station's songs, or a
    // book's chapters.
    readonly property var sideRows: {
        if (!wide)
            return []
        if (deck === "radio")
            return player.kind === "radio" ? player.stationSongs.map((s, i) => ({ name: s.title, meta: i === 0 ? qsTr("now") : s.at, on: i === 0, keep: true })) : []
        if (deck === "book") {
            if (!deckBook)
                return []
            if (folderBook) {
                const at = player.path
                return books.chaptersOf(deckBook.contentId).map((c, i) => ({ name: c.name, meta: "", on: c.path === at, at: i }))
            }
            return books.openId !== deckBook.contentId ? []
                 : books.chapters.map((name, i) => ({ name: name, meta: "", on: i === books.chapter, at: i }))
        }
        return player.kind === deck ? player.upNext.map(e => ({ name: e.name, meta: "", on: e.current, at: e.index })) : []
    }
    function sidePick(row) {
        if (deck === "radio")
            return
        if (deck !== "book")
            player.jumpTo(row.at)
        else if (folderBook)
            playFolderBook(deckBook, row.at)
        else
            withBook(reader => reader.showChapter(row.at, 0))
    }
    readonly property alias colours: pal
    readonly property color dim: pal.dim
    readonly property color line: pal.line
    // songbook-shell's icons, carried in the app so they look the same on
    // every system.
    FontLoader { id: iconFont; source: "qrc:/fonts/songbook-icons.ttf" }
    // A station as tried: signal bars (their colour says how fast), or that it isn't working.
    function speedMark(speed) {
        return speed === "dead" ? qsTr("not working") : speed !== "" ? String.fromCharCode(0xf012) : ""
    }
    // A book's audiobook, as the list says it: headphones and how much.
    function audiobookOf(contentId, revision) {
        const c = audiobooks.coverage(contentId)
        return c.chapters > 0 ? String.fromCharCode(0xf025) + "  " + qsTr("%1 of %2 chapters").arg(c.chapters).arg(c.total) : ""
    }
    // The playing station's logo, from the rows that know it.
    readonly property string playingLogo: {
        if (!player.path.startsWith("radio:"))
            return ""
        for (const list of [radio.home, radio.results, radio.browseRows]) {
            const row = list.find(r => r.path === player.path && r.logo)
            if (row)
                return row.logo
        }
        return ""
    }
    readonly property string glyphs: iconFont.status === FontLoader.Ready ? iconFont.font.family : "monospace"

    // The card's round button: an icon (and a few words beside it when
    // set), lit when on; big for play. Its words and key in a tip.
    component Slot: Item { width: 36; height: 52 }
    component CardButton: Ui.PlayerButton { pal: win.colours; iconFont: win.glyphs }

    // A drawn picture for what has none of its own (and, until pictures
    // come, for every song): a tint and two discs, always the same for the
    // same song. Grey when asked, for the part of the strip still to play.
    component Art: Item {
        id: art
        property string seed: ""
        property bool grey: false
        readonly property int n: {
            let h = 7
            for (let i = 0; i < seed.length; ++i)
                h = (h * 31 + seed.charCodeAt(i)) % 100003
            return h
        }
        readonly property var tints: [["#3d4f58", "#c9a27e"], ["#4a3f55", "#d8b4a0"], ["#2f4a43", "#a9c7a0"], ["#55433a", "#e0c08a"],
                                      ["#3a4560", "#9fb3d9"], ["#4f3a43", "#d99aa6"], ["#424a35", "#c9cf8f"], ["#33475a", "#e3a77a"]]
        readonly property var tint: seed === "" ? ["#262c30", "#3a4246"] : tints[n % tints.length]
        readonly property color back: grey ? Qt.rgba(0.2, 0.22, 0.23, 1) : tint[0]
        readonly property color front: grey ? Qt.rgba(0.42, 0.44, 0.45, 1) : tint[1]
        clip: true
        Rectangle { anchors.fill: parent; color: art.back }
        Rectangle {
            readonly property real d: art.height * 1.6
            width: d; height: d; radius: d / 2
            x: Math.min(art.width, 320) * (0.48 + (art.n % 30) / 100)
            y: art.height * (0.08 + (art.n % 7) / 20)
            color: art.front
        }
        Rectangle {
            readonly property real d: art.height
            width: d; height: d; radius: d / 2
            x: Math.min(art.width, 320) * (0.18 + (art.n % 23) / 100)
            y: -art.height * 0.38
            color: art.front
            opacity: 0.45
        }
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: art.height * 0.28; color: art.front; opacity: 0.4 }
    }

    // The picture of a song, folder or YouTube song: its own when there is
    // one (the art in the file, the folder's, the thumbnail), else a drawn
    // one. Grey and faint when asked, for the part of the strip to come.
    component Picture: Item {
        id: pic
        property string key: ""
        // Where its picture is on the web (a station's logo), when it has one.
        property string address: ""
        property bool grey: false
        property int radius: 0
        readonly property string source: covers.revision < 0 || key === "" ? ""
                                         : address.startsWith("image://") ? address
                                         : address !== "" ? covers.logo(key, address) : covers.url(key)
        readonly property bool real: source !== "" && image.status === Image.Ready
        Art { anchors.fill: parent; seed: pic.key; grey: pic.grey; visible: !pic.real }
        Image {
            id: image
            anchors.fill: parent
            source: pic.source
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            cache: true
            sourceSize.width: 320
            visible: pic.real && !pic.grey
        }
        MultiEffect {
            anchors.fill: image
            source: image
            visible: pic.real && pic.grey
            saturation: -1
        }
        layer.enabled: radius > 0
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: picMask
        }
        Rectangle { id: picMask; anchors.fill: parent; radius: pic.radius; visible: false; layer.enabled: true }
    }

    // Where something comes from: YouTube, SoundCloud, Spotify or Apple Music.
    component SourceIcon: Item {
        id: si
        property string source: ""
        property int size: 16
        width: size
        height: size
        Text {
            textFormat: Text.PlainText
            visible: si.source !== "spotify"
            anchors.centerIn: parent
            text: si.source === "youtube" ? String.fromCharCode(0xf16a) : si.source === "soundcloud" ? String.fromCharCode(0xf0c2) : "♫"
            font.family: win.glyphs
            font.pixelSize: si.size * 0.8
            color: pal.soft
        }
        LineIcon {
            visible: si.source === "spotify"
            anchors.fill: parent
            color: pal.soft
            path: "M12 2a10 10 0 1 0 0.01 0zM7 9c4-1.2 8-0.8 11 1M7.5 12.5c3-0.8 6-0.5 8.500 1M8 15.500c2.500-0.6 4.500-0.4 6.500 0.800"
        }
    }

    // A line drawing on a 24 grid, for what the icon font lacks.
    component LineIcon: Ui.LineIcon { color: pal.soft }

    // The icon a tag is shown by: a service's solid mark, a known genre's
    // line drawing, or none (it keeps its word).
    function tagIcon(tag) {
        const t = tag.toLowerCase()
        const service = { "spotify": "spotify", "youtube": "youtube", "soundcloud": "soundcloud", "apple music": "apple", "deezer": "deezer" }[t]
        if (service)
            return service
        return /pop/.test(t) ? "pop" : /rock/.test(t) ? "rock" : /hip|\brap\b/.test(t) ? "hiphop"
             : /electronic|dance/.test(t) ? "electronic" : /soundtrack|score|anime/.test(t) ? "film"
             : /lo-?fi|lo fi|chill/.test(t) ? "lofi" : ""
    }
    readonly property var serviceTags: ["spotify", "apple", "youtube", "soundcloud", "deezer"]
    // All drawn grey on a 24 grid: `solid` filled, `cut` out of it, `line` stroked.
    readonly property var tagShapes: ({
        spotify: { solid: "M12 1a11 11 0 1 0 0.01 0z", cut: "M6 9c4-1.2 9-.8 12.5 1.2M6.8 12.6c3.4-.9 7.2-.6 10 1M7.6 16c2.8-.6 5.4-.4 7.6.9" },
        youtube: { solid: "M5 4.5h14a4 4 0 0 1 4 4v7a4 4 0 0 1-4 4H5a4 4 0 0 1-4-4v-7a4 4 0 0 1 4-4z", hole: "M10 8.5l6 3.5-6 3.5z" },
        soundcloud: { solid: "M11 7a6 6 0 0 1 6 5h1a3.5 3.5 0 0 1 0 7h-7z", line: "M8.5 10v9M5.7 11.5v7.5M3 13v5" },
        apple: { solid: "M7 1h10a6 6 0 0 1 6 6v10a6 6 0 0 1-6 6H7a6 6 0 0 1-6-6V7a6 6 0 0 1 6-6z", cut: "M10 17V7l8-2v10M8 17h.1M16 15h.1" },
        deezer: { solid: "M3 18h3v-5H3zM8.5 18h3V8h-3zM14 18h3v-8h-3zM19 18h2.5V6H19z" },
        pop: { line: "M12 3l2.7 5.8 6.3.8-4.6 4.3 1.2 6.2L12 17l-5.6 3.1 1.2-6.2L3 9.6l6.3-.8z" },
        rock: { line: "M13 2L5 14h6l-1 8 9-13h-6z" },
        hiphop: { line: "M3 7l4.5 4L12 4l4.5 7L21 7l-2 11H5z" },
        electronic: { line: "M3 12h3l2-6 4 13 3-10 2 3h4" },
        film: { line: "M3 10h18v9a1.5 1.5 0 0 1-1.5 1.5h-15A1.5 1.5 0 0 1 3 19zM3 10l-.6-3.6 17-3.2.7 3.6M7.5 5.5l3 3.2M13 4.4l3 3.2" },
        lofi: { line: "M4 9h13v5a5 5 0 0 1-5 5H9a5 5 0 0 1-5-5zM17 10h1.5a2.5 2.5 0 0 1 0 5H17M8 3v3M12 3v3" }
    })
    component TagIcon: Item {
        id: ti
        property string name: ""
        readonly property var shape: win.tagShapes[name] || ({})
        width: 15
        height: 15
        // Drawn into its own picture, so the list's edge cuts it off (the
        // curve renderer drew past it).
        layer.enabled: true
        layer.samples: 4
        Shape {
            width: 24
            height: 24
            scale: ti.width / 24
            transformOrigin: Item.TopLeft
            ShapePath {
                strokeColor: "transparent"
                strokeWidth: 0
                fillColor: pal.soft
                PathSvg { path: ti.shape.solid || "" }
            }
            ShapePath {
                strokeColor: "transparent"
                strokeWidth: 0
                fillColor: theme.background
                PathSvg { path: ti.shape.hole || "" }
            }
            ShapePath {
                strokeColor: theme.background
                strokeWidth: 2.2
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin
                PathSvg { path: ti.shape.cut || "" }
            }
            ShapePath {
                strokeColor: pal.soft
                strokeWidth: 2
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin
                PathSvg { path: ti.shape.line || "" }
            }
        }
    }

    // A small icon button: lit when on, its words (and key) in a tip.
    component RowButton: Ui.RowButton { pal: win.colours; iconFont: win.glyphs; corner: Math.min(5, theme.radius) }

    // Which list is on show: the music folder, or the liked songs.
    property string view: "library"
    // Pages beyond Songbook's own, each a list and nothing more: {id, name,
    // glyph, source}. The source hands over `rows` ({id, title, detail,
    // folder}), a `crumb` and a `message` for when there are none, and answers
    // home(), search(text), open(id), play(id) and back().
    property var pages: typeof addons !== "undefined" ? addons.pages : []
    onPagesChanged: Qt.callLater(() => { if (view.startsWith("page:") && !addonPage) show(homeView()) })
    readonly property var addonPage: view.startsWith("page:") ? pages.find(p => "page:" + p.id === view) || null : null
    // Settings: Song, Radio and Book can each be hidden (one always stays);
    // add-ons are off until switched on, and then have their own button.
    function flag(key, fallback) { return String(prefs.value(key, fallback)) === "true" }
    property var shown: ({ song: flag("show/song", true), radio: flag("show/radio", true), book: flag("show/book", true),
                           })
    readonly property var homes: ({ song: "library", radio: "radio", book: "books" })
    function kindOfView(v) { return v.startsWith("page:") ? "page" : v === "books" ? "book" : v === "radio" ? v : "song" }
    function homeView() { return homes[["song", "radio", "book"].find(id => shown[id])] }
    function setShown(id, on) {
        const next = Object.assign({}, shown)
        next[id] = on
        if (!next.song && !next.radio && !next.book)
            return false
        shown = next
        prefs.setValue("show/" + id, on)
        keepToShown()
        return true
    }
    // A hidden page is never stayed on. Up next belongs to Song.
    function keepToShown() { if (!addonPage && !shown[section === "" ? "song" : section]) show(homeView()) }
    // The Songs page as a grid of covers (G), instead of the list.
    property bool showCovers: String(prefs.value("library/covers", false)) === "true"
    readonly property bool gridded: showCovers && view === "library"
    // The keys go back to the list, unless a box opened from the one closing
    // (the guide from Settings, from Ctrl+K or from the tour) has them now.
    function keysToList() {
        if (!guidePage.visible && !tour.visible && !help.visible)    // visible: from the start of its opening
            list.forceActiveFocus()
    }
    function setShowCovers(on) { showCovers = on; prefs.setValue("library/covers", on) }
    readonly property var rows: view === "kept" ? radio.kept
                              : addonPage ? (addonPage.source.rows || []).map(e => ({ kind: "entry", id: e.id, name: e.title, detail: e.detail || "", folder: !!e.folder }))
                              : view === "liked" ? likes.songs
                              : view === "search" ? searchRows
                              : view === "queue" ? player.upNext
                              : view === "tags" ? (tags.open === "" ? win.tagRows : tags.songs)
                              : view === "lists" ? (lists.open === "" ? lists.entries.concat([{ kind: "action", id: "newlist", name: qsTr("New list…") }]) : lists.songs)
                              : view === "imports" ? (imports.open === "" ? imports.entries : imports.rows)
                              : view === "books" ? [bookStats].concat(books.entries)
                              : view === "radio" ? (radio.searched ? radio.results : radio.open !== "" ? radio.channel
                                                    : radio.browse !== "" ? radio.browseRows : win.mixRows.concat(radio.home))
                              : view === "mixes" ? mixes.mixes
                              : view === "most" || view === "lately" || view === "rediscover" || view === "genre" ? madeRows
                              : online.results[view] !== undefined ? online.results[view]
                              // the playlists the user saved from there, until the user searches
                              : (view === "yt" || view === "sc") ? imports.entries.filter(e => e.from === view)
                              : homeTop.concat(library.entries).concat(homeBottom)
    readonly property var views: ["library", "liked", "queue", "lists", "tags", "yt", "sc", "imports", "books", "radio"]
    // The services songs came from, then the genres and the user's own tags.
    readonly property var tagRows: {
        const from = tags.entries.filter(e => serviceTags.includes(tagIcon(e.name)))
        if (from.length === 0)
            return tags.entries
        const rest = tags.entries.filter(e => !serviceTags.includes(tagIcon(e.name)))
        return [{ kind: "header", name: qsTr("Imported from") }].concat(from,
                rest.length > 0 ? [{ kind: "header", name: qsTr("Tags") }].concat(rest) : [])
    }
    // Your music, as v1 had it: a heading and Liked above the folders, and
    // below them the lists that open with a crumb back.
    readonly property var homeTop: [
        { kind: "header", name: qsTr("Your music") },
        { kind: "link", id: "liked", go: "liked", glyph: 0xf004, name: qsTr("Liked"), source: qsTr("%Ln songs", "", likes.songs.length) }
    ]
    readonly property var homeBottom: [
        { kind: "link", id: "mixes", go: "mixes", glyph: 0xf16a, name: qsTr("Your YouTube mixes"),
          source: mixes.mixes.length > 0 ? qsTr("%Ln mixes", "", mixes.mixes.length) : qsTr("Shift+Y on a song makes one") },
        { kind: "link", id: "kept", go: "kept", glyph: 0xf012, name: qsTr("Kept from the radio"), source: qsTr("%Ln songs", "", radio.kept.length) },
        { kind: "link", id: "imports", go: "imports", glyph: 0xf01c, name: qsTr("Imported playlists"), source: qsTr("%Ln imports", "", imports.entries.length) },
        { kind: "link", id: "lists", go: "lists", glyph: 0xf0ca, name: qsTr("Your lists"), source: qsTr("%Ln lists", "", lists.entries.length) },
        { kind: "link", id: "tags", go: "tags", glyph: 0xf02b, name: qsTr("Tags"), source: qsTr("%Ln tags", "", tags.entries.length) },
        { kind: "header", name: qsTr("Made for you") }
    ].concat(mixes.mixes.length > 0 ? [{ kind: "link", id: "resume-mix", go: "resume-mix", glyph: 0xf16a, mixId: mixes.mixes[0].id,
                                        name: qsTr("Mix: %1").arg((mixes.mixes[0].name || "").trim()), source: "YouTube" }] : []).concat([
        { kind: "link", id: "most", go: "most", glyph: 0xf04b, name: qsTr("Most played"), source: qsTr("from what you play") },
        { kind: "link", id: "lately", go: "lately", glyph: 0xf1da, name: qsTr("Not heard lately"), source: qsTr("liked, not played this month") },
        { kind: "link", id: "rediscover", go: "rediscover", glyph: 0xf074, name: qsTr("Rediscover"), source: qsTr("your songs not heard this month, at random") }
    ]).concat(search.matched >= 0 ? search.genres(3).map(g => ({
        kind: "link", id: "genre-" + g.genre, go: "genre", genre: g.genre, glyph: 0xf001, name: g.name,
        source: qsTr("%Ln songs", "", g.songs) })) : [])
    // One box finds everything, in one list: your music at once, your
    // stations, then YouTube and SoundCloud after a pause in typing, each
    // under its heading. A pasted link offers to import it.
    readonly property TextInput searchField: searchWrap.input
    readonly property TextInput commandField: commandBox.input
    readonly property TextInput tagField: tagFrame.input
    readonly property TextInput listName: listNameFrame.input
    readonly property string boxText: searchField.text.trim()
    readonly property bool boxLink: /^https?:\/\/\S+$/i.test(boxText)
    property string onlineAsked: ""
    readonly property var searchRows: {
        const q = boxText
        if (q === "")
            return []
        if (boxLink) {
            const host = q.replace(/^https?:\/\/(www\.|m\.)?/i, "").split("/")[0]
            return [{ kind: "header", name: qsTr("A link") },
                    { kind: "action", id: "import", glyph: 0xf01c, name: qsTr("Import this playlist"), source: host }]
        }
        const words = q.toLowerCase()
        if (win.viewBeforeSearch === "radio") {
            const found = [{ kind: "header", name: qsTr("Stations") }]
            for (const r of radio.home.filter(r => r.kind === "song" && (r.path || "").startsWith("radio:")
                                                   && ((r.name || "") + " " + (r.source || "")).toLowerCase().indexOf(words) >= 0))
                found.push(Object.assign({ group: "station" }, r))
            found.push({ kind: "action", id: "world", glyph: 0xf012, name: qsTr("Search the world's stations for “%1”").arg(q) })
            return found
        }
        const out = [{ kind: "header", name: qsTr("Your music") }]
        const mine = search.results
        if (mine.length === 0)
            out.push({ kind: "hint", name: search.query === searchField.text ? qsTr("Nothing in your music") : qsTr("Looking…") })
        for (let i = 0; i < mine.length; ++i)
            out.push(Object.assign({ group: "mine", at: i }, mine[i]))
        for (const src of ["yt", "sc"]) {
            out.push({ kind: "header", name: src === "yt" ? "YouTube" : "SoundCloud" })
            const found = online.results[src]
            if (!online.available)
                out.push({ kind: "hint", name: qsTr("Online songs need yt-dlp, which isn't installed") })
            else if (onlineAsked !== q)
                out.push({ kind: "hint", name: qsTr("Press Enter to search online") })
            else if (online.searching[src] === true)
                out.push({ kind: "hint", name: qsTr("Looking…") })
            else if (online.errors[src])
                out.push({ kind: "hint", problem: true, name: qsTr("The search didn't work: %1").arg(online.errors[src]) })
            else if (!found || found.length === 0)
                out.push({ kind: "hint", name: qsTr("Nothing found") })
            else
                for (const r of found)
                    out.push(Object.assign({ group: src }, r))
        }
        return out
    }
    // YouTube and SoundCloud, asked on Enter only: nothing half typed is sent.
    function askOnline() {
        const q = boxText
        if (view !== "search" || viewBeforeSearch === "radio" || q.length < 2 || boxLink || q === onlineAsked)
            return
        onlineAsked = q
        online.search("yt", q)
        online.search("sc", q)
    }
    // What an action row does.
    function runAction(e) {
        if (e.id === "import") {
            imports.importAny(boxText)
        } else if (e.id === "world") {
            const q = boxText
            show("radio")
            radio.search(q)
            list.currentIndex = 0
        }
    }

    // A library row's place in the library, from its place in the list.
    function lib(i) { return view === "library" ? i - homeTop.length : i }
    // The lists opened from Your music: a crumb leads back.
    readonly property var subViews: ["kept", "liked", "lists", "tags", "imports", "mixes", "radio", "yt", "sc", "most", "lately", "rediscover", "genre"]
    // The genre open, and its name as shown.
    property string genreOpen: ""
    property string genreName: ""
    // Most played or Not heard lately, read when opened.
    property var madeRows: []
    Connections {
        target: likes
        // A like or a not-for-me changes what is shown, but Rediscover keeps
        // its pick until opened again.
        function onChanged() { if (win.view === "most" || win.view === "lately") win.madeRows = likes.madeForYou(win.view) }
    }
    // The music icon is lit in Your music and in every list opened from it.
    readonly property string section: view.startsWith("page:") ? view : view === "books" ? "book" : view === "queue" ? ""
        : view === "radio" || (view === "search" && viewBeforeSearch === "radio") ? "radio" : "song"
    function openLink(go) {
        const e = rows[list.currentIndex] || {}
        if (go === "resume-mix") {
            mixes.start("yt:" + e.mixId, e.name)
        } else if (go === "genre") {
            genreOpen = e.genre
            genreName = e.name
            madeRows = search.genreSongs(e.genre)
            show("genre")
        } else {
            if (go === "most" || go === "lately" || go === "rediscover")
                madeRows = likes.madeForYou(go)
            show(go)
        }
    }
    // Back to Your music, the row that led here chosen.
    function backHome() {
        const from = view
        show("library")
        Qt.callLater(() => {
            for (let i = 0; i < rows.length; ++i)
                if (rows[i].kind === "link" && rows[i].go === from && (from !== "genre" || rows[i].genre === genreOpen)) {
                    list.currentIndex = i
                    return
                }
        })
    }
    // The user's YouTube mixes, atop the radio page (Shift+Y starts one).
    readonly property var mixRows: mixes.mixes.length > 0 ? [{ kind: "header", name: qsTr("YouTube mixes") }].concat(mixes.mixes) : []
    // A YouTube mix from the song chosen (or the one playing, or a
    // station's song).
    function startMix() {
        const e = win.rows[list.currentIndex]
        if (e && e.kind === "song" && e.path && !e.path.startsWith("radio:") && !e.path.startsWith("web:") && !e.path.startsWith("ext:"))
            return mixes.start(e.path, e.name)
        if (player.live && player.nowPlaying !== "")
            return mixes.start("", player.nowPlaying)
        if (player.active && !player.live)
            return mixes.start(player.path, player.title)
        say(qsTr("Choose a song to start a mix from"))
    }
    // A size as the user reads it: "73 MB", "1.2 GB".
    function megabytes(bytes) {
        const mb = bytes / 1000000
        return mb >= 1000 ? qsTr("%1 GB").arg((mb / 1000).toFixed(1)) : qsTr("%1 MB").arg(Math.round(mb))
    }
    // A time as the user reads it: "25 min", "3 h 10 min".
    function span(seconds) {
        const m = Math.round(seconds / 60)
        if (m < 1)
            return qsTr("under a minute")
        return m < 60 ? qsTr("%1 min").arg(m) : qsTr("%1 h %2 min").arg(Math.floor(m / 60)).arg(m % 60)
    }
    // Atop the books: the user's reading, and how the list is sorted.
    readonly property var bookStats: {
        const st = books.stats
        const order = books.sort === "title" ? qsTr("by title") : books.sort === "progress" ? qsTr("by how far read") : qsTr("last read first")
        const read = st.today > 0 || st.week > 0 || st.weekListened > 0 || st.streak > 0
            ? qsTr("Today %1 · this week %2").arg(win.span(st.today)).arg(win.span(st.week))
              + (st.weekListened > 0 ? " · " + qsTr("listened %1 today, %2 this week").arg(win.span(st.todayListened)).arg(win.span(st.weekListened)) : "")
              + (st.streak > 1 ? " · " + qsTr("%Ln days in a row", "", st.streak) : "")
            : qsTr("Your reading time is counted from here on")
        return { kind: "hint", name: read + "   ·   " + order + " (O)" }
    }
    // What a book has left at the user's pace, for its row.
    function bookLeft(e) {
        if (e.minutesLeft === undefined || e.minutesLeft < 0 || e.progress >= 0.995)
            return ""
        return (books.stats.measured ? "" : "~") + qsTr("%1 left").arg(win.span(e.minutesLeft * 60))
    }
    // A book open in the reader takes the keyboard.
    // A book can be open just to be listened to, the reader out of sight.
    property bool quietBook: false
    readonly property bool reading: books.openId !== "" && !quietBook

    // Song, Radio and Book each have their own player. `deck` is the one on
    // show; `mine`: what is loaded is its own.
    readonly property string deck: section === "" || section === "name" || addonPage ? (player.kind || (shown.song ? "song" : shown.radio ? "radio" : "book")) : section
    readonly property var aside: player.left[deck] || null
    // The text book last listened to or opened.
    property string lastBook: prefs.value("book/last", "")
    readonly property var deckBook: {
        const all = books.all
        for (let i = 0; i < all.length; ++i)
            if (all[i].contentId === (books.openId || lastBook))
                return all[i]
        for (let i = 0; i < all.length; ++i)
            if (all[i].lastRead > 0 && all[i].path !== "")
                return all[i]
        return null
    }
    // A book with text is read aloud by its own voice; a folder of audio
    // plays like any file. Which the Book player holds:
    readonly property bool folderBook: deck === "book" && deckBook !== null && deckBook.folderBook === true
    readonly property bool textBook: deck === "book" && !folderBook
    // The chosen folder book's own chapter, playing or set aside.
    readonly property bool loaded: player.active && player.kind === deck && (!folderBook || books.folderBookOf(player.path) === deckBook.contentId)
    readonly property bool setAside: aside !== null && (!folderBook || books.folderBookOf(aside.path) === deckBook.contentId)
    readonly property bool mine: !textBook && loaded
    readonly property string deckPath: mine ? player.path : textBook ? (deckBook ? deckBook.path : "") : setAside ? aside.path : folderBook ? deckBook.path : ""
    readonly property string deckTitle: mine ? player.title : textBook || (folderBook && !setAside) ? (deckBook ? deckBook.name : "") : setAside ? aside.title : ""
    readonly property bool deckFull: deckPath !== ""
    readonly property real deckPosition: mine ? player.position : setAside ? aside.position : 0
    readonly property real deckDuration: mine ? player.duration : setAside ? aside.duration : 0
    readonly property bool deckPlaying: textBook ? readAloud.reading && !readAloud.paused : mine && player.playing
    readonly property int jumpSeconds: jump
    property int jump: prefs.value("player/jump", 10)
    // Books have their own back and forward; songs keep the one above.
    property int bookBack: prefs.value("book/back", 10)
    property int bookForward: prefs.value("book/forward", 10)
    function jumpOf(direction) { return deck === "book" ? (direction < 0 ? bookBack : bookForward) : jump }
    property int lyricsOffset: prefs.value("lyrics/offset", 0)
    property bool lyricsLarge: prefs.value("lyrics/large", false) === true || prefs.value("lyrics/large", false) === "true"
    property bool lyricsAuto: prefs.value("lyrics/auto", false) === true || prefs.value("lyrics/auto", false) === "true"
    function openLyricsIfAsked() {
        if (lyricsAuto && player.playing && deck === "song" && !lyricsPanel.opened)
            lyricsPanel.open()
    }
    function setJump(seconds) {
        jump = Math.max(1, Math.min(600, seconds))
        prefs.setValue("player/jump", jump)
    }

    function playPause() {
        if (textBook)
            listen()
        else if (mine)
            player.togglePause()
        else if (setAside)
            player.resume(deck)
        else if (folderBook)
            playFolderBook(deckBook)
        else
            say(deck === "radio" ? qsTr("Pick a station from the list") : qsTr("Pick a song from the list"))
    }
    function deckStep(by) {
        if (textBook) {
            withBook(reader => reader.showChapter(books.chapter + by, 0))
            return
        }
        if (!mine) {
            if (folderBook && !setAside)
                return playFolderBook(deckBook)
            if (!setAside)
                return
            player.resume(deck)
        }
        by > 0 ? player.next() : player.previous()
    }
    // Back or forward by the seconds set. A file jumps exactly; a text read
    // aloud jumps whole sentences, about that long.
    function jumpBy(direction) {
        if (!textBook) {
            if (mine)
                player.seekBy(direction * jumpOf(direction) * 1000)
            return
        }
        if (!readAloud.reading)
            return
        const blocks = books.blocks
        let block = readAloud.block, sentence = readAloud.sentence, left = jumpOf(direction) * 2.6 * readAloud.speed
        while (left > 0) {
            sentence += direction
            while (sentence < 0 || sentence >= readAloud.sentencesOf(blocks[block] || "").length) {
                if (block + direction < 0 || block + direction >= blocks.length) {
                    left = 0
                    sentence = direction > 0 ? Math.max(0, readAloud.sentencesOf(blocks[block] || "").length - 1) : 0
                    break
                }
                block += direction
                sentence = direction > 0 ? 0 : readAloud.sentencesOf(blocks[block] || "").length - 1
            }
            if (left > 0)
                left -= (readAloud.sentencesOf(blocks[block] || "")[sentence] || "").split(/\s+/).length
        }
        const paused = readAloud.paused
        readAloud.start(blocks, block, sentence)
        if (paused)
            readAloud.pause()
    }
    // The text book, opened out of sight if it isn't open, then `then`.
    property var afterOpen: null
    function withBook(then) {
        if (readerLoader.item) {
            then(readerLoader.item)
            return
        }
        if (!deckBook) {
            say(qsTr("Pick a book from the list"))
            return
        }
        afterOpen = then
        quietBook = true
        if (!books.openBook(deckBook.contentId)) {
            quietBook = false
            afterOpen = null
            say(books.error)
        }
    }
    // An assistant's "play this book" (AI control): heard from where it was.
    function playBookById(id) {
        const book = books.all.find(b => b.contentId === id)
        if (!book || book.path === "")
            return false
        if (book.folderBook) {
            playFolderBook(book)
            return true
        }
        if (books.openId !== id) {
            if (books.openId !== "")
                shutBook()
            lastBook = id
            prefs.setValue("book/last", lastBook)
        }
        player.pause()
        withBook(reader => { if (!readAloud.reading) reader.readAloudToggle() })
        return true
    }
    // Every setting the Settings window shows, by "tab › group › name". Buttons
    // (folders, backups) aren't settings; the AI switch itself and keys stay
    // out of an assistant's reach.
    function settingRows() {
        const out = []
        const tabs = [[qsTr("Song"), settings.songRows], [qsTr("Radio"), settings.radioRows], [qsTr("Book"), settings.bookRows],
                      [qsTr("General"), settings.generalRows], [qsTr("Add-ons"), settings.addonRows]]
        for (const [tab, rows] of tabs) {
            let group = ""
            for (const row of rows()) {
                group = row.head || group
                if (row.kind === "link" || row.label === qsTr("AI control") || row.label === qsTr("Last.fm key, for its tags"))
                    continue
                out.push({ name: tab + " › " + group + " › " + row.label, row: row })
            }
        }
        return out
    }
    function settingText(row) {
        const note = row.note ? "  (" + row.note + ")" : ""
        if (row.kind === "switch")
            return (row.on ? "on" : "off") + note
        if (row.kind === "chips")
            return row.names[row.chosen] + "  [choices: " + row.names.join(", ") + "]" + note
        if (row.kind === "stepper")
            return row.value + (row.type ? "" : "  [set: more or less]") + note
        return row.value + note
    }
    function changeSetting(name, value) {
        const found = settingRows().find(s => s.name.toLowerCase() === name.toLowerCase())
        if (!found)
            return { ok: false, said: "No such setting; list them first" }
        const row = found.row, v = value.trim().toLowerCase()
        if (row.kind === "switch") {
            if (v !== "on" && v !== "off")
                return { ok: false, said: "This one takes on or off" }
            if (row.on !== (v === "on"))
                row.run(1)
        } else if (row.kind === "chips") {
            const at = row.names.findIndex(n => n.toLowerCase() === v)
            if (at < 0)
                return { ok: false, said: "Choose one of: " + row.names.join(", ") }
            row.pick(at)
        } else if (row.kind === "stepper" && !row.type) {
            if (v !== "more" && v !== "less")
                return { ok: false, said: "This one takes more or less" }
            v === "more" ? row.more() : row.less()
        } else if (row.kind === "stepper") {
            row.type(value.trim())
        } else {
            row.commit(value.trim())
        }
        const now = settingRows().find(s => s.name === found.name)
        return { ok: true, said: found.name + ": " + (now ? settingText(now.row) : "changed") }
    }
    // What an assistant asks of the window (AI control). "" leaves it to the
    // player itself.
    function aiDo(text) {
        const r = JSON.parse(text)
        const yes = said => JSON.stringify({ ok: true, said: said })
        const no = said => JSON.stringify({ ok: false, said: said })
        const stations = rows => rows.filter(x => (x.path || "").startsWith("radio:")).slice(0, 25)
                                     .map(x => ({ id: x.path, name: x.name, about: x.source || "" }))
        const aloud = typeof readAloud !== "undefined" && readAloud.reading
        const bookName = deckBook ? deckBook.name : ""
        const list50 = rows => yes(JSON.stringify(rows.slice(0, 50)))
        const sameName = (a, b) => a.toLowerCase() === String(b || "").trim().toLowerCase()
        const named = () => {
            const titles = {}
            for (const id in r.names || {})
                if (r.names[id] !== "")
                    titles[id] = r.names[id]
            player.setTitles(titles)
            for (const id of r.ids)
                online.remember(id)
        }
        switch (r.do) {
        case "books":
            return yes(JSON.stringify(books.all.filter(b => b.path !== "").slice(0, 200)
                .map(b => ({ id: "book:" + b.contentId, name: b.name, author: b.folderBook ? "" : b.source }))))
        case "book_state":
            if (aloud || (player.active && player.kind === "book"))
                return yes("Playing the book " + bookName)
            if (typeof readAloud !== "undefined" && readAloud.error !== "")
                return no(readAloud.error)
            return JSON.stringify({ ok: true, pending: true, said: "Opening" })
        case "up_next":
            return list50(player.upNext.map(e => e.name))
        case "up_next_add":
            named()
            player.addToEnd(r.ids)
            return yes("Added to Up next: " + r.ids.length)
        case "lists":
            return list50(lists.entries.map(l => ({ name: l.name, about: l.source || "" })))
        case "list_add": {
            if (!lists.available || String(r.name || "").trim() === "")
                return no("Name a list")
            named()
            const added = lists.add(lists.create(String(r.name).slice(0, 100)), r.ids)
            return yes("Added to the list " + r.name + ": " + added)
        }
        case "tags":
            return list50(tags.entries.map(t => t.name))
        case "tag_add": {
            const name = String(r.name || "").trim().slice(0, 100)
            if (!tags.available || name === "")
                return no("Name a tag")
            named()
            let put = 0
            for (const id of r.ids)    // toggle takes off a tag already there
                if (!tags.tagsFor([id]).some(t => t.all && sameName(t.name, name)) && tags.toggle([id], name))
                    put++
            return yes("Tagged " + name + ". Newly tagged: " + put)
        }
        case "kept":
            return list50(radio.kept.map(k => ({ name: k.name, from: k.source })))
        case "settings":
            return yes(settingRows().map(s => s.name + ": " + settingText(s.row)).join("\n"))
        case "set": {
            const done = changeSetting(r.name || "", r.value || "")
            return JSON.stringify(done)
        }
        case "stations":
            radio.wake()
            return yes(JSON.stringify(stations(radio.home)))
        case "radio_search":
            if (!shown.radio)
                return no("Radio is hidden in Songbook's settings")
            show("radio")
            radio.search(r.words || "")
            return JSON.stringify({ ok: true, pending: true, said: "Searching" })
        case "radio_results":
            if (radio.searching)
                return JSON.stringify({ ok: true, pending: true, said: "Still searching" })
            return radio.error !== "" ? no(radio.error) : yes(JSON.stringify(stations(radio.results)))
        case "play": {
            const id = (r.ids || [])[0] || ""
            if (id.startsWith("yt:")) {
                const ids = r.ids.filter(x => /^yt:[-\w]{11}$/.test(x))
                if (ids.length === 0)
                    return no("Not a YouTube id; search first")
                const titles = {}
                r.ids.forEach((x, i) => { if ((r.names || [])[i]) titles[x] = String(r.names[i]).slice(0, 300) })
                player.setTitles(titles)
                player.playQueue(ids)
                return yes("Playing from YouTube: " + (titles[ids[0]] || ids[0]) + " (" + ids.length + " queued)")
            }
            const from = id.startsWith("list:") ? lists : id.startsWith("tag:") ? tags : null
            if (from) {
                const found = from.entries.find(e => sameName(e.name, id.slice(id.indexOf(":") + 1)))
                if (!found)
                    return no("No " + (from === lists ? "list" : "tag") + " of that name")
                const open = e => from === lists ? lists.openList(e.id) : tags.openTag(e.name)
                const was = from === lists ? lists.entries.find(e => e.id === lists.open)
                                           : (tags.open !== "" ? { name: tags.open } : undefined)
                open(found)
                const titles = {}
                for (const song of from.songs)
                    titles[song.path] = song.name
                player.setTitles(titles)
                const songs = from.playableFrom(0)
                if (was)
                    open(was)
                else
                    from === lists ? lists.closeList() : tags.closeTag()
                if (songs.length === 0)
                    return no("Nothing in it can be played")
                player.playQueue(songs)
                return yes("Playing " + found.name + ", songs: " + songs.length)
            }
            if (!id.startsWith("radio:"))
                return ""
            const found = radio.results.concat(radio.home).find(x => x.path === id)
            if (!found)
                return no("Search for that station first")
            const titles = {}
            titles[id] = found.name
            player.setTitles(titles)
            player.playQueue([id])
            return yes("Playing the station " + found.name)
        }
        case "volume":
            if (r.level !== undefined)
                player.volume = Math.max(0, Math.min(100, Math.round(r.level)))
            return yes("Volume " + player.volume)
        case "shuffle":
            if (player.shuffle !== !!r.on)
                player.toggleShuffle()
            return yes("Shuffle " + (player.shuffle ? "on" : "off"))
        case "repeat":
            if (!["off", "all", "one"].includes(r.mode))
                return no("Repeat takes off, all or one")
            for (let i = 0; i < 3 && player.repeat !== r.mode; ++i)
                player.cycleRepeat()
            return yes("Repeat " + player.repeat)
        case "like":
            if (!player.active || player.kind === "book")
                return no("No song or station is playing")
            likePlaying()
            return yes("Liked or unliked: " + player.title)
        case "seek":
            if (aloud)
                jumpBy(r.seconds < 0 ? -1 : 1)
            else if (player.active && !player.live)
                player.seekBy((r.seconds || 0) * 1000)
            else
                return no("Nothing to move in")
            return yes("Moved")
        case "speed":
            if (typeof readAloud === "undefined")
                return no("No speed to set")
            readAloud.speed = r.times
            return yes("Book speed " + readAloud.speed)
        case "show": {
            const page = ({ songs: "library", radio: "radio", books: "books", upnext: "queue", liked: "liked" })[r.page]
            if (!page)
                return no("Pages: songs, radio, books, upnext, liked")
            show(page)
            return view === page ? yes("Showing " + r.page) : no("That page is switched off")
        }
        case "now":
            return aloud ? yes("Reading aloud: " + bookName + ", chapter " + (books.chapter + 1) + " of " + books.chapters.length) : ""
        case "next":
        case "previous":
            if (!aloud)
                return ""
            deckStep(r.do === "next" ? 1 : -1)
            return yes("Chapter " + (books.chapter + 1) + " of " + bookName)
        }
        return ""
    }
    // A folder of audio: its chapters as the queue, from the one last heard.
    function playFolderBook(book, chapter) {
        if (books.openId !== "")
            shutBook()
        else
            readAloud.stop()
        lastBook = book.contentId
        prefs.setValue("book/last", lastBook)
        player.playQueueAt(books.filesOf(book.contentId), chapter === undefined ? books.chapterOf(book.contentId) : chapter)
    }
    // The open book put away, its place and time kept.
    function shutBook() {
        if (readerLoader.item)
            readerLoader.item.close()
        else {
            readAloud.stop()
            books.closeBook()
        }
    }
    function holding(book) {
        if (books.openId !== "" && books.openId !== book.contentId)
            shutBook()
        lastBook = book.contentId
        prefs.setValue("book/last", lastBook)
    }
    function listenTo(book) {
        if (book.folderBook)
            return playFolderBook(book)
        holding(book)
        if (!(readAloud.reading && !readAloud.paused))
            listen()
    }
    function chaptersFor(book) {
        holding(book)
        if (book.folderBook)
            folderChapters.open()
        else
            showText(reader => reader.showContents())
    }
    function takeOff(book) {
        if (lastBook === book.contentId) {
            lastBook = ""
            prefs.setValue("book/last", "")
        }
        books.takeOffContinue(book.contentId)
    }
    function trashBook(book) {
        if (book.folderBook && player.kind === "book" && books.folderBookOf(player.path) === book.contentId)
            player.stop()
        if (books.removeBook(book.contentId, audiobooks.filesOf(book.contentId)))
            say(qsTr("Moved “%1” to the trash").arg(book.name), () => books.undoRemove())
        else
            say(qsTr("It couldn't be moved to the trash"))
    }
    function listen() {
        if (player.playing)
            player.pause()
        withBook(reader => reader.readAloudToggle())
    }
    function showText(then) {
        withBook(reader => {
            quietBook = false
            reader.forceActiveFocus()
            if (then)
                then(reader)
        })
    }
    function markBook() {
        if (folderBook) {
            if (!mine)
                say(qsTr("Listen first, then mark the spot"))
            else {
                books.markFolder(deckBook.contentId, player.path, player.position)
                say(qsTr("Bookmarked"))
            }
            return
        }
        if (!readerLoader.item || !readAloud.reading) {
            say(qsTr("Listen first, then mark the spot"))
            return
        }
        if (books.addBookmark(books.chapter, readAloud.block, "") !== "")
            say(qsTr("Bookmarked"))
    }
    Connections {
        target: books
        function onBookChanged() {
            if (books.openId === "") {
                win.quietBook = false
                return
            }
            win.lastBook = books.openId
            prefs.setValue("book/last", books.openId)
        }
    }

    // Going between Song, Radio and Book, the page slides in from that side.
    property real slide: 0
    property string slidFrom: "song"
    onDeckChanged: {
        const order = ["song", "radio", "book"]
        const way = order.indexOf(deck) - order.indexOf(slidFrom)
        slidFrom = deck
        if (way !== 0) {
            slideIn.from = way > 0 ? 90 : -90
            slideIn.restart()
        }
    }
    NumberAnimation { id: slideIn; target: win; property: "slide"; to: 0; duration: 220; easing.type: Easing.OutCubic }
    readonly property bool onlineView: view === "yt" || view === "sc"
    // The open import's songs not yet saved (counted again as it changes).
    readonly property var toSave: view === "imports" && imports.open !== "" && imports.rows.length >= 0 ? imports.toDownload(imports.open) : []
    function saveAll(id, name) {
        const own = String(prefs.value("downloads/listFolder", false)) === "true"
        const n = downloads.downloadAll(imports.toDownload(id), own ? name : "")
        win.say(n > 0 ? qsTr("Saving %Ln songs, one at a time", "", n) : qsTr("All of them are saved already"))
    }
    // Inside a radio channel the box steps aside for the crumb back.
    readonly property bool boxView: view === "search" || onlineView || view === "books"
                                    || (view === "radio" && radio.open === "" && (radio.browse === "" || radio.browse === "countries" || radio.browse === "tags"))
    // While the search box has the keyboard, single keys type rather than act.
    readonly property bool typing: searchField.activeFocus || tagBox.opened || importBox.opened || stationBox.opened || listBox.opened || bookDetails.opened || folderChapters.opened || reading || addonBox.opened || guidePage.opened || tour.opened
                                   || rowMenu.opened
    property string viewBeforeSearch: "library"

    function startSearch() {
        if (addonPage) {    // the box is this page's own
            searchField.forceActiveFocus()
            searchField.selectAll()
            return
        }
        // In YouTube or SoundCloud, / types a search for that source.
        if (view !== "books" && !(view === "radio" && (radio.browse === "countries" || radio.browse === "tags"))) {
            if (view !== "search")
                viewBeforeSearch = view
            show("search")
        }
        searchField.forceActiveFocus()
        searchField.selectAll()
    }
    // Enter in the box: an online search, or play the song picked.
    function submitBox() {
        if (addonPage) {
            addonPage.source.search(searchField.text)
            searchField.focus = false
            list.currentIndex = 0
        } else if (view === "radio" && (radio.browse === "countries" || radio.browse === "tags")) {
            searchField.focus = false
            openCurrent()
        } else if (view === "radio") {
            searchField.text.trim() === "" ? radio.clear() : radio.search(searchField.text)
            list.currentIndex = 0
            searchField.focus = false
        } else if (view === "search" && boxLink) {
            searchField.focus = false
            imports.importAny(boxText)
        } else if (view === "search") {
            // Enter asks online at once, and hands the keys to the list.
            askOnline()
            searchField.focus = false
            if (!selectable(list.currentIndex))
                toEnd(false)
        } else {
            searchField.focus = false
            openCurrent()
        }
    }
    // The names of the songs on show, for the player to show online songs by.
    function nameSongs() {
        const names = {}
        for (const e of win.rows)
            if (e.kind === "song" && e.path)
                names[e.path] = e.name
        player.setTitles(names)
    }
    // The songs from the chosen one on, within its own group when the list
    // has groups (a search: your music, YouTube, SoundCloud).
    function songsFromHere() {
        const out = []
        const group = (win.rows[list.currentIndex] || {}).group
        for (let i = list.currentIndex; i < win.rows.length; ++i)
            if (win.rows[i].kind === "song" && win.rows[i].playable !== false && win.rows[i].path && win.rows[i].group === group)
                out.push(win.rows[i].path)
        return out
    }
    function endSearch() {
        searchField.focus = false
        if (view === "search")
            show(viewBeforeSearch)
    }
    property string notice: ""
    // Waiting for sound long enough to be worth saying (a file on disk opens
    // in less than this).
    property bool waitingSound: false
    Timer { interval: 250; repeat: true; running: player.connecting; onTriggered: win.waitingSound = true
            onRunningChanged: if (!running) win.waitingSound = false }
    // How long YouTube still makes the song playing wait, in seconds.
    property int waitLeft: 0
    Timer {
        interval: 250; repeat: true; triggeredOnStart: true
        running: player.connecting && online.waits[player.path] !== undefined
        onTriggered: win.waitLeft = Math.max(0, Math.ceil((online.waits[player.path] - Date.now()) / 1000))
        onRunningChanged: if (!running) win.waitLeft = 0
    }
    // The song playing, shown in its place: its folder, or else up next.
    property string seekingSong: ""
    function showPlaying() {
        if (!player.active)
            return
        const path = player.path
        if (player.live) {
            show("radio")
            return
        }
        if (path.indexOf(library.root + "/") !== 0) {
            show("queue")
            list.currentIndex = 0
            return
        }
        const parts = path.slice(library.root.length + 1).split("/").slice(0, -1)
        const open = library.openFolders.slice()
        for (let i = 1; i <= parts.length; ++i) {
            const folder = parts.slice(0, i).join("/")
            if (open.indexOf(folder) < 0)
                open.push(folder)
        }
        show("library")
        seekingSong = path
        library.setOpenFolders(open)
        chooseSought()
    }
    function chooseSought() {
        if (seekingSong === "" || view !== "library")
            return
        for (let i = 0; i < library.entries.length; ++i) {
            if (library.entries[i].path === seekingSong) {
                seekingSong = ""
                list.currentIndex = i + homeTop.length
                list.positionViewAtIndex(i + homeTop.length, ListView.Center)
                return
            }
        }
    }
    Connections { target: library; function onEntriesChanged() { Qt.callLater(win.chooseSought) } }

    // A passing word, bottom right; with an undo, it offers Undo and stays
    // a little longer.
    property var undoAction: null
    function say(text, undo) {
        notice = text
        undoAction = undo || null
        noticeTimer.interval = undo ? 6000 : 3500
        noticeTimer.restart()
    }
    function undoLast() {
        const undo = undoAction
        undoAction = null
        notice = ""
        if (undo)
            undo()
    }
    Timer { id: noticeTimer; interval: 3500; onTriggered: { win.notice = ""; win.undoAction = null } }

    function show(name) {
        if (view === name)
            return
        if (name.startsWith("page:") ? !pages.some(p => "page:" + p.id === name) : !shown[kindOfView(name)])
            return
        view = name
        list.currentIndex = 0
        // The box holds what this view searched for.
        if (name === "books") {
            books.scan()
            searchField.text = books.filter
        }
        if (name === "yt" || name === "sc" || name === "radio")
            searchField.text = boxQueries[name] || ""
        else if (name === "search")
            searchField.text = search.query
        else if (name !== "books")
            searchField.text = ""
        if (addonPage)
            addonPage.source.home()
    }
    property var boxQueries: ({})
    // Going anywhere puts the list back in place of the lyrics.
    onViewChanged: { lyricsPanel.close(); viewFade.restart(); Qt.callLater(keepToShown); if (view === "radio") radio.wake() }
    // The card coming up shows the words of what plays, when asked to.
    onVisibleChanged: if (visible) openLyricsIfAsked()
    NumberAnimation { id: viewFade; target: list; property: "opacity"; from: 0.2; to: 1; duration: 160; easing.type: Easing.OutCubic }

    // Record a station: the one named, else the one playing.
    function record(key, name) {
        recorder.start(key, name)
        win.say(qsTr("Recording “%1” into Music/Recordings").arg(name))
    }
    function toggleRecording() {
        if (typeof recorder === "undefined") return
        if (recorder.recording) recorder.stop()
        else if (player.live) win.record(player.path, player.title)
        else win.say(qsTr("Play a station first, then record it"))
    }
    // What a browser has on is looked at when the card comes forward.
    onActiveChanged: if (active && typeof handoff !== "undefined") handoff.look()
    Connections {
        target: typeof recorder !== "undefined" ? recorder : null
        function onSaved(path) { win.say(qsTr("Recording saved in Music/Recordings")); library.reload() }
        function onFailed(why) { win.say(qsTr("Couldn't record: %1").arg(why)) }
    }
    Connections {
        target: typeof handoff !== "undefined" ? handoff : null
        function onFailed(why) { win.say(why) }
    }

    function likeCurrent() {
        const e = win.rows[list.currentIndex]
        if (!e || e.kind !== "song")
            return
        if ((e.path || "").startsWith("ext:"))
            return win.say(qsTr("An add-on’s sound can’t be liked yet"))
        if (!likes.available) {
            win.say(qsTr("Likes aren't being saved"))
            return
        }
        const keep = list.currentIndex
        const wasLiked = e.liked || win.view === "liked"
        online.remember(e.contentId || e.path)
        radio.remember(e.contentId || e.path)
        likes.toggle(e.path, e.contentId)
        list.currentIndex = Math.min(keep, list.count - 1)
        if (wasLiked)
            win.say(qsTr("No longer liked: “%1”").arg(e.name), () => likes.toggle(e.path, e.contentId))
    }

    readonly property bool playingLiked: player.path !== ""
        && likes.entries.some(e => e.path === player.path || e.contentId === player.path)
    function likePlaying() {
        if (!player.active) {
            win.say(qsTr("Nothing is playing"))
            return
        }
        if (player.path.startsWith("ext:"))
            return win.say(qsTr("An add-on’s sound can’t be liked yet"))
        if (!likes.available) {
            win.say(qsTr("Likes aren't being saved"))
            return
        }
        online.remember(player.path)
        radio.remember(player.path)
        const was = win.playingLiked
        likes.toggle(player.path, "")
        win.say(was ? qsTr("No longer liked: “%1”").arg(player.title) : qsTr("Liked “%1”").arg(player.title))
    }

    // The list on show written out for other players: the chosen folder in
    // Your music, else the songs on show; into Music/Exports.
    function exportShown(format) {
        const e = win.rows[list.currentIndex]
        let name, rows
        if (win.view === "library") {
            if (!e || e.kind !== "folder") {
                win.say(qsTr("Choose a folder or open a list to export"))
                return
            }
            name = e.name
            rows = library.songsAt(win.lib(list.currentIndex)).map(p => ({ kind: "song", path: p, name: p.split("/").pop().replace(/\.[^.]+$/, "") }))
        } else {
            name = win.crumb !== "" ? win.crumb.split(" / ").pop() : win.placeText
            rows = win.rows
        }
        const file = exports.write(name, rows, format)
        win.say(file !== "" ? qsTr("Saved “%1” in %2").arg(file.split("/").pop()).arg(exports.folder)
                            : qsTr("Nothing here to export"))
    }

    // "Not for me" (👎): faded in lists, skipped when it comes up, left out
    // of what is made for the user. The song playing goes on to the next.
    function isNotForMe(e) {
        return !!e && (likes.notForMe[e.path || ""] === true || likes.notForMe[e.contentId || ""] === true)
    }
    function notForMeCurrent() {
        const e = win.rows[list.currentIndex]
        if (!e || e.kind !== "song" || (e.path || "").startsWith("radio:") || (e.path || "").startsWith("web:") || (e.path || "").startsWith("ext:"))
            return
        if (!likes.available) {
            win.say(qsTr("Likes aren't being saved"))
            return
        }
        online.remember(e.contentId || e.path)
        const on = likes.toggleNotForMe(e.path, e.contentId || "")
        if (on && e.path === player.path && player.queueIndex < player.queueLength - 1)
            player.next()
        win.say(on ? qsTr("Not for you: “%1”").arg(e.name) : qsTr("For you after all: “%1”").arg(e.name),
                on ? () => likes.toggleNotForMe(e.path, e.contentId || "") : null)
    }
    property int skippedInARow: 0
    Connections {
        target: player
        function onSongChanged() {
            if (!likes.notForMe[player.path] || win.skippedInARow >= player.queueLength
                    || player.queueIndex >= player.queueLength - 1) {
                win.skippedInARow = 0
                return
            }
            win.skippedInARow++
            Qt.callLater(player.next)
        }
    }

    function clock(ms) {
        const s = Math.max(0, Math.floor(ms / 1000))
        return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0")
    }

    // Open a folder, or play a song and the songs after it in this folder.
    function openCurrent() {
        const e = win.rows[list.currentIndex]
        if (!e)
            return
        if (e.kind === "link")
            return win.openLink(e.go)
        if (e.kind === "entry") {
            if (e.folder) {
                win.addonPage.source.open(e.id)
                list.currentIndex = 0
            } else {
                win.addonPage.source.play(e.id)
            }
            return
        }
        if (e.kind === "heard" && win.view === "kept")
            return win.findOnYouTube(e.name)
        if (e.kind === "mix" && win.view === "mixes")
            return mixes.start("yt:" + e.id, e.name)
        if (win.view === "radio") {
            if (e.kind === "browse") {
                if (e.action === "discover") radio.discover()
                else if (e.action === "countries") radio.showCountries()
                else if (e.action === "tags") radio.showTags()
                else if (e.action === "country") radio.openCountry(e.code, e.name.replace("★ ", ""))
                searchField.text = ""
                list.currentIndex = 0
            } else if (e.kind === "mix") {
                mixes.start("yt:" + e.id, e.name)
            } else if (e.kind === "heard") {
                win.findOnYouTube(e.name)
            } else if (e.kind === "country") {
                radio.openCountry(e.code, e.plain)
                searchField.text = ""
                list.currentIndex = 0
            } else if (e.kind === "tag") {
                radio.openTag(e.plain)
                searchField.text = ""
                list.currentIndex = 0
            } else if (e.kind === "channel") {
                radio.openChannel(e.path)
                list.currentIndex = 0
            } else if (e.kind !== "song") {
                return
            } else if (radio.open !== "" && radioSong(e.path)) {
                // A channel's songs play on from the one picked.
                win.nameSongs()
                player.playQueue(win.songsFromHere().filter(p => radioSong(p)))
            } else {
                // A station: the list's stations become the queue, so next
                // and previous (and the media keys) move between them.
                radio.remember(e.path)
                win.nameSongs()
                const stations = win.rows.filter(r => r.kind === "song" && (r.path || "").startsWith("radio:")).map(r => r.path)
                const unique = stations.filter((p, i) => stations.indexOf(p) === i)
                player.playQueueAt(unique, Math.max(0, unique.indexOf(e.path)))
            }
        } else if (win.view === "books") {
            if (e.kind === "collection") {
                const keep = list.currentIndex
                books.toggleCollection(e.name)
                list.currentIndex = keep
                return
            }
            if (e.kind === "missing") {
                const keep = list.currentIndex
                books.toggleMissing()
                list.currentIndex = keep
                return
            }
            if (e.folderBook) {
                win.playFolderBook(e)
                return
            }
            win.quietBook = false
            if (books.openId === e.contentId && readerLoader.item)
                readerLoader.item.forceActiveFocus()
            else if (!books.openBook(e.contentId))
                win.say(books.error)
        } else if (win.onlineView && e.kind === "import") {
            win.show("imports")
            imports.openImport(e.id)
            list.currentIndex = 0
        } else if (win.onlineView) {
            win.nameSongs()
            player.playQueue(win.songsFromHere())
        } else if (win.view === "imports") {
            if (e.kind === "import") {
                imports.openImport(e.id)
                list.currentIndex = 0
            } else if (e.playable) {
                win.nameSongs()
                player.playQueue(imports.playableFrom(list.currentIndex))
            } else {
                win.say(e.status !== "pending" ? qsTr("Not found yet") : imports.openSearched ? qsTr("Still looking for this one") : qsTr("Not looked for on YouTube yet"))
            }
        } else if (win.view === "lists") {
            if (e.id === "newlist") {
                listBox.ask("new")
            } else if (e.kind === "list") {
                lists.openList(e.id)
                list.currentIndex = 0
            } else if (e.playable) {
                win.nameSongs()
                player.playQueue(lists.playableFrom(list.currentIndex))
            } else {
                win.say(qsTr("Online songs can't play here yet"))
            }
        } else if (win.view === "tags") {
            if (e.kind === "tag") {
                tags.openTag(e.name)
                list.currentIndex = 0
            } else if (e.playable) {
                win.nameSongs()
                player.playQueue(tags.playableFrom(list.currentIndex))
            } else {
                win.say(qsTr("Online songs can't play here yet"))
            }
        } else if (win.view === "queue") {
            player.jumpTo(e.index)
        } else if (win.view === "search") {
            if (e.kind === "action") {
                win.runAction(e)
            } else if (e.group === "mine") {
                player.playQueue(search.songsFrom(e.at))
            } else if (e.group === "station") {
                radio.remember(e.path)
                win.nameSongs()
                const stations = win.rows.filter(r => r.group === "station").map(r => r.path)
                player.playQueueAt(stations, Math.max(0, stations.indexOf(e.path)))
            } else if (e.kind === "song") {
                win.nameSongs()
                player.playQueue(win.songsFromHere())
            }
        } else if (win.view === "most" || win.view === "lately" || win.view === "rediscover" || win.view === "genre") {
            win.nameSongs()
            player.playQueue(win.songsFromHere())
        } else if (win.view === "liked") {
            if (e.playable) {
                win.nameSongs()
                player.playQueue(likes.playableFrom(list.currentIndex))
            }
            else
                win.say(qsTr("Online songs can't play here yet"))
        } else if (e.kind === "folder") {
            library.toggle(win.lib(list.currentIndex))
        } else {
            player.playQueue(library.songsFrom(win.lib(list.currentIndex)))
        }
    }

    // The songs the row under the cursor stands for: a song, or all of a folder.
    function songsHere() {
        const e = win.rows[list.currentIndex]
        if (!e || (e.kind !== "song" && e.kind !== "folder"))
            return []
        if (win.view === "library")
            return library.songsAt(win.lib(list.currentIndex))
        return e.path ? [e.path] : []
    }
    function addToUpNext(next) {
        const songs = win.songsHere()
        if (songs.length === 0)
            return
        win.nameSongs()
        if (next) {
            player.playNext(songs)
            win.say(qsTr("Playing next: %Ln songs", "", songs.length))
        } else {
            player.addToEnd(songs)
            win.say(qsTr("Added %Ln songs to up next", "", songs.length))
        }
    }
    function radioSong(path) { return path.startsWith("web:") }
    // A song heard on the radio, looked for on YouTube: there F likes it and
    // D saves it, as any song found there.
    // Live stations on YouTube matching what's in the box.
    function findStationsOnYouTube() {
        const words = searchField.text.trim()
        if (words === "") {
            searchField.forceActiveFocus()
            say(qsTr("Type what you want to hear, then press the YouTube button"))
            return
        }
        if (view !== "radio")
            show("radio")
        searchField.text = words
        searchField.focus = false
        radio.searchYouTube(words)
        list.currentIndex = 0
    }
    // What a radio song's lookup found; any of them saved is tagged Radio.
    property string radioWords: ""
    property var radioFound: ({})
    Connections {
        target: online
        function onResultsChanged() {
            if (win.radioWords !== "" && searchField.text === win.radioWords)
                for (const song of online.results.yt || [])
                    win.radioFound[song.path] = true
        }
    }
    Connections {
        target: typeof downloads !== "undefined" ? downloads : null
        function onFinished(key, path) {
            if (win.radioFound[key] && tags.available && !tags.tagsAt(path).some(t => t.toLowerCase() === "radio"))
                tags.toggle([path], "Radio")
        }
    }
    function findOnYouTube(title) {
        const words = radio.songQuery(title)
        if (words === "")
            return
        show("yt")
        searchField.text = words
        radioWords = words
        online.search("yt", words)
        list.currentIndex = 0
        say(qsTr("Looking for “%1” on YouTube").arg(words))
    }
    // The song the station plays now: Y finds it, M keeps it.
    function stationSong() {
        return player.live && player.nowPlaying !== "" ? player.nowPlaying : ""
    }
    function removeFromUpNext() {
        if (win.view === "books") {
            const action = win.actionsFor(list.currentIndex).filter(a => a.id === "remove")[0]
            if (action)
                action.run()
            return
        }
        const e = win.rows[list.currentIndex]
        if (win.view === "tags" && tags.open === "") {
            if (e && e.kind === "tag") {
                const at = list.currentIndex
                tags.remove(e.name)
                win.say(qsTr("Deleted the tag “%1”").arg(e.name), () => tags.undo())
                list.currentIndex = Math.max(0, Math.min(at, list.count - 1))
            }
            return
        }
        if (win.view === "lists") {
            if (!e || e.id === "newlist")
                return
            const at = list.currentIndex
            if (e.kind === "list") {
                lists.remove(e.id)
                win.say(qsTr("Deleted the list “%1”").arg(e.name), () => lists.undo())
            } else {
                lists.removeAt(at)
                win.say(qsTr("Removed “%1” from the list").arg(e.name), () => lists.undo())
            }
            list.currentIndex = Math.max(0, Math.min(at, list.count - 1))
        } else if (win.view === "radio")
            win.radioRemove()
        else if (win.view === "queue" && e && !e.current) {
            const path = e.path, at = e.index
            player.removeAt(at)
            win.say(qsTr("Removed “%1” from Up next").arg(e.name), () => {
                player.addToEnd([path])
                const last = player.queueLength - 1
                player.move(last, at - last)
            })
        }
        else if (win.view === "mixes" && e && e.kind === "mix") {
            mixes.forget(e.id)
            win.say(qsTr("Let the mix “%1” go").arg(e.name))
        }
        else if (win.view === "imports" && e && e.kind === "import") {
            imports.remove(e.id)
            win.say(qsTr("Removed the import “%1”").arg(e.name), () => imports.undo())
        }
    }

    Connections {
        target: imports
        // Gone in, but not whole: said a little longer.
        function onNoted(text) { Qt.callLater(() => win.say(text)) }
        function onImported(id, name, songs) {
            importBox.close()
            win.show("imports")
            imports.openImport(id)
            list.currentIndex = 0
            win.say(qsTr("Imported “%1”: %Ln songs", "", songs).arg(name))
        }
        function onFailed(reason) { win.say(reason) }
    }
    Connections {
        target: mixes
        function onStarted(name) { win.say(qsTr("A YouTube mix from “%1”").arg(name)) }
        function onFailed(reason) { win.say(reason) }
    }
    function clearUpNext() {
        const gone = player.clearUpNext()
        if (gone.length > 0)
            say(qsTr("Cleared %Ln songs from Up next", "", gone.length), () => player.addToEnd(gone))
    }
    // A row of Up next let go on another: it takes that place.
    function dropInUpNext(from, to) {
        const a = rows[from], b = rows[to]
        if (!a || !b)
            return
        const at = list.contentY
        if (view === "lists" ? lists.move(from, to) : player.moveTo(a.index, b.index)) {
            list.currentIndex = to
            list.contentY = at
        }
    }
    function moveInUpNext(by) {
        const e = win.rows[list.currentIndex]
        const at = list.currentIndex
        if (win.view === "queue" && e && player.move(e.index, by) >= 0)
            list.currentIndex += by
        else if (win.view === "lists" && lists.open !== "" && lists.move(at, at + by))
            list.currentIndex = at + by
    }

    function downloadCurrent() {
        const e = win.rows[list.currentIndex]
        if (e && e.kind === "song")
            downloadSong(e.path, e.name)
    }
    function isOnlineSong(path) { return !!path && (path.startsWith("yt:") || path.startsWith("sc:")) }
    // An online song into the music folder: D, or its download button.
    function downloadSong(path, name) {
        if (!isOnlineSong(path)) {
            win.say(qsTr("Already in your library"))
            return
        }
        online.remember(path)
        if (downloads.download(path))
            win.say(qsTr("Saving “%1” to your library").arg(name))
        else if (!online.available)
            win.say(qsTr("Online songs need yt-dlp, which isn't installed"))
    }

    Connections {
        target: downloads
        function onFinished(key, path) { win.say(qsTr("Saved to your library")) }
        function onFailed(key, reason) { win.say(qsTr("Couldn't save it: %1").arg(reason)) }
    }

    // Headings and hints are read, not chosen: the cursor steps over them.
    function selectable(i) {
        const e = win.rows[i]
        return e !== undefined && e.kind !== "header" && e.kind !== "hint"
    }
    function step(by) {
        let i = list.currentIndex + by
        while (i >= 0 && i < list.count && !selectable(i))
            i += by
        if (i >= 0 && i < list.count)
            list.currentIndex = i
    }
    function toEnd(last) {
        let i = last ? list.count - 1 : 0
        while (i >= 0 && i < list.count && !selectable(i))
            i += last ? -1 : 1
        if (i >= 0 && i < list.count)
            list.currentIndex = i
    }
    // What a row is, whatever its place: so the chosen row stays chosen when
    // the list changes under it (a folder opens, stations re-sort, a match
    // comes in).
    function keyOf(e) {
        return !e ? "" : e.path ? e.kind + ":" + e.path : e.kind + ":" + (e.id || e.code || e.contentId || e.name || "")
    }
    // The row the cursor is on, by what it is. New rows make the list jump
    // to the top by itself: a move to the top is noted only once things
    // settle; any other move is a choice, kept even while new rows come in.
    property string shownKey: ""
    property string shownView: ""
    property string pendingKey: ""
    property bool rowsDirty: false
    function noteTop() {
        if (!rowsDirty && list.currentIndex === 0)
            shownKey = keyOf(rows[0])
    }
    Connections {
        target: list
        function onCurrentIndexChanged() {
            if (list.currentIndex <= 0)
                Qt.callLater(win.noteTop)
            else if (win.rowsDirty)
                win.pendingKey = win.keyOf(win.rows[list.currentIndex])
            else
                win.shownKey = win.keyOf(win.rows[list.currentIndex])
        }
    }
    // Once the list has taken new rows: the row chosen before (or chosen
    // while they came in) is chosen again where it is now.
    function settleRows() {
        const key = pendingKey !== "" ? pendingKey : shownView === view ? shownKey : ""
        pendingKey = ""
        rowsDirty = false    // the moves below are this settling, not a choice
        if (key !== "" && keyOf(rows[list.currentIndex]) !== key)
            for (let i = 0; i < rows.length; ++i)
                if (keyOf(rows[i]) === key) {
                    list.currentIndex = i
                    break
                }
        if (!selectable(list.currentIndex))
            toEnd(false)
        shownView = view
        shownKey = keyOf(rows[list.currentIndex])
    }
    onRowsChanged: { rowsDirty = true; Qt.callLater(win.settleRows) }

    // What the sleep timer is set to, in words.
    function sleepText() {
        return sleep.mode === "off" ? qsTr("Sleep timer off")
             : sleep.mode === "end" ? qsTr("Stopping at the end of this one")
             : qsTr("Stopping in %Ln minutes", "", sleep.minutesLeft)
    }
    Connections {
        target: sleep
        function onFell() { win.say(qsTr("Sleep timer: stopped")) }
    }

    function orderName(o) {
        return o === "clickcount" ? qsTr("Most listened") : o === "clicktrend" ? qsTr("Trending")
             : o === "name" ? qsTr("By name") : o === "random" ? qsTr("Random") : qsTr("Most voted")
    }

    function radioRemove() {
        const e = win.rows[list.currentIndex]
        if (!e)
            return
        if (e.kind === "mix") {
            mixes.forget(e.id)
            win.say(qsTr("Let the mix “%1” go").arg(e.name))
        } else if (e.kind === "heard") {
            radio.forgetHeard(e.id)
            win.say(qsTr("Let “%1” go").arg(e.name))
        } else if (e.mine && radio.removeStation(e.path))
            win.say(qsTr("Removed “%1” from your stations").arg(e.name))
        else
            win.say(qsTr("Only your own stations can be removed; F takes a favourite off"))
    }

    // The cursor onto the row of this path, once the rows are in.
    function selectPath(path) {
        Qt.callLater(() => {
            for (let i = 0; i < win.rows.length; ++i)
                if (win.rows[i].path === path) {
                    list.currentIndex = i
                    return
                }
        })
    }

    // → opens a folder (an open one stays open: ↓ goes in), or does what
    // Enter does.
    function openRight() {
        const e = win.rows[list.currentIndex]
        if (win.view === "library" && e && e.kind === "folder") {
            if (e.open)
                step(1)
            else
                library.enter(win.lib(list.currentIndex))
        } else {
            openCurrent()
        }
    }

    function stepBack() {
        const e = win.rows[list.currentIndex]
        if (searchField.activeFocus || win.view === "search") {
            win.endSearch()
            if (win.view !== "books")
                searchField.text = ""
        } else if (win.view === "books" || win.view === "queue") {
            win.show("library")
        } else if (win.subViews.includes(win.view)) {
            win.goBack()
        } else if (win.view === "library" && e && ((e.depth || 0) > 0 || e.open)) {
            win.goBack()
        } else {
            win.hide()
        }
    }

    function goBack() {
        if (win.addonPage) {
            if (win.addonPage.source.back())
                list.currentIndex = 0
            return
        }
        if (win.view === "radio" && radio.open !== "") {
            const key = radio.open
            radio.closeChannel()
            win.selectPath(key)
        } else if (win.view === "radio" && radio.searched) {
            radio.clear()
            searchField.text = ""
        } else if (win.view === "radio" && radio.browse !== "") {
            radio.browseBack()
            searchField.text = ""
            list.currentIndex = 0
        } else if (win.view === "library") {
            library.closeAt(win.lib(list.currentIndex))
        } else if (win.view === "imports" && imports.open !== "") {
            const id = imports.open
            imports.closeImport()
            for (let i = 0; i < imports.entries.length; ++i)
                if (imports.entries[i].id === id)
                    list.currentIndex = i
        } else if (win.view === "lists" && lists.open !== "") {
            const id = lists.open
            lists.closeList()
            for (let i = 0; i < lists.entries.length; ++i)
                if (lists.entries[i].id === id)
                    list.currentIndex = i
        } else if (win.view === "tags" && tags.open !== "") {
            const name = tags.open
            tags.closeTag()
            for (let i = 0; i < win.tagRows.length; ++i)
                if (win.tagRows[i].kind === "tag" && win.tagRows[i].name === name)
                    list.currentIndex = i
        } else if (win.subViews.includes(win.view)) {
            win.backHome()
        }
    }

    function dropCollection(name) {
        books.removeCollection(name)
        say(qsTr("Deleted the collection “%1”").arg(name), () => books.undoCollection())
    }
    // The tag box for the song playing, whatever row is chosen.
    function tagPlaying() {
        if (!player.active || player.kind !== "song")
            return say(qsTr("Play a song first, then tag it"))
        online.remember(player.path)
        tagBox.paths = [player.path]
        tagBox.open()
    }
    function addToList() {
        if (win.view === "books") {
            const e = win.rows[list.currentIndex]
            if (e && e.kind === "book" && !e.missing)
                listBox.ask("shelve", [], e)
            return
        }
        const songs = win.songsHere()
        if (songs.length === 0)
            return
        for (const song of songs) {
            online.remember(song)
            radio.remember(song)
        }
        listBox.ask("add", songs)
    }
    function saveUpNext() {
        const songs = player.upNext.map(e => e.path)
        if (songs.length === 0)
            return
        win.nameSongs()
        for (const song of songs)
            online.remember(song)
        listBox.ask("save", songs)
    }
    function tagCurrent() {
        if (!tags.available) {
            win.say(qsTr("Tags aren't being saved"))
            return
        }
        const songs = win.songsHere()
        if (songs.length === 0)
            return
        for (const song of songs)
            online.remember(song)
        tagBox.paths = songs
        tagBox.open()
    }

    // What can be done with the row at i: each action its words, its key
    // (shown beside it in the menu and in its button's tip), an icon when it
    // also has a button on the row, and what it does. The row's buttons,
    // its menu (right-click, ⋯ or the Menu key) and the command box all
    // read this one list, so a key and its button never disagree.
    function actionsFor(i) {
        const e = win.rows[i]
        if (!e || e.kind === "header" || e.kind === "hint")
            return []
        const out = []
        const at = fn => () => { list.currentIndex = i; fn() }
        const add = (id, name, key, glyph, fn) => out.push({ id: id, name: name, key: key, glyph: glyph, run: at(fn) })
        const path = e.path || ""
        const station = path.startsWith("radio:")
        if (e.kind === "entry") {
            add("play", e.folder ? qsTr("Open") : qsTr("Play"), "Enter", e.folder ? 0xf07b : 0xf04b, win.openCurrent)
            return out
        }
        if (e.kind === "song" && station) {
            add("play", qsTr("Play"), "Enter", 0xf04b, win.openCurrent)
            add("like", e.liked || win.view === "liked" ? qsTr("Take off your favourites") : qsTr("Keep as a favourite"), "F",
                e.liked || win.view === "liked" ? 0xf004 : 0xf08a, win.likeCurrent)
            if (e.mine)
                add("remove", qsTr("Remove from your stations"), "X", 0xf00d, win.removeFromUpNext)
            if (typeof recorder !== "undefined")
                add("record", recorder.recording ? qsTr("Stop recording") : qsTr("Record this station"), "C", 0,
                    () => recorder.recording ? recorder.stop() : win.record(path, e.name))
        } else if (e.kind === "song") {
            const liked = e.liked || win.view === "liked"
            const online = win.isOnlineSong(path)
            if (e.playable !== false && path !== "")
                add("play", qsTr("Play from here"), "Enter", 0xf04b, win.openCurrent)
            add("like", liked ? qsTr("Unlike") : qsTr("Like"), "F", liked ? 0xf004 : 0xf08a, win.likeCurrent)
            if (path !== "" && !path.startsWith("web:") && !path.startsWith("ext:")) {
                if (win.view !== "queue") {
                    add("queue", qsTr("Add to Up next"), "A", 0xf067, () => win.addToUpNext(false))
                    add("next", qsTr("Play next"), "Shift+A", 0, () => win.addToUpNext(true))
                }
                add("mix", qsTr("A YouTube mix like it"), "Shift+Y", 0xf021, win.startMix)
                add("addlist", qsTr("Add to a list…"), "V", 0, win.addToList)
                add("tag", qsTr("Tag it…"), "T", 0, win.tagCurrent)
                add("nope", win.isNotForMe(e) ? qsTr("For me after all") : qsTr("Not for me"), "-", 0, win.notForMeCurrent)
                if (online) {
                    add("save", qsTr("Save to your library"), "D", 0xf019, win.downloadCurrent)
                    add("saveto", qsTr("Save into a folder…"), "", 0, () => listBox.ask("saveto", [], e))
                }
                if (library.owns(path)) {
                    add("renamefile", qsTr("Rename the file…"), "", 0, () => listBox.ask("file", [], e))
                    add("trash", qsTr("Move the file to the trash"), "", 0xf1f8, () => {
                        const name = library.fileTitle(path)
                        if (library.trashFile(path))
                            win.say(qsTr("Moved “%1” to the trash").arg(name), () => library.undoTrash())
                        else
                            win.say(qsTr("The file couldn't be moved to the trash"))
                    })
                }
            }
            if (win.view === "queue") {
                add("remove", qsTr("Remove from Up next"), "X", 0xf00d, win.removeFromUpNext)
                add("up", qsTr("Move up"), "Shift+K", 0, () => win.moveInUpNext(-1))
                add("down", qsTr("Move down"), "Shift+J", 0, () => win.moveInUpNext(1))
                add("clear", qsTr("Clear Up next"), "Shift+X", 0, win.clearUpNext)
                add("savelist", qsTr("Save Up next as a list…"), "", 0, win.saveUpNext)
            }
            if (win.view === "imports")
                add("rematch", qsTr("Pick another match…"), "", 0, () => matchBox.ask(i))
            if (win.view === "lists") {
                add("remove", qsTr("Remove from this list"), "X", 0xf00d, win.removeFromUpNext)
                add("up", qsTr("Move up"), "Shift+K", 0, () => win.moveInUpNext(-1))
                add("down", qsTr("Move down"), "Shift+J", 0, () => win.moveInUpNext(1))
            }
        } else if (e.kind === "folder") {
            add("open", e.open ? qsTr("Close the folder") : qsTr("Open the folder"), "Enter", 0, win.openCurrent)
            add("play", qsTr("Play it all"), "", 0xf04b, () => { win.nameSongs(); player.playQueue(library.songsAt(win.lib(i))) })
            add("queue", qsTr("Add it all to Up next"), "A", 0xf067, () => win.addToUpNext(false))
            add("next", qsTr("Play it all next"), "Shift+A", 0, () => win.addToUpNext(true))
            add("addlist", qsTr("Add it all to a list…"), "V", 0, win.addToList)
            add("tag", qsTr("Tag every song in it…"), "T", 0, win.tagCurrent)
            add("rename", qsTr("Rename the folder…"), "", 0, () => listBox.ask("folder", [], e))
            add("sort", library.folderSort === "name" ? qsTr("Sort folders by last played") : qsTr("Sort folders by name"), "", 0,
                () => library.folderSort = library.folderSort === "name" ? "played" : "name")
            add("export", qsTr("Export it as a playlist (M3U8)"), "Ctrl+E", 0, () => win.exportShown("m3u8"))
            add("exportcsv", qsTr("Export it as a CSV"), "Ctrl+Shift+E", 0, () => win.exportShown("csv"))
        } else if (e.kind === "list") {
            add("open", qsTr("Open"), "Enter", 0, win.openCurrent)
            add("play", qsTr("Play it all"), "", 0xf04b, () => { lists.openList(e.id); win.nameSongs(); player.playQueue(lists.playableFrom(0)); lists.closeList() })
            add("rename", qsTr("Rename…"), "", 0, () => listBox.ask("rename", [], e))
            add("remove", qsTr("Delete the list"), "X", 0xf00d, win.removeFromUpNext)
        } else if (e.kind === "mix") {
            add("play", qsTr("Play the mix"), "Enter", 0xf04b, win.openCurrent)
            add("remove", qsTr("Let the mix go"), "X", 0xf00d, win.removeFromUpNext)
        } else if (e.kind === "heard") {
            add("find", qsTr("Find it on YouTube"), "Y", 0xf002, win.openCurrent)
            add("remove", qsTr("Let it go"), "X", 0xf00d, win.removeFromUpNext)
        } else if (e.kind === "import") {
            add("open", qsTr("Open"), "Enter", 0, win.openCurrent)
            add("saveall", qsTr("Download all"), "", 0xf019, () => win.saveAll(e.id, e.name))
            if (e.link)
                add("refresh", qsTr("Read the link again"), "", 0xf021, () => imports.refresh(e.id))
            add("remove", qsTr("Remove the import"), "X", 0xf00d, win.removeFromUpNext)
        } else if (e.kind === "tag" && win.view === "tags") {
            add("open", qsTr("Open"), "Enter", 0, win.openCurrent)
            add("play", qsTr("Play it all"), "", 0xf04b, () => { tags.openTag(e.name); win.nameSongs(); player.playQueue(tags.playableFrom(0)); tags.closeTag() })
            add("rename", qsTr("Rename…"), "", 0, () => listBox.ask("retag", [], e))
            add("remove", qsTr("Delete the tag"), "X", 0xf00d, win.removeFromUpNext)
        } else if (e.kind === "collection") {
            add("open", e.open ? qsTr("Close") : qsTr("Open"), "Enter", 0, win.openCurrent)
            add("rename", qsTr("Rename…"), "", 0, () => listBox.ask("reshelve", [], e))
            add("remove", qsTr("Delete the collection"), "X", 0xf00d, () => win.dropCollection(e.name))
        } else if (e.kind === "missing") {
            add("open", e.open ? qsTr("Close") : qsTr("Open"), "Enter", 0, win.openCurrent)
            add("forgetall", qsTr("Remove them all from the list"), "", 0, () => books.forgetMissing())
        } else if (e.kind === "book" && e.missing) {
            add("remove", qsTr("Remove from the list"), "X", 0xf00d, () => books.forget(e.contentId))
        } else if (e.kind === "book") {
            add("listen", qsTr("Listen"), e.folderBook ? "Enter" : "", 0xf025, () => win.listenTo(e))
            if (!e.folderBook)
                add("open", qsTr("Read"), "Enter", 0xf02d, win.openCurrent)
            add("chapters", qsTr("Chapters and bookmarks"), "", 0, () => win.chaptersFor(e))
            add("collect", qsTr("Add to a collection…"), "V", 0, () => listBox.ask("shelve", [], e))
            if (e.shelf)
                add("uncollect", qsTr("Take out of “%1”").arg(e.shelf), "", 0, () => books.takeFromCollection(e.contentId, e.shelf))
            add("done", e.progress >= 0.995 ? qsTr("Mark not started") : qsTr("Mark finished"), "", 0,
                () => books.setFinished(e.contentId, !(e.progress >= 0.995)))
            add("details", qsTr("Book details"), "", 0, () => { bookDetails.info = books.details(e.contentId); bookDetails.open() })
            if (e.lastRead > 0)
                add("off", qsTr("Take off Continue"), "", 0, () => win.takeOff(e))
            add("show", qsTr("Show the file"), "", 0, () => Qt.openUrlExternally(encodeURI("file://" + (e.folderBook && !e.single ? e.path : e.path.slice(0, e.path.lastIndexOf("/")))).replace(/#/g, "%23")))
            add("remove", qsTr("Move to the trash"), "X", 0, () => win.trashBook(e))
        } else if (e.kind === "country" || (e.kind === "browse" && e.action === "country")) {
            add("open", qsTr("Open"), "Enter", 0, win.openCurrent)
            add("pin", (e.name || "").startsWith("★") ? qsTr("Unpin") : qsTr("Pin to the top"), "Ctrl+P", 0, win.pinCurrent)
        } else if (e.kind === "link" || e.kind === "action") {
            add("open", e.kind === "action" ? e.name : qsTr("Open"), "Enter", 0xf054, win.openCurrent)
        } else {
            add("open", qsTr("Open"), "Enter", 0, win.openCurrent)
        }
        return out
    }
    // The row's menu, at the pointer or under the chosen row.
    function openRowMenu(i, x, y) {
        const actions = win.actionsFor(i)
        if (actions.length === 0)
            return
        list.currentIndex = i
        const e = win.rows[i]
        rowMenu.title = e.name || ""
        rowMenu.actions = actions
        rowMenu.x = Math.max(8, Math.min(x, win.width - rowMenu.width - 8))
        rowMenu.askY = y
        rowMenu.open()
    }
    function openMenuOnChosen() {
        const row = list.currentItem
        if (!row)
            return
        const p = row.mapToItem(win.contentItem, row.width - 260, row.height)
        win.openRowMenu(list.currentIndex, p.x, p.y)
    }
    // P on a country: pins it to the top of the countries, or unpins it.
    function pinCurrent() {
        const e = win.rows[list.currentIndex]
        const code = e && e.kind === "country" ? e.code : e && e.action === "country" ? e.code : ""
        if (code === "")
            return
        const name = e.plain || e.name.replace("★ ", "")
        win.say(radio.togglePin(code, name) ? qsTr("Pinned %1").arg(name) : qsTr("Unpinned %1").arg(name))
        if (radio.browse === "countries")
            radio.showCountries()
    }

    Shortcut { sequence: "Menu"; enabled: !win.typing; onActivated: win.openMenuOnChosen() }
    Shortcut { sequence: "Shift+F10"; enabled: !win.typing; onActivated: win.openMenuOnChosen() }
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; enabled: !win.typing; onActivated: win.playPause() }
    // One key per Shortcut, so `omarchy agent look` can press each of them.
    // Enter: in the search box, its search (the box itself never sees the
    // key: a shortcut is served first); else, open or play the row.
    Shortcut { sequence: "Return"; enabled: !win.reading && !commands.opened; onActivated: searchField.activeFocus ? win.submitBox() : win.openCurrent() }
    Shortcut { sequence: "Enter"; enabled: !win.reading && !commands.opened; onActivated: searchField.activeFocus ? win.submitBox() : win.openCurrent() }
    Shortcut { sequence: "Right"; enabled: !win.typing; onActivated: win.openRight() }
    Shortcut { sequence: "L"; enabled: !win.typing; onActivated: win.openRight() }
    Shortcut { sequence: "Backspace"; enabled: !win.typing; onActivated: win.goBack() }
    Shortcut { sequence: "Left"; enabled: !win.typing; onActivated: win.goBack() }
    Shortcut { sequence: "H"; enabled: !win.typing; onActivated: win.goBack() }
    Shortcut { sequence: "/"; enabled: !win.typing; onActivated: win.startSearch() }
    // Esc: one step back each press, as v2's page did; at the top it hides
    // the card and the music plays on (Super+M or the bar brings it back).
    Shortcut {
        sequence: "Escape"
        enabled: !win.reading && !rowMenu.opened && !settings.opened && !tagBox.opened && !importBox.opened
                 && !stationBox.opened && !help.opened && !guidePage.opened && !tour.opened && !lyricsPanel.opened
                 && !listBox.opened && !bookDetails.opened && !folderChapters.opened && !commands.opened
        onActivated: win.stepBack()
    }
    Shortcut { sequence: "Up"; enabled: !win.reading && !commands.opened; onActivated: win.step(-1) }
    Shortcut { sequence: "K"; enabled: !win.typing; onActivated: win.step(-1) }
    Shortcut { sequence: "Down"; enabled: !win.reading && !commands.opened; onActivated: win.step(1) }
    Shortcut { sequence: "J"; enabled: !win.typing; onActivated: win.step(1) }
    // Radio: + adds a station of the user's own, E opens their file, Ctrl+R reads the lists again.
    Shortcut { sequence: "+"; enabled: !win.typing && win.view === "radio"; onActivated: stationBox.open() }
    Shortcut { sequence: "Shift+="; enabled: !win.typing && win.view === "radio"; onActivated: stationBox.open() }
    Shortcut { sequence: "E"; enabled: !win.typing && win.view === "radio"; onActivated: Qt.openUrlExternally(radio.fileToEdit()) }
    Shortcut { sequence: "Ctrl+R"; enabled: !win.typing && win.view === "radio"; onActivated: { radio.refresh(); win.say(qsTr("Reading the lists again")) } }
    // P pins a country (or unpins it); O changes how a country's or genre's stations are sorted.
    Shortcut {
        sequence: "Ctrl+P"; enabled: !win.typing && win.view === "radio"
        onActivated: win.pinCurrent()
    }
    Shortcut {
        sequence: "O"; enabled: !win.typing && win.view === "radio" && radio.browse === "stations"
        onActivated: { radio.cycleOrder(); win.say(win.orderName(radio.order)) }
    }
    Shortcut {
        sequence: "O"; enabled: !win.typing && win.view === "books"
        onActivated: { books.cycleSort(); list.currentIndex = 1 }
    }
    Shortcut { sequence: "F"; enabled: !win.typing; onActivated: win.likeCurrent() }
    Shortcut { sequence: "1"; enabled: !win.typing; onActivated: win.show("library") }
    Shortcut { sequence: "2"; enabled: !win.typing; onActivated: win.show("liked") }
    Shortcut { sequence: "3"; enabled: !win.typing; onActivated: win.show("queue") }
    Shortcut { sequence: "4"; enabled: !win.typing; onActivated: win.show("tags") }
    Shortcut { sequence: "5"; enabled: !win.typing; onActivated: win.show("yt") }
    Shortcut { sequence: "6"; enabled: !win.typing; onActivated: win.show("sc") }
    Shortcut { sequence: "7"; enabled: !win.typing; onActivated: win.show("imports") }
    Shortcut { sequence: "8"; enabled: !win.typing; onActivated: win.show("books") }
    Shortcut { sequence: "9"; enabled: !win.typing; onActivated: win.show("radio") }
    Shortcut { sequence: "I"; enabled: !win.typing; onActivated: importBox.open() }
    Shortcut { sequence: "Ctrl+,"; onActivated: settings.open() }
    Shortcut { sequence: "Shift+Y"; enabled: !win.typing; onActivated: win.startMix() }
    Shortcut { sequence: "W"; enabled: !win.typing; onActivated: lyricsPanel.opened ? lyricsPanel.close() : lyricsPanel.open() }
    Shortcut {
        sequence: "Y"
        enabled: !win.typing
        onActivated: {
            const e = win.rows[list.currentIndex]
            if (e && e.kind === "heard")
                win.findOnYouTube(e.name)
            else if (win.stationSong() !== "")
                win.findOnYouTube(win.stationSong())
            else
                win.say(qsTr("This station doesn't say what it plays"))
        }
    }
    Shortcut {
        sequence: "M"
        enabled: !win.typing
        onActivated: {
            const song = win.stationSong()
            if (song === "")
                win.say(qsTr("This station doesn't say what it plays"))
            else if (radio.keepHeard(song, player.path))
                win.say(qsTr("Kept “%1”: it’s on the radio page and under Your music").arg(radio.songQuery(song)))
            else
                win.say(qsTr("“%1” is kept already").arg(radio.songQuery(song)))
        }
    }
    Shortcut { sequence: "T"; enabled: !win.typing; onActivated: win.tagCurrent() }
    Shortcut { sequence: "V"; enabled: !win.typing; onActivated: win.addToList() }
    Shortcut { sequence: "-"; enabled: !win.typing; onActivated: win.notForMeCurrent() }
    Shortcut { sequence: "Ctrl+E"; enabled: !win.typing; onActivated: win.exportShown("m3u8") }
    Shortcut { sequence: "Ctrl+Shift+E"; enabled: !win.typing; onActivated: win.exportShown("csv") }
    Shortcut { sequence: "D"; enabled: !win.typing; onActivated: win.downloadCurrent() }
    Shortcut {
        sequence: "Tab"; enabled: !win.typing
        onActivated: {
            const places = ["library", "radio", "books", "queue"].filter(p => win.shown[win.kindOfView(p)]).concat(win.pages.map(p => "page:" + p.id))
            const at = places.indexOf(win.section === "song" ? "library" : win.view)
            win.show(places[(at + 1) % places.length])
        }
    }
    Shortcut { sequence: "A"; enabled: !win.typing; onActivated: win.addToUpNext(false) }
    Shortcut { sequence: "Shift+A"; enabled: !win.typing; onActivated: win.addToUpNext(true) }
    Shortcut { sequence: "X"; enabled: !win.typing; onActivated: win.removeFromUpNext() }
    Shortcut { sequence: "Delete"; enabled: !win.typing; onActivated: win.removeFromUpNext() }
    Shortcut { sequence: "Shift+X"; enabled: !win.typing && win.view === "queue"; onActivated: win.clearUpNext() }
    Shortcut { sequence: "Shift+J"; enabled: !win.typing; onActivated: win.moveInUpNext(1) }
    Shortcut { sequence: "Shift+K"; enabled: !win.typing; onActivated: win.moveInUpNext(-1) }
    Shortcut {
        sequence: "S"; enabled: !win.typing
        onActivated: { player.toggleShuffle(); win.say(player.shuffle ? qsTr("Shuffle on") : qsTr("Shuffle off")) }
    }
    Shortcut {
        sequence: "R"; enabled: !win.typing
        onActivated: {
            if (win.view === "imports" && imports.waiting !== "") {
                imports.resume()
                return
            }
            player.cycleRepeat()
            win.say(player.repeat === "all" ? qsTr("Repeat all") : player.repeat === "one" ? qsTr("Repeat this song") : qsTr("Repeat off"))
        }
    }
    Shortcut { sequence: "Home"; enabled: !win.typing; onActivated: win.toEnd(false) }
    Shortcut { sequence: "End"; enabled: !win.typing; onActivated: win.toEnd(true) }
    Shortcut { sequence: "G"; enabled: !win.typing; onActivated: {
            if (win.view === "library") win.setShowCovers(!win.showCovers)
        } }
    Shortcut {
        sequence: "F11"
        // The side panel is placed by the shell; only the card fills the screen.
        enabled: typeof placedByShell === "undefined" || !placedByShell
        onActivated: win.visibility = win.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen
    }
    Shortcut { sequence: "B"; enabled: !win.typing; onActivated: if (typeof handoff !== "undefined") handoff.take() }
    Shortcut { sequence: "C"; enabled: !win.typing; onActivated: win.toggleRecording() }
    Shortcut { sequence: "N"; enabled: !win.typing; onActivated: player.next() }
    Shortcut { sequence: "Z"; enabled: !win.typing; onActivated: { sleep.cycle(); win.say(win.sleepText()) } }
    Shortcut { sequence: "P"; enabled: !win.typing; onActivated: player.previous() }
    Shortcut { sequence: "."; enabled: !win.typing; onActivated: win.jumpBy(1) }
    Shortcut { sequence: ","; enabled: !win.typing; onActivated: win.jumpBy(-1) }

    Connections {
        target: library
        // A folder closed from a row inside it: the folder is chosen.
        function onCameBackFrom(path) {
            if (win.view !== "library")
                return
            for (let i = 0; i < library.entries.length; ++i) {
                if (library.entries[i].kind === "folder" && library.entries[i].path === path) {
                    list.currentIndex = i + win.homeTop.length
                    list.positionViewAtIndex(i + win.homeTop.length, ListView.Contain)
                    return
                }
            }
        }
    }

    // What the status line says when nothing plays: where the list is, how much is in it.
    readonly property string placeText:
        view === "liked" ? qsTr("%Ln songs", "", likes.songs.length)
        : view === "queue" ? qsTr("%Ln songs", "", player.upNext.length)
        : view === "books" ? qsTr("%Ln books", "", books.count)
        : view === "radio" ? (radio.searched ? qsTr("%Ln stations", "", radio.results.length)
                              : radio.open !== "" ? radio.openName + "  ·  " + qsTr("%Ln songs", "", Math.max(0, radio.channel.length - 1))
                              : qsTr("Radio"))
        : view === "search" ? qsTr("%Ln songs", "", search.matched)
        : onlineView ? qsTr("%Ln songs", "", (online.results[view] || []).length)
        : view === "imports" ? (imports.open === "" ? qsTr("%Ln imports", "", imports.entries.length)
                                : imports.openName + "  ·  " + qsTr("%1 of %Ln found", "", imports.rows.length)
                                    .arg(imports.rows.filter(r => r.playable).length))
        : view === "lists" ? (lists.open === "" ? qsTr("%Ln lists", "", lists.entries.length)
                              : lists.openName + "  ·  " + qsTr("%Ln songs", "", lists.songs.length))
        : view === "tags" ? (tags.open === "" ? qsTr("%Ln tags", "", tags.entries.length)
                             : "#" + tags.open + "  ·  " + qsTr("%Ln songs", "", tags.songs.length))
        : qsTr("Music")
    // The crumb above a list opened from another: click or Backspace goes back.
    readonly property string crumb:
        addonPage ? (addonPage.source.crumb ? addonPage.name + " / " + addonPage.source.crumb : "")
        : view === "liked" ? qsTr("Your music") + " / " + qsTr("Liked")
        : view === "mixes" ? qsTr("Your music") + " / " + qsTr("Your YouTube mixes")
        : view === "most" ? qsTr("Your music") + " / " + qsTr("Most played")
        : view === "genre" ? qsTr("Your music") + " / " + genreName
        : view === "rediscover" ? qsTr("Your music") + " / " + qsTr("Rediscover")
        : view === "lately" ? qsTr("Your music") + " / " + qsTr("Not heard lately")
        : view === "kept" ? qsTr("Your music") + " / " + qsTr("Kept from the radio")
        : view === "imports" && imports.open === "" ? qsTr("Your music") + " / " + qsTr("Imported playlists")
        : view === "lists" && lists.open === "" ? qsTr("Your music") + " / " + qsTr("Your lists")
        : view === "lists" ? qsTr("Your lists") + " / " + lists.openName
        : view === "tags" && tags.open === "" ? qsTr("Your music") + " / " + qsTr("Tags")
        : view === "yt" ? qsTr("Your music") + " / YouTube"
        : view === "sc" ? qsTr("Your music") + " / SoundCloud"
        : view === "tags" && tags.open !== "" ? qsTr("Tags") + " / #" + tags.open
        : view === "imports" && imports.open !== "" ? qsTr("Imports") + " / " + imports.openName
        : view === "radio" && radio.open !== "" ? qsTr("Radio") + " / " + radio.openName
        : view === "radio" && radio.searched ? qsTr("Radio") + " / " + qsTr("the world")
        : view === "radio" && radio.browse === "stations" ? qsTr("Radio") + " / " + radio.browseTitle + "  ·  " + orderName(radio.order) + qsTr(" (O changes it)")
        : view === "radio" && radio.browse !== "" ? qsTr("Radio") + " / " + radio.browseTitle
        : ""

    Connections {
        target: player
        // Something that can't play is said where notices are, then passes.
        function onErrorChanged() { if (player.error !== "") win.say(player.error) }
    }

    // Songbook v1's card: the song's picture as a strip that fills as it
    // plays, the controls, one box with the three places beside it, then
    // one list. Right-to-left languages mirror it; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        // ── content ──
        Item {
            anchors.fill: parent

            // The song's picture as a strip: faded and grey for what is
            // still to play, as it is for what has played; title and artist
            // on it, the times in its lower corners; a click jumps there.
            Item {
                id: track
                transform: Translate { x: win.slide }
                objectName: "seekBar"
                anchors { top: parent.top; left: parent.left; right: parent.right; topMargin: 20; leftMargin: 20; rightMargin: win.wide ? parent.width - win.listLeft + 20 : 20 }
                height: 118
                readonly property bool live: win.mine ? player.live : win.deck === "radio" && win.deckFull
                readonly property real played: win.textBook ? Math.max(0, win.deckBook ? win.deckBook.progress : 0)
                                               : win.deckDuration > 0 && !(win.mine && player.loading) && !live
                                               ? Math.max(0, Math.min(1, win.deckPosition / win.deckDuration)) : (live ? 1 : 0)
                // A song's name as "Artist - Title": the title above, the artist below.
                readonly property var parts: {
                    const t = win.deckTitle
                    if (win.textBook)
                        return [t, books.openId !== "" && books.chapter >= 0 ? books.chapters[books.chapter] || ""
                                   : win.deckBook ? win.deckBook.source || "" : ""]
                    if (win.folderBook)
                        return [win.deckBook.name, win.mine || win.setAside ? t : win.deckBook.source]
                    const at = t.indexOf(" - ")
                    return at > 0 && !live ? [t.slice(at + 3), t.slice(0, at)] : [t, win.mine && live ? player.nowPlaying : ""]
                }
                Rectangle { anchors.fill: parent; radius: 8; color: pal.bg1 }
                // The picture, faded: what is still to play.
                Item {
                    anchors.fill: parent
                    clip: true
                    Picture {
                        width: track.width
                        height: track.height
                        key: win.deckPath
                        address: win.mine ? win.playingLogo : ""
                        opacity: win.deckFull ? 0.22 : 0.12
                        grey: true
                    }
                }
                // As it is: what has played, filling left to right.
                Item {
                    anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
                    width: parent.width * track.played
                    clip: true
                    visible: win.deckFull
                    Behavior on width { enabled: !nowArea.pressed; NumberAnimation { duration: 400 } }
                    Picture { width: track.width; height: track.height; key: win.deckPath; address: win.mine ? win.playingLogo : "" }
                }
                Rectangle {
                    visible: win.deckFull && !track.live && track.played > 0
                    x: track.width * track.played - 1
                    width: 2
                    height: parent.height
                    color: pal.ink
                    opacity: 0.7
                }
                // The words stay readable on any picture.
                Rectangle {
                    anchors.fill: parent
                    radius: 8
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0.0; color: Qt.rgba(pal.bg.r, pal.bg.g, pal.bg.b, 0.75) }
                        GradientStop { position: 0.6; color: Qt.rgba(pal.bg.r, pal.bg.g, pal.bg.b, 0.3) }
                        GradientStop { position: 1.0; color: Qt.rgba(pal.bg.r, pal.bg.g, pal.bg.b, 0.0) }
                    }
                }
                // Waiting for sound: the picture darkens and lights again, and a
                // bar runs along the foot; both show on any picture.
                Rectangle {
                    id: loadingFill
                    objectName: "waitingShade"
                    visible: win.waitingSound
                    anchors.fill: parent
                    radius: 8
                    color: pal.bg
                    SequentialAnimation on opacity {
                        running: loadingFill.visible
                        loops: Animation.Infinite
                        NumberAnimation { from: 0.15; to: 0.85; duration: 550; easing.type: Easing.InOutSine }
                        NumberAnimation { to: 0.15; duration: 550; easing.type: Easing.InOutSine }
                    }
                }
                Item {
                    visible: win.waitingSound
                    anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 8; rightMargin: 8 }
                    height: 5
                    clip: true
                    Rectangle { anchors.fill: parent; radius: 2; color: pal.ink; opacity: 0.18 }
                    Rectangle {
                        width: parent.width / 3
                        height: parent.height
                        radius: 2
                        color: pal.accent
                        NumberAnimation on x { running: win.waitingSound; loops: Animation.Infinite; from: -track.width / 3; to: track.width; duration: 1100 }
                    }
                }
                Column {
                    objectName: "nowPlaying"
                    visible: win.deckFull
                    anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: 18; rightMargin: 18; topMargin: 20 }
                    spacing: 6
                    Text {
                        id: npTitle
                        width: parent.width
                        horizontalAlignment: Text.AlignLeft
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: track.parts[0]
                        color: pal.ink
                        font.family: win.glyphs
                        font.pixelSize: 19
                        font.weight: Font.Medium
                    }
                    Text {
                        width: parent.width
                        horizontalAlignment: Text.AlignLeft
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: win.waitLeft > 0 ? qsTr("YouTube makes it wait: %1 s").arg(win.waitLeft)
                              : win.waitingSound && player.live ? qsTr("Connecting…")
                              : player.loading ? qsTr("Starting… online songs take a few seconds") : track.parts[1]
                        color: win.waitingSound ? pal.ink : pal.soft
                        font.bold: win.waitingSound
                        font.family: win.glyphs
                        font.pixelSize: 13
                    }
                }
                // Nothing playing: where the list is, and how much is in it.
                Column {
                    visible: !win.deckFull
                    anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: 18; rightMargin: 18; topMargin: 20 }
                    spacing: 6
                    Text { textFormat: Text.PlainText; text: "Songbook"; color: pal.ink; font.family: win.glyphs; font.pixelSize: 19; font.weight: Font.Medium }
                    Text {
                        textFormat: Text.PlainText
                        objectName: "place"
                        width: parent.width
                        horizontalAlignment: Text.AlignLeft
                        elide: Text.ElideMiddle
                        text: win.placeText
                        color: pal.soft
                        font.family: win.glyphs
                        font.pixelSize: 13
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    visible: win.deckFull
                    anchors { left: parent.left; bottom: parent.bottom; leftMargin: 18; bottomMargin: 10 }
                    text: win.textBook ? qsTr("%1% read").arg(Math.round(track.played * 100))
                          : win.mine && player.loading ? "" : track.live ? qsTr("live") : win.clock(win.deckPosition)
                    color: pal.ink
                    opacity: 0.85
                    font.family: win.glyphs
                    font.pixelSize: 12
                }
                Text {
                    textFormat: Text.PlainText
                    id: timeText
                    visible: win.deckFull && !track.live
                    anchors { right: parent.right; bottom: parent.bottom; rightMargin: 18; bottomMargin: 10 }
                    text: win.textBook ? win.bookLeft(win.deckBook || {})
                          : win.mine && player.loading ? qsTr("loading") : win.deckDuration > 0 ? win.clock(win.deckDuration) : "-:--"
                    color: pal.ink
                    opacity: 0.85
                    font.family: win.glyphs
                    font.pixelSize: 12
                }
                MouseArea {
                    id: nowArea
                    objectName: "stationNow"
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: (player.live && player.nowPlaying !== "") || (!player.live && player.duration > 0) ? Qt.PointingHandCursor : Qt.ArrowCursor
                    function jump(x) {
                        if (win.mine && !player.live && !player.loading && player.duration > 0)
                            player.seek(Math.round(Math.max(0, Math.min(1, x / track.width)) * player.duration))
                    }
                    onClicked: mouse => {
                        if (win.textBook) {
                            win.showText()
                        } else if (!win.mine) {
                            win.playPause()
                        } else if (player.live) {
                            if (player.nowPlaying !== "")
                                win.findOnYouTube(player.nowPlaying)
                        } else {
                            jump(mouse.x)
                        }
                    }
                    onPositionChanged: mouse => { if (pressed) jump(mouse.x) }
                }
                // The title leads to the song in its list.
                MouseArea {
                    objectName: "titleJump"
                    visible: win.mine
                    x: 18
                    y: 20
                    width: Math.min(npTitle.implicitWidth, npTitle.width)
                    height: npTitle.height
                    cursorShape: Qt.PointingHandCursor
                    onClicked: win.showPlaying()
                }
                ToolTip.visible: nowArea.containsMouse && player.active
                ToolTip.delay: 700
                ToolTip.text: player.live ? qsTr("Click to find this song on YouTube") : qsTr("Click or drag to go there")
            }

            // The controls: sleep, shuffle, repeat, previous, play, next, like,
            // settings. Each with its key in its tip.
            Item {
                id: controls
                transform: Translate { x: win.slide }
                anchors { top: track.bottom; left: parent.left; right: parent.right; topMargin: 10; leftMargin: 12; rightMargin: win.wide ? parent.width - win.listLeft + 12 : 12 }
                height: 52
                // Each button has its own place on every page; a page without
                // one leaves the place empty.
                Row {
                    anchors.centerIn: parent
                    spacing: Math.max(0, Math.min(8, (controls.width - 36 * 8 - 48) / 8))
                    Slot {
                        CardButton {
                            objectName: "sleepMark"
                            small: true
                            stacked: true
                            anchors.centerIn: parent
                            glyph: 0xf186
                            label: sleep.mode === "off" ? "" : sleep.mode === "end" ? "⏎" : String(sleep.minutesLeft)
                            lit: sleep.mode !== "off"
                            tip: qsTr("Sleep timer (Z): %1").arg(win.sleepText())
                            onClicked: { sleep.cycle(); win.say(win.sleepText()) }
                        }
                    }
                    Slot {
                        CardButton { objectName: "shuffle"; visible: win.deck === "song"; small: true; glyph: 0xf074; lit: player.shuffle; tip: qsTr("Shuffle (S)"); anchors.centerIn: parent
                                onClicked: { player.toggleShuffle(); win.say(player.shuffle ? qsTr("Shuffle on") : qsTr("Shuffle off")) } }
                        CardButton {
                            objectName: "speed"
                            visible: win.deck === "book"
                            small: true
                            anchors.centerIn: parent
                            stacked: true
                            label: readAloud.speed.toFixed(1) + "×"
                            tip: qsTr("Reading speed")
                            onClicked: readAloud.speed = readAloud.speed >= 1.95 ? 0.8 : Math.round((readAloud.speed + 0.2) * 10) / 10
                        }
                    }
                    Slot {
                        CardButton { objectName: "repeat"; visible: win.deck === "song"; small: true; stacked: true; glyph: 0xf01e; label: player.repeat === "one" ? "1" : ""; lit: player.repeat !== "off"
                            tip: qsTr("Repeat (R)"); anchors.centerIn: parent
                            onClicked: { player.cycleRepeat(); win.say(player.repeat === "all" ? qsTr("Repeat all") : player.repeat === "one" ? qsTr("Repeat this song") : qsTr("Repeat off")) } }
                        CardButton { objectName: "back"; visible: win.deck === "book"; small: true; glyph: 0xf04a; tip: qsTr("Back %1 s (,)").arg(win.jumpOf(-1)); anchors.centerIn: parent; onClicked: win.jumpBy(-1) }
                    }
                    Slot {
                        CardButton { objectName: "previous"; small: true; glyph: 0xf048; tip: win.deck === "book" ? qsTr("Previous chapter") : qsTr("Previous (P)"); anchors.centerIn: parent; onClicked: win.deckStep(-1) }
                    }
                    Slot { width: 48
                        CardButton {
                            anchors.centerIn: parent
                            objectName: "playButton"
                            glyph: win.deckPlaying ? 0xf04c : 0xf04b
                            busy: win.waitingSound && win.mine
                            big: true
                            tip: qsTr("Play or pause (Space)")
                            onClicked: win.playPause()
                        }
                    }
                    Slot {
                        CardButton { objectName: "next"; small: true; glyph: 0xf051; tip: win.deck === "book" ? qsTr("Next chapter") : qsTr("Next (N)"); anchors.centerIn: parent; onClicked: win.deckStep(1) }
                    }
                    Slot {
                        CardButton { objectName: "forward"; visible: win.deck === "book"; small: true; glyph: 0xf04e; tip: qsTr("Forward %1 s (.)").arg(win.jumpOf(1)); anchors.centerIn: parent; onClicked: win.jumpBy(1) }
                    }
                    Slot {
                        CardButton { objectName: "likeButton"; visible: win.deck !== "book"; small: true; glyph: win.playingLiked && win.mine ? 0xf004 : 0xf08a; lit: win.playingLiked && win.mine
                            tip: qsTr("Like the song playing"); anchors.centerIn: parent; onClicked: if (win.mine) win.likePlaying() }
                        CardButton { objectName: "bookmarkButton"; visible: win.deck === "book"; small: true; glyph: 0xf097; tip: qsTr("Bookmark this spot"); anchors.centerIn: parent; onClicked: win.markBook() }
                    }
                    Slot {
                        CardButton { objectName: "settingsButton"; small: true; glyph: 0xf013; tip: qsTr("Settings (Ctrl+,)"); anchors.centerIn: parent
                                onClicked: settings.open() }
                    }
                }
            }
            // The mouse wheel anywhere over the strip and the controls: louder or softer.
            WheelHandler {
                target: null
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: event => {
                    if (event.y > controls.y + controls.height)
                        return
                    player.volume = player.volume + (event.angleDelta.y > 0 ? 5 : -5)
                    event.accepted = true
                }
            }

            // The one box, and beside it the lyrics and Up next.
            Ui.SearchBox {
                id: searchWrap
                transform: Translate { x: win.slide }
                anchors { top: win.wide ? parent.top : controls.bottom; left: parent.left; right: places.left; topMargin: win.wide ? 20 : 12; leftMargin: win.listLeft + 14; rightMargin: 6 }
                pal: win.colours
                selectedInk: theme.accentForeground
                fontFamily: win.glyphs
                corner: Math.min(6, theme.radius)
                volume: player.volume
                onTurned: volume => player.volume = volume
                placeholder: win.addonPage ? qsTr("Search %1").arg(win.addonPage.name)
                             : win.view === "radio" && radio.browse === "countries" ? qsTr("Type to narrow the countries")
                             : win.view === "radio" && radio.browse === "tags" ? qsTr("Type to narrow the genres and tags")
                             : win.view === "books" ? qsTr("Type to narrow your books (/)")
                             : win.deck === "radio" ? qsTr("Find a station (/)")
                             : qsTr("Search or paste a link")
            }
            // Your own music is searched as you type; online, on Enter.
            Connections {
                target: searchField
                function onTextChanged() {
                    const text = searchField.text
                    if (win.addonPage)
                        return
                    if (win.view === "books")
                        books.filter = text
                    else if (win.view === "radio" && (radio.browse === "countries" || radio.browse === "tags"))
                        radio.filterBrowse(text)
                    else {
                        if (text !== "" && win.view !== "search") {
                            win.viewBeforeSearch = win.view
                            win.view = "search"
                            list.currentIndex = 0
                        }
                        searchDelay.restart()
                    }
                }
            }
            // A new query starts the results at the top; the box cleared on
            // leaving a place moves nothing.
            Timer {
                id: searchDelay
                interval: 150
                onTriggered: {
                    if (search.query === searchField.text)
                        return
                    search.query = searchField.text
                    if (win.view === "search")
                        list.currentIndex = 0
                }
            }
            Row {
                id: places
                transform: Translate { x: win.slide }
                anchors { right: parent.right; verticalCenter: searchWrap.verticalCenter; rightMargin: 10 }
                spacing: 2
                CardButton { objectName: "findSong"; visible: win.deck === "radio"; small: true; glyph: 0xf16a; tip: qsTr("Find live stations on YouTube")
                             onClicked: win.findStationsOnYouTube() }
                CardButton { objectName: "openText"; visible: win.textBook; small: true; glyph: 0xf02d; tip: qsTr("Open the text")
                             onClicked: win.showText() }
                CardButton { objectName: "chaptersButton"; visible: win.deck === "book"; small: true; glyph: 0xf03a; tip: qsTr("Chapters")
                             onClicked: win.folderBook ? folderChapters.open() : win.showText(reader => reader.showContents()) }
                CardButton { objectName: "lyricsButton"; visible: win.deck === "song"; small: true; glyph: 0xf130; lit: lyricsPanel.opened; tip: qsTr("Lyrics (W)")
                             onClicked: lyricsPanel.opened ? lyricsPanel.close() : lyricsPanel.open() }
                CardButton {
                    objectName: "place-queue"
                    visible: win.deck === "song" && !win.wide    // there Up next is in sight
                    glyph: 0xf03a
                    small: true
                    lit: win.view === "queue"
                    tip: qsTr("Up next (3)")
                    onClicked: win.show("queue")
                    Rectangle {
                        visible: player.upNext.length > 0
                        anchors { right: parent.right; top: parent.top; rightMargin: 2; topMargin: 2 }
                        width: Math.max(14, badge.implicitWidth + 6)
                        height: 14
                        radius: 7
                        color: pal.accent
                        Text { textFormat: Text.PlainText; id: badge; anchors.centerIn: parent; text: player.upNext.length; color: theme.accentForeground; font.family: win.glyphs; font.pixelSize: 9 }
                    }
                }
            }

            // The crumb back, for a list opened from another.
            Text {
                textFormat: Text.PlainText
                id: crumbText
                objectName: "crumb"
                visible: win.crumb !== ""
                anchors { top: searchWrap.bottom; left: parent.left; topMargin: 12; leftMargin: win.listLeft + 22 }
                text: (win.rightToLeft ? "→  " : "←  ") + win.crumb
                // Cut short where the line beside it (Download all) begins.
                width: Math.min(implicitWidth, parent.width - 44 - (addBar.visible ? addBar.taken : 0))
                elide: Text.ElideRight
                color: crumbArea.containsMouse ? pal.soft : pal.dim
                font.pixelSize: 13
                MouseArea { id: crumbArea; anchors.fill: parent; anchors.margins: -6; hoverEnabled: true; onClicked: win.goBack() }
            }

            // Adding with the mouse what had only a key: a station, a tag.
            Item {
                id: addBar
                objectName: "addBar"
                readonly property bool station: win.view === "radio" && !radio.searched && radio.open === "" && radio.browse === ""
                readonly property bool tag: win.view === "tags" && tags.open === "" && tags.available
                readonly property bool playlists: win.view === "imports" && imports.open === ""
                readonly property bool finding: win.view === "imports" && imports.open !== "" && !imports.openSearched && imports.openPending > 0
                readonly property bool saveable: win.toSave.length > 0
                // Recording is shown on every page, so it is never forgotten.
                readonly property bool recording: typeof recorder !== "undefined" && recorder.recording
                readonly property bool browser: typeof handoff !== "undefined" && handoff.title !== "" && win.view === "library"
                readonly property bool playingStation: typeof recorder !== "undefined" && win.view === "radio" && player.live
                visible: recording || station || tag || playlists || finding || saveable || browser || playingStation
                // What it holds at the right, for the crumb to stop before.
                readonly property real taken: (addLabel.visible ? addLabel.width + 12 : 0) + (recordLabel.visible ? recordLabel.width + 12 : 0)
                Ui.TextLink {
                    id: recordLabel
                    visible: addBar.playingStation && !addBar.recording
                    anchors { right: addLabel.visible ? addLabel.left : parent.right; rightMargin: addLabel.visible ? 16 : 22
                              verticalCenter: parent.verticalCenter }
                    text: qsTr("● Record")
                    pal: win.colours
                    areaName: "record"
                    onClicked: win.toggleRecording()
                }
                anchors { top: searchWrap.bottom; left: parent.left; right: parent.right; topMargin: 10; leftMargin: win.listLeft }
                height: 18
                transform: Translate { x: win.slide }
                Ui.TextLink {
                    id: addLabel
                    anchors { right: parent.right; rightMargin: 22; verticalCenter: parent.verticalCenter }
                    width: Math.min(implicitWidth, parent.width - 130)
                    elide: Text.ElideRight
                    visible: addBar.recording || addBar.finding || addBar.saveable || addBar.playlists || addBar.tag || addBar.station || addBar.browser
                    text: addBar.recording ? qsTr("■ Stop recording (%1 min)").arg(recorder.minutes)
                          : addBar.browser ? qsTr("Continue “%1” here").arg(handoff.title)
                          : addBar.finding ? qsTr("Find on YouTube")
                          : addBar.saveable ? qsTr("Download all (%1)").arg(win.toSave.length)
                          : addBar.playlists ? qsTr("Import a list…") : addBar.tag ? qsTr("Tag the song playing…") : qsTr("Add a station…")
                    pal: win.colours
                    areaName: "addThing"
                    onClicked: addBar.recording ? recorder.stop() : addBar.browser ? handoff.take() : addBar.finding ? imports.findOpen() : addBar.saveable ? win.saveAll(imports.open, imports.openName) : addBar.playlists ? importBox.open() : addBar.tag ? win.tagPlaying() : stationBox.open()
                }
            }

            // Up next: all of it away at once.
            Item {
                id: queueBar
                objectName: "queueBar"
                visible: win.view === "queue" && player.upNext.length > 1
                Ui.TextLink {
                    anchors { left: parent.left; leftMargin: 22; verticalCenter: parent.verticalCenter }
                    text: qsTr("Save as a list")
                    pal: win.colours
                    areaName: "saveUpNext"
                    onClicked: win.saveUpNext()
                }
                anchors { top: searchWrap.bottom; left: parent.left; right: parent.right; topMargin: 10; leftMargin: win.listLeft }
                height: 18
                transform: Translate { x: win.slide }
                Ui.TextLink {
                    anchors { right: parent.right; rightMargin: 22; verticalCenter: parent.verticalCenter }
                    text: qsTr("Clear Up next")
                    pal: win.colours
                    areaName: "clearUpNext"
                    onClicked: win.clearUpNext()
                }
            }

            // The bottom buttons: one for each kind of thing. A later kind is
            // one more line here; names show while there is room for them.
            Ui.BottomRow {
                id: tabs
                objectName: "tabs"
                anchors { bottom: parent.bottom; left: parent.left; right: parent.right }
                readonly property var all: [
                    { id: "song", name: qsTr("Song"), go: "library", glyph: 0, path: "M4 5h16a2 2 0 0 1 2 2v10a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V7a2 2 0 0 1 2-2zM8 9a2 2 0 1 0 0.01 0zM16 9a2 2 0 1 0 0.01 0zM6 19l2-3.500h8l2 3.500",
                      tip: qsTr("Your music and lists (1)") },
                    { id: "radio", name: qsTr("Radio"), go: "radio", glyph: 0xf012, tip: qsTr("Radio (9)") },
                    { id: "book", name: qsTr("Book"), go: "books", glyph: 0xf02d, tip: qsTr("Books (8)") }
                ]
                items: all.filter(k => win.shown[k.id]).concat(win.pages.map(p => ({ id: "page:" + p.id, name: p.name, go: "page:" + p.id, glyph: p.glyph || 0xf12e, tip: p.name })))
                current: win.section
                pal: win.colours
                iconFont: win.glyphs
                corner: Math.min(6, theme.radius)
                onChosen: go => win.show(go)
            }

            Rectangle {
                visible: win.wide
                x: win.listLeft
                width: 1
                anchors { top: parent.top; bottom: tabs.top }
                color: pal.line
            }
            Ui.SectionHeader {
                id: sideHeader
                visible: win.wide
                anchors { top: controls.bottom; left: parent.left; topMargin: 4 }
                width: win.listLeft
                height: 30
                pal: win.colours
                text: win.deck === "radio" ? qsTr("On this station") : win.deck === "book" ? qsTr("Chapters") : qsTr("Up next")
            }
            Text {
                textFormat: Text.PlainText
                visible: win.wide && sideList.count === 0
                anchors { top: sideHeader.bottom; left: parent.left; topMargin: 16; leftMargin: 24 }
                width: win.listLeft - 48
                wrapMode: Text.WordWrap
                text: win.deck === "radio" ? (player.stationSilent ? qsTr("This station doesn't send song names") : qsTr("Nothing heard yet")) : win.deck === "book" ? qsTr("Open or listen to see its chapters") : qsTr("Nothing is queued")
                color: pal.dim
                font.pixelSize: 13
            }
            ListView {
                id: sideList
                objectName: "sideList"
                visible: win.wide
                anchors { top: sideHeader.bottom; left: parent.left; bottom: bar.top; topMargin: 4 }
                width: win.listLeft
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: win.sideRows
                ScrollBar.vertical: ScrollBar {}
                delegate: Ui.ListRow {
                    id: side
                    required property var modelData
                    width: ListView.view.width
                    pal: win.colours
                    metaFont: win.glyphs
                    name: modelData.name
                    meta: modelData.meta
                    on: modelData.on
                    onClicked: win.sidePick(modelData)
                    RowButton {
                        objectName: "sideKeep"
                        visible: !!side.modelData.keep
                        glyph: 0xf08a
                        tip: qsTr("Keep this song")
                        onClicked: win.sideKeep(side.modelData.name)
                    }
                }
            }

            GridView {
                id: grid
                objectName: "coverGrid"
                visible: win.gridded
                transform: Translate { x: win.slide }
                anchors { fill: list; leftMargin: 12; rightMargin: 12 }
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                // What can be opened or played; headings and hints have no cover.
                readonly property var coverRows: !win.gridded ? [] : win.rows.map((e, i) => e.kind === "header" || e.kind === "hint" ? -1 : i)
                                                                               .filter(i => i >= 0)
                model: coverRows
                cellWidth: width / Math.max(2, Math.floor(width / 105))
                cellHeight: cellWidth + 26
                Connections {
                    target: list
                    function onCurrentIndexChanged() {
                        const at = grid.coverRows.indexOf(list.currentIndex)
                        if (at >= 0) grid.positionViewAtIndex(at, GridView.Contain)
                    }
                }
                delegate: Item {
                    id: cell
                    required property int modelData
                    readonly property var entry: win.rows[modelData] || ({ name: "", kind: "" })
                    readonly property bool playing: entry.kind === "song" && (entry.path || "") !== "" && player.path === entry.path
                    width: grid.cellWidth
                    height: grid.cellHeight
                    Rectangle {
                        anchors { fill: parent; margins: 3 }
                        radius: Math.min(8, theme.radius)
                        color: list.currentIndex === cell.modelData || area.containsMouse ? pal.bg1 : "transparent"
                        border.color: cell.playing ? pal.accent : "transparent"
                    }
                    Picture {
                        id: cover
                        anchors { top: parent.top; topMargin: 8; horizontalCenter: parent.horizontalCenter }
                        width: parent.width - 16
                        height: width
                        radius: 6
                        key: cell.entry.path || cell.entry.name || ""
                    }
                    Text {
                        anchors { top: cover.bottom; topMargin: 4; left: cover.left; right: cover.right }
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                        textFormat: Text.PlainText
                        text: cell.entry.name || ""
                        color: cell.playing ? pal.accent : pal.ink
                        font.pixelSize: 11
                    }
                    MouseArea {
                        id: area
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: mouse => {
                            list.currentIndex = cell.modelData
                            if (mouse.button === Qt.RightButton) {
                                const at = mapToItem(null, mouse.x, mouse.y)
                                win.openRowMenu(cell.modelData, at.x, at.y)
                            } else
                                win.openCurrent()
                        }
                    }
                }
            }

            ListView {
                id: list
                transform: Translate { x: win.slide }
                objectName: "list"
                visible: !win.gridded
                anchors {
                    top: crumbText.visible ? crumbText.bottom : queueBar.visible ? queueBar.bottom : addBar.visible ? addBar.bottom : searchWrap.bottom
                    topMargin: 8
                    left: parent.left
                    right: parent.right
                    leftMargin: win.listLeft
                    bottom: bar.top
                }
                clip: true
                model: win.rows
                currentIndex: 0
                keyNavigationEnabled: false
                boundsBehavior: Flickable.StopAtBounds
                highlightMoveDuration: 140
                // The row in the hand, lifted off the list and following.
                Rectangle {
                    objectName: "dragged"
                    parent: list
                    visible: opacity > 0
                    opacity: list.dragFrom >= 0 ? 1 : 0
                    scale: list.dragFrom >= 0 ? 1.03 : 1
                    Behavior on scale { NumberAnimation { duration: 120 } }
                    z: 20
                    x: 10
                    width: list.width - 20
                    height: 40
                    y: Math.max(0, Math.min(list.height - height, list.dragY - height / 2))
                    radius: Math.min(8, theme.radius)
                    color: pal.bg2
                    border.color: pal.accent
                    Text {
                        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 16; rightMargin: 16 }
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: list.dragFrom >= 0 && win.rows[list.dragFrom] ? win.rows[list.dragFrom].name : ""
                        color: pal.ink
                        font.pixelSize: 14
                    }
                }
                // A row of Up next being dragged: from where, to where, and
                // the list moving on when held near its top or foot.
                property int dragFrom: -1
                property int dragTo: -1
                property real dragY: 0
                onModelChanged: { dragFrom = -1; dragTo = -1 }
                function dragOver() {
                    const i = indexAt(width / 2, contentY + Math.max(1, Math.min(height - 1, dragY)))
                    if (i >= (win.view === "queue" ? 1 : 0))    // Up next: never onto the song playing
                        dragTo = i
                }
                Timer {
                    interval: 30; repeat: true
                    running: list.dragFrom >= 0 && (list.dragY < 34 || list.dragY > list.height - 34)
                    onTriggered: {
                        const way = list.dragY < 34 ? -10 : 10
                        list.contentY = Math.max(list.originY, Math.min(list.originY + list.contentHeight - list.height, list.contentY + way))
                        list.dragOver()
                    }
                }
                highlightRangeMode: ListView.ApplyRange
                preferredHighlightBegin: 0
                preferredHighlightEnd: height
                ScrollBar.vertical: ScrollBar {}

                delegate: Ui.RowFrame {
                    id: row
                    required property var modelData
                    required property int index
                    readonly property bool opens: modelData.kind === "show" || modelData.kind === "collection" || modelData.kind === "folder" || modelData.kind === "tag" || modelData.kind === "channel"
                                                  || modelData.kind === "browse" || modelData.kind === "country" || modelData.kind === "link"
                                                  || modelData.kind === "action" || (modelData.kind === "entry" && modelData.folder)
                    readonly property bool quiet: modelData.kind === "header" || modelData.kind === "hint"
                    readonly property bool isImport: modelData.kind === "import"
                    readonly property bool isBook: modelData.kind === "book"
                    // A station, and how it did when tried (fast, ok, slow, dead or "").
                    readonly property bool isStation: modelData.kind === "song" && (modelData.path || "").startsWith("radio:")
                    readonly property string speed: isStation && stationCheck.revision >= 0 ? stationCheck.speedOf(modelData.path) : ""
                    readonly property bool isPlaying: modelData.current !== undefined ? modelData.current
                                                      : (modelData.kind === "song" && (modelData.path || "") !== "" && player.path === modelData.path)
                    readonly property bool here: ListView.isCurrentItem
                    pal: win.colours
                    chosen: here
                    readonly property var saving: downloads.active[modelData.path]
                    // Inside an open folder: one step in for each level.
                    readonly property int indent: (modelData.depth || 0) * 20
                    // Songs and folders show their picture.
                    readonly property string sourceName: {
                        const from = isImport ? (modelData.source || "") : modelData.kind === "folder" ? (modelData.name || "") : ""
                        const found = (isImport ? /spotify|youtube|youtu\.be|soundcloud|apple/i : /^(spotify|youtube|soundcloud|apple music)$/i).exec(from)
                        return found ? found[0].toLowerCase().replace("youtu.be", "youtube").split(" ")[0] : ""
                    }
                    // A song's tags as icons; a tag's own icon on the Tags page.
                    readonly property var mine: modelData.kind === "song" && modelData.path ? (tags.revision, tags.tagsAt(modelData.path)) : []
                    readonly property var icons: {
                        if (modelData.kind === "tag")
                            return win.tagIcon(modelData.name) !== "" ? [win.tagIcon(modelData.name)] : []
                        const names = mine.map(win.tagIcon)
                        const service = names.find(n => win.serviceTags.includes(n))
                        const genre = names.find(n => n !== "" && !win.serviceTags.includes(n))
                        return [service, genre].filter(n => !!n)
                    }
                    readonly property string words: mine.filter(t => !win.serviceTags.includes(win.tagIcon(t))).join(" · ")
                    readonly property int iconRoom: modelData.kind === "song" && icons.length > 0 ? icons.length * 19 : 0
                    readonly property bool pictured: (modelData.kind === "song" || modelData.kind === "folder" || modelData.kind === "book") && (modelData.path || "") !== ""
                                                     && !(modelData.path || "").startsWith("web:") && !(modelData.path || "").startsWith("ext:")

                    width: ListView.view.width
                    height: modelData.kind === "header" ? 30 : 40
                    // Not for the user: faded, still there to take back.
                    readonly property bool nope: modelData.kind === "song" && win.isNotForMe(modelData)
                    opacity: list.dragFrom === index ? 0 : nope && !here && !hovered ? 0.45 : 1

                    // A book: filled as far as it is read, as a chapter's row
                    // in the reader (aqua once it is finished).
                    Ui.RowFill {
                        visible: row.isBook && (row.modelData.progress || 0) > 0
                        share: row.modelData.progress || 0
                        color: (row.modelData.progress || 0) >= 0.995 ? pal.aqua : pal.accent
                        opacity: (row.modelData.progress || 0) >= 0.995 ? 0.14 : 0.18
                    }

                    Ui.SectionHeader {
                        visible: row.modelData.kind === "header"
                        anchors.fill: parent
                        text: visible ? row.modelData.name : ""
                        pal: win.colours
                    }
                    // A hint, or something wrong to tell.
                    Text {
                        textFormat: Text.PlainText
                        visible: row.modelData.kind === "hint"
                        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: 26; rightMargin: 24 }
                        horizontalAlignment: Text.AlignLeft
                        elide: Text.ElideRight
                        text: row.modelData.name
                        color: row.modelData.problem ? pal.dead : pal.dim
                        font.pixelSize: 12
                        font.italic: !row.modelData.problem
                    }

                    // Playing: an accent sweep that moves along with the song.
                    Ui.RowFill {
                        visible: row.isPlaying && !player.loading && !player.live
                        share: player.duration > 0 ? player.position / player.duration : 0
                        color: pal.accent
                        opacity: 0.12
                    }
                    // Still loading in: a soft pulse.
                    Rectangle {
                        id: loadFill
                        readonly property bool on: row.isPlaying && (player.loading || player.live)
                        visible: on
                        anchors.fill: parent
                        color: player.live ? pal.accent : pal.aqua
                        opacity: 0.08
                        SequentialAnimation on opacity {
                            running: loadFill.on && player.loading
                            loops: Animation.Infinite
                            NumberAnimation { to: 0.20; duration: 600; easing.type: Easing.InOutSine }
                            NumberAnimation { to: 0.07; duration: 600; easing.type: Easing.InOutSine }
                        }
                    }
                    // Saving into the library: a fill that grows with it.
                    Ui.RowFill {
                        visible: row.saving !== undefined
                        share: Math.max(0.04, (row.saving || 0) / 100)
                        color: pal.aqua
                        opacity: 0.20
                    }
                    // A folder without its own picture: four of its songs'.
                    readonly property var mosaic: row.pictured && row.modelData.kind === "folder" && row.sourceName === "" ? covers.mosaicOf(row.modelData.path) : []
                    Picture {
                        visible: row.pictured && row.mosaic.length === 0 && !(row.modelData.kind === "folder" && row.sourceName !== "")
                        anchors { left: parent.left; verticalCenter: parent.verticalCenter
                                  leftMargin: row.indent + (row.opens ? 42 : row.modelData.status !== undefined ? 40 : 22) }
                        width: 30
                        height: 30
                        radius: 5
                        key: row.pictured && row.mosaic.length === 0 ? row.modelData.path : ""
                        address: row.modelData.logo || ""
                    }
                    // Where it comes from, by its own icon; the songs inside keep their pictures.
                    SourceIcon {
                        visible: row.sourceName !== "" && row.modelData.kind === "folder"
                        anchors { left: parent.left; verticalCenter: parent.verticalCenter; leftMargin: row.indent + 46 }
                        source: row.sourceName
                        size: 22
                    }
                    SourceIcon {
                        visible: row.sourceName !== "" && row.isImport
                        anchors { left: parent.left; verticalCenter: parent.verticalCenter; leftMargin: 22 }
                        source: row.sourceName
                        size: 16
                    }
                    Grid {
                        objectName: "mosaic"
                        visible: row.mosaic.length > 0
                        anchors { left: parent.left; verticalCenter: parent.verticalCenter; leftMargin: row.indent + 42 }
                        columns: 2
                        spacing: 1
                        Repeater {
                            model: row.mosaic.length > 0 ? 4 : 0
                            delegate: Picture {
                                required property int index
                                width: 14.5
                                height: 14.5
                                radius: 2
                                key: row.mosaic[index % row.mosaic.length]
                            }
                        }
                    }

                    Text {
                        textFormat: Text.PlainText
                        anchors { left: parent.left; verticalCenter: parent.verticalCenter; leftMargin: 24 + row.indent }
                        visible: !row.quiet && (row.opens || (row.isImport && row.sourceName === "") || row.modelData.status !== undefined)
                                 && !(row.modelData.kind === "tag" && row.icons.length > 0 && win.view === "tags")
                        // An open folder's arrow points down, turning as it opens.
                        rotation: row.modelData.open ? (win.rightToLeft ? -90 : 90) : 0
                        Behavior on rotation { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
                        text: row.modelData.kind === "tag" && !row.modelData.genre ? "#"
                              : row.modelData.kind === "tag" ? "♪"
                              : row.modelData.kind === "link" || row.modelData.kind === "action" ? String.fromCharCode(row.modelData.glyph)
                              : row.modelData.status === "found" ? "✓"
                              : row.modelData.status === "unsure" ? "~"
                              : row.modelData.status === "pending" ? "·"
                              : row.modelData.status === "none" ? "×"
                              : (win.rightToLeft ? "◂" : "▸")
                        color: row.modelData.status === "found" ? pal.aqua : row.modelData.kind === "link" || row.modelData.kind === "action" ? pal.soft : pal.dim
                        font.pixelSize: 12
                        font.family: row.modelData.kind === "link" || row.modelData.kind === "action" ? win.glyphs : Qt.application.font.family
                    }
                    Text {
                        textFormat: Text.PlainText
                        id: rowName
                        anchors {
                            left: parent.left; right: rowActions.visible ? rowActions.left : countText.left; verticalCenter: parent.verticalCenter
                            leftMargin: row.indent + (row.opens || row.isImport ? 46 : row.modelData.status !== undefined ? 44 : 26) + (row.pictured ? 40 : 0) + row.iconRoom
                            rightMargin: 10
                        }
                        visible: !row.quiet
                        horizontalAlignment: Text.AlignLeft
                        elide: Text.ElideRight
                        text: row.isBook ? row.modelData.name + (row.modelData.source ? "   —   " + row.modelData.source : "")
                                           + (row.modelData.progress > 0 ? "      " + Math.round(row.modelData.progress * 100) + "%" : "")
                              : row.isImport ? row.modelData.name + "      " + (row.modelData.source || "")
                              : row.modelData.name + ((row.modelData.source || "") !== "" && (!row.opens || row.modelData.kind === "channel") && row.modelData.kind !== "channel"
                                                      ? "   —   " + row.modelData.source : "")
                        color: row.isPlaying ? pal.accent
                               : (row.modelData.missing || row.modelData.kind === "missing" || row.modelData.playable === false || (row.modelData.kind === "song" && !row.modelData.path)) ? pal.dim
                               : pal.ink
                        font.pixelSize: 14
                        font.weight: row.opens || row.isImport ? Font.Medium : Font.Normal
                    }
                    Row {
                        objectName: "tagIcons"
                        visible: !row.quiet && row.icons.length > 0 && row.modelData.kind === "song"
                        anchors { left: parent.left; verticalCenter: parent.verticalCenter; leftMargin: row.indent + 26 + (row.pictured ? 40 : 0) }
                        spacing: 4
                        Repeater { model: row.icons; delegate: TagIcon { required property string modelData; name: modelData } }
                    }
                    // A tag on the Tags page: its icon where the # stands.
                    TagIcon {
                        visible: row.modelData.kind === "tag" && row.icons.length > 0 && win.view === "tags"
                        name: visible ? row.icons[0] : ""
                        anchors { left: parent.left; verticalCenter: parent.verticalCenter; leftMargin: 23 + row.indent }
                    }
                    Text {
                        textFormat: Text.PlainText
                        id: countText
                        anchors { right: parent.right; verticalCenter: parent.verticalCenter; rightMargin: 24 }
                        visible: !row.quiet && !rowActions.visible && width > 24
                        readonly property bool hint: ["channel", "browse", "link", "action"].includes(row.modelData.kind) || (row.words !== "" && !row.opens)
                        width: hint ? Math.min(implicitWidth, Math.max(0, row.width - rowName.x - rowName.implicitWidth - 34)) : implicitWidth
                        elide: Text.ElideRight
                        text: row.saving !== undefined ? (row.saving < 0 ? "…" : row.saving + "%")
                              : row.modelData.kind === "list" ? qsTr("%Ln songs", "", row.modelData.songs)
                              : row.modelData.kind === "channel" || row.modelData.kind === "browse" || row.modelData.kind === "link"
                                || row.modelData.kind === "action" ? (row.modelData.source || "")
                              : row.modelData.genre ? ""
                              : row.modelData.detail !== undefined ? row.modelData.detail
                              : row.opens ? String(row.modelData.songs || 0)
                              : row.words !== "" ? row.words
                              : row.isImport ? row.modelData.found + " / " + row.modelData.songs
                              : row.isBook ? [win.bookLeft(row.modelData),
                                             // A narrow card keeps just the headphones: the title needs the room.
                                             row.width < 460 ? win.audiobookOf(row.modelData.contentId, audiobooks.revision).slice(0, 1)
                                                             : win.audiobookOf(row.modelData.contentId, audiobooks.revision)].filter(t => t !== "").join(row.width < 460 ? "  " : "    ")
                              : row.isStation ? win.speedMark(row.speed)
                              : ""
                        color: row.saving !== undefined ? pal.aqua
                               : row.speed === "fast" ? pal.aqua : row.speed === "ok" ? pal.soft
                               : row.speed === "dead" ? pal.dead : pal.dim
                        font.family: win.glyphs
                        font.pixelSize: 11
                    }
                    // While one is dragged, the rows between step aside, leaving
                    // the gap it would drop into.
                    readonly property real gap: list.dragFrom < 0 || list.dragTo < 0 ? 0
                        : list.dragFrom < row.index && row.index <= list.dragTo ? -row.height
                        : list.dragTo <= row.index && row.index < list.dragFrom ? row.height : 0
                    transform: Translate {
                        y: row.gap
                        Behavior on y { enabled: list.dragFrom >= 0; NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
                    }
                    MouseArea {
                        id: rowArea
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: !row.quiet
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        // In Up next a row can be picked up and put elsewhere.
                        readonly property bool movable: (win.view === "queue" && !row.modelData.current)
                                                        || (win.view === "lists" && lists.open !== "")
                        property real pressedAt: 0
                        property bool dragged: false
                        preventStealing: movable
                        cursorShape: list.dragFrom >= 0 ? Qt.ClosedHandCursor : Qt.ArrowCursor
                        onPressed: mouse => { pressedAt = mouse.y; dragged = false }
                        onPositionChanged: mouse => {
                            if (!movable || !(pressedButtons & Qt.LeftButton))
                                return
                            if (!dragged && Math.abs(mouse.y - pressedAt) < 8)
                                return
                            dragged = true
                            list.dragFrom = row.index
                            list.dragY = mapToItem(list, mouse.x, mouse.y).y
                            list.dragOver()
                        }
                        onReleased: {
                            const from = list.dragFrom, to = list.dragTo
                            list.dragFrom = -1
                            list.dragTo = -1
                            if (from >= 0 && to >= 0)
                                win.dropInUpNext(from, to)
                        }
                        onCanceled: { list.dragFrom = -1; list.dragTo = -1 }
                        // A folder opens or closes in place with one click;
                        // a right-click opens the row's menu at the pointer.
                        onClicked: mouse => {
                            if (dragged)
                                return
                            if (mouse.button === Qt.RightButton) {
                                const p = mapToItem(win.contentItem, mouse.x, mouse.y)
                                win.openRowMenu(row.index, p.x, p.y)
                                return
                            }
                            list.currentIndex = row.index
                            if (win.view === "library" && row.modelData.kind === "folder")
                                library.toggle(win.lib(row.index))
                        }
                        onDoubleClicked: mouse => {
                            if (mouse.button !== Qt.LeftButton)
                                return
                            list.currentIndex = row.index
                            if (!(win.view === "library" && row.modelData.kind === "folder"))
                                win.openCurrent()
                        }
                    }
                    // What the row can do, as buttons: on the chosen row and
                    // under the pointer, in place of its count. Two at most, each
                    // saying its key; ⋯ opens the rest. A song being saved shows how far
                    // instead.
                    Row {
                        id: rowActions
                        readonly property var actions: row.quiet || !(row.here || row.hovered) ? [] : win.actionsFor(row.index)
                        visible: actions.length > 0 && row.saving === undefined
                        anchors { right: parent.right; verticalCenter: parent.verticalCenter; rightMargin: 16 }
                        spacing: 2
                        Repeater {
                            model: rowActions.actions.filter(a => a.glyph > 0).slice(0, 2)
                            delegate: RowButton {
                                required property var modelData
                                objectName: "rowAction-" + modelData.id
                                glyph: modelData.glyph
                                tip: modelData.name + (modelData.key !== "" ? "  (" + modelData.key + ")" : "")
                                lit: modelData.id === "like" && modelData.glyph === 0xf004
                                onClicked: modelData.run()
                            }
                        }
                        RowButton {
                            objectName: "rowMore"
                            glyph: 0xf141
                            tip: qsTr("Everything else (right-click)")
                            onClicked: {
                                const p = mapToItem(win.contentItem, 0, height)
                                win.openRowMenu(row.index, p.x - 220, p.y)
                            }
                        }
                    }
                }
            }

            // An empty list says why, never a blank pane.
            Text {
                textFormat: Text.PlainText
                objectName: "empty"
                anchors.centerIn: list
                width: list.width - 80
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: pal.dim
                font.pixelSize: 13
                visible: list.count === 0 && (win.view !== "library" || !library.loading) && !(win.view === "radio" && radio.searching)
                         && !(win.onlineView && online.searching[win.view] === true)
                         && !(win.view === "radio" && radio.searching)
                text: win.addonPage ? (win.addonPage.source.message || qsTr("Nothing here"))
                      : win.view === "radio"
                      ? (radio.error !== "" ? qsTr("The search didn't work: %1").arg(radio.error)
                         : radio.searched ? qsTr("Nothing matches")
                         : qsTr("No stations yet. Press / and type a name or a genre, like jazz or lofi; F keeps one as a favourite."))
                      : win.onlineView
                      ? (!online.available ? qsTr("Online songs need yt-dlp, which isn't installed")
                         : online.errors[win.view] ? qsTr("The search didn't work: %1").arg(online.errors[win.view])
                         : online.results[win.view] !== undefined ? qsTr("Nothing matches")
                         : qsTr("Press / and type what to look for"))
                      : win.view === "search"
                      ? (search.query.trim() === "" ? qsTr("Type to search. Words, #tag, folder:name and genre:name narrow it down.")
                                                    : qsTr("Nothing matches"))
                      : win.view === "kept" ? qsTr("Nothing kept yet. While a station plays, press M, or the heart beside a song’s name.")
                      : win.view === "queue" ? qsTr("Nothing up next. Press A on a song or folder to add it.")
                      : win.view === "books" ? (books.scanning ? qsTr("Looking for books…")
                                                               : qsTr("No books yet. Put EPUB, PDF or text files in %1.").arg(books.folder))
                      : win.view === "imports" ? qsTr("Nothing imported yet. Press I to paste songs, a playlist link or a file's path, or drop a playlist file here.")
                      : win.view === "lists" ? qsTr("Nothing in this list yet. Press V on a song to add it.")
                      : win.view === "tags" ? (tags.available ? qsTr("No tags yet. Press T on a song or folder to tag it.")
                                                              : qsTr("Tags aren't being saved"))
                      : win.view === "liked"
                      ? (likes.available ? qsTr("No liked songs yet. Press F on a song to like it.")
                                         : qsTr("Likes aren't being saved"))
                      : (library.rootMissing ? qsTr("There is no Music folder at %1").arg(library.root)
                                             : qsTr("No songs or folders here"))
            }

            // A passing notice at the foot, seen even while a song plays;
            // Undo on it when something was taken away.
            Rectangle {
                id: noticeCard
                visible: opacity > 0
                opacity: win.notice !== "" ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: 160 } }
                anchors { left: parent.left; right: parent.right; bottom: bar.top; leftMargin: 20; rightMargin: 20; bottomMargin: 12 }
                height: 40
                z: 5
                radius: Math.min(8, theme.radius)
                color: pal.bg2
                border.color: pal.line
                border.width: 1
                Text {
                    textFormat: Text.PlainText
                    id: noticeText
                    objectName: "notice"
                    anchors { left: parent.left; right: undoText.visible ? undoText.left : parent.right; verticalCenter: parent.verticalCenter
                              leftMargin: 14; rightMargin: 14 }
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    text: win.notice
                    color: pal.ink
                    font.pixelSize: 13
                }
                Text {
                    textFormat: Text.PlainText
                    id: undoText
                    objectName: "undo"
                    visible: win.undoAction !== null
                    anchors { right: parent.right; verticalCenter: parent.verticalCenter; rightMargin: 14 }
                    text: qsTr("Undo")
                    color: pal.accent
                    font.pixelSize: 13
                    font.weight: Font.Medium
                    MouseArea { anchors.fill: parent; anchors.margins: -8; cursorShape: Qt.PointingHandCursor; onClicked: win.undoLast() }
                }
            }

            // What goes on behind the list, in one quiet line at the foot:
            // reading the library, matching an import, a search on its way,
            // finding genres, or something wrong. Gone when there is nothing.
            Item {
                id: bar
                objectName: "bar"
                anchors { bottom: tabs.top; left: parent.left; right: parent.right }
                height: status.text !== "" ? 28 : 0
                // How far the job is, when it can tell; -1 when it can't.
                readonly property var saving: Object.keys(downloads.active)
                readonly property real fraction: indexer.running && indexer.total > 0 ? indexer.done / indexer.total
                    : saving.length > 0 ? Math.max(-1, downloads.active[saving[0]] / 100)
                    : genres.running && genres.total > 0 ? genres.done / genres.total : -1
                readonly property bool working: status.text !== "" && storeError === "" && imports.waiting === ""
                Behavior on height { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
                clip: true
                Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: pal.line }
                Rectangle { objectName: "progress"; visible: bar.fraction >= 0; anchors.top: parent.top
                            width: parent.width * Math.min(1, bar.fraction); height: 2; color: pal.accent }
                Text {
                    textFormat: Text.PlainText
                    id: workSign
                    visible: bar.working
                    anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
                    text: String.fromCharCode(0xf021)
                    color: pal.dim
                    font.family: win.glyphs
                    font.pixelSize: 11
                    RotationAnimation on rotation { running: bar.working; loops: Animation.Infinite; from: 0; to: 360; duration: 1100 }
                }
                Text {
                    textFormat: Text.PlainText
                    id: status
                    objectName: "status"
                    anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: bar.working ? 40 : 20; rightMargin: 20 }
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    color: storeError !== "" || imports.waiting !== "" ? pal.dead : pal.dim
                    font.pixelSize: 12
                    text: storeError !== "" ? qsTr("Likes and plays aren't being saved: %1").arg(storeError)
                          : indexer.running && indexer.total > 0
                            ? qsTr("Reading your library: %1 of %2")
                                .arg(Number(indexer.done).toLocaleString(Qt.locale(translator.language), "f", 0))
                                .arg(Number(indexer.total).toLocaleString(Qt.locale(translator.language), "f", 0))
                          : win.view === "imports" && imports.reading ? qsTr("Reading the link…")
                          : win.view === "imports" && imports.waiting !== "" ? qsTr("Matching paused: %1 (R to retry)").arg(imports.waiting)
                          : win.view === "imports" && imports.matching ? qsTr("Matching on YouTube…")
                          : (win.onlineView && online.searching[win.view] === true) || (win.view === "radio" && radio.searching) ? qsTr("Searching…")
                          : win.view === "search" && (online.searching.yt === true || online.searching.sc === true) ? qsTr("Looking on YouTube and SoundCloud…")
                          : mixes.busy ? qsTr("Making a mix…")
                          : bar.saving.length > 0 ? qsTr("Saving to your music folder: %1%").arg(Math.max(0, downloads.active[bar.saving[0]]))
                          : genres.running && genres.total > 0 ? qsTr("Finding genres online: %1 of %2").arg(genres.done).arg(genres.total)
                          : ""
                }
            }
        }
    }

    // The words of the song playing: timed ones follow the song (the line
    // sung lit, a click on a line goes there); plain ones scroll. W or Esc closes.
    Popup {
        id: lyricsPanel
        objectName: "lyrics"
        // In the list's place, under the box; the card above keeps working.
        parent: list
        x: 0
        y: 0
        width: list.width
        height: list.height
        modal: false
        focus: true
        closePolicy: Popup.CloseOnEscape
        padding: 0
        background: Rectangle { color: pal.bg }
        enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 160; easing.type: Easing.OutCubic } }
        exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: 120 } }
        onOpened: { lookUp(); lyricsKeys.forceActiveFocus() }
        onClosed: list.forceActiveFocus()
        function lookUp() { lyrics.find(player.path, player.title, player.duration, player.nowPlaying) }
        // The song changes (or a station's does): its words.
        Connections {
            target: player
            enabled: lyricsPanel.opened
            function onSongChanged() { lyricsPanel.lookUp() }
            function onDurationChanged() { if (lyrics.lines.length === 0 && !lyrics.loading && lyrics.error !== "") lyricsPanel.lookUp() }
        }
        readonly property int sung: lyrics.lines.length > 0 ? lyrics.lineAt(player.position + 150 - win.lyricsOffset) : -1
        Item {
            id: lyricsKeys
            anchors.fill: parent
            Keys.onPressed: event => {
                if (event.key === Qt.Key_W || event.key === Qt.Key_Escape) lyricsPanel.close()
                else if (event.key === Qt.Key_Down || event.key === Qt.Key_J) plainView.contentY = Math.min(Math.max(0, plainView.contentHeight - plainView.height), plainView.contentY + 40)
                else if (event.key === Qt.Key_Up || event.key === Qt.Key_K) plainView.contentY = Math.max(0, plainView.contentY - 40)
                else return
                event.accepted = true
            }
            // A crumb back to the list, as a list opened from Your music has.
            Text {
                textFormat: Text.PlainText
                objectName: "lyricsBack"
                anchors { top: parent.top; left: parent.left; topMargin: 12; leftMargin: 22 }
                text: (win.rightToLeft ? "→  " : "←  ") + qsTr("Lyrics")
                color: backArea.containsMouse ? pal.ink : pal.soft
                font.pixelSize: 13
                font.weight: Font.Medium
                MouseArea { id: backArea; anchors.fill: parent; anchors.margins: -6; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: lyricsPanel.close() }
            }
            Text {
                textFormat: Text.PlainText
                anchors { top: parent.top; right: parent.right; topMargin: 15; rightMargin: 20 }
                width: Math.min(implicitWidth, parent.width * 0.65)
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignRight
                text: lyrics.loading ? qsTr("looking for them…") : lyrics.song + (lyrics.lines.length > 0 ? "   ·   " + qsTr("timed") : "")
                color: pal.dim
                font.pixelSize: 11
            }
            // Timed: the line sung kept in the middle.
            ListView {
                id: timedView
                objectName: "lyricLines"
                visible: lyrics.lines.length > 0
                anchors { fill: parent; topMargin: 44; bottomMargin: 14; leftMargin: 20; rightMargin: 20 }
                clip: true
                model: lyrics.lines
                currentIndex: lyricsPanel.sung
                highlightRangeMode: ListView.ApplyRange
                preferredHighlightBegin: height / 2 - 20
                preferredHighlightEnd: height / 2 + 20
                highlightMoveDuration: 300
                delegate: Text {
                    textFormat: Text.PlainText
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    topPadding: 4
                    bottomPadding: 4
                    wrapMode: Text.Wrap
                    text: modelData.text === "" ? "♪" : modelData.text
                    color: index === lyricsPanel.sung ? pal.accent : index < lyricsPanel.sung ? pal.dim : pal.ink
                    font.pixelSize: (index === lyricsPanel.sung ? 16 : 14) + (win.lyricsLarge ? 4 : 0)
                    MouseArea { anchors.fill: parent; onClicked: player.seek(parent.modelData.ms) }
                }
            }
            // Plain (or a station's): to scroll.
            Flickable {
                id: plainView
                visible: lyrics.lines.length === 0
                anchors { fill: parent; topMargin: 44; bottomMargin: 14; leftMargin: 20; rightMargin: 20 }
                clip: true
                contentHeight: plainText.height
                boundsBehavior: Flickable.StopAtBounds
                Text {
                    textFormat: Text.PlainText
                    id: plainText
                    width: plainView.width
                    wrapMode: Text.Wrap
                    lineHeight: 1.4
                    text: lyrics.loading ? "" : lyrics.error !== "" ? lyrics.error : lyrics.plain
                    color: lyrics.error !== "" ? pal.dim : pal.ink
                    font.pixelSize: 14
                }
            }
        }
    }

    // A row's menu: every action, its key on the right. Opens near the
    // pointer with a short fade; ↑ ↓ and Enter, or a click; Esc or a click
    // elsewhere closes it.
    Popup {
        id: rowMenu
        objectName: "rowMenu"
        property var actions: []
        property string title: ""
        property int pick: 0
        property real askY: 0    // where it was asked for
        y: askY + implicitHeight <= win.height - 8 ? Math.max(8, askY)
           : Math.max(8, Math.min(askY, win.height - 8) - implicitHeight)
        width: 290
        padding: 6
        focus: true
        modal: false
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle { color: pal.bg1; radius: Math.min(8, theme.radius); border.color: pal.line; border.width: 1 }
        enter: Transition {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 140; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.97; to: 1; duration: 140; easing.type: Easing.OutCubic }
        }
        exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: 100 } }
        onOpened: { pick = 0; menuKeys.forceActiveFocus() }
        onClosed: settings.opened ? settingsKeys.forceActiveFocus() : list.forceActiveFocus()
        function run(i) {
            const a = actions[i]
            close()
            if (a)
                a.run()
        }
        Item {
            id: menuKeys
            implicitWidth: menuColumn.implicitWidth
            implicitHeight: menuColumn.implicitHeight
            Keys.onPressed: event => {
                const k = event.key
                if (k === Qt.Key_Down || k === Qt.Key_J) rowMenu.pick = (rowMenu.pick + 1) % rowMenu.actions.length
                else if (k === Qt.Key_Up || k === Qt.Key_K) rowMenu.pick = (rowMenu.pick + rowMenu.actions.length - 1) % rowMenu.actions.length
                else if (k === Qt.Key_Return || k === Qt.Key_Enter || k === Qt.Key_Space) rowMenu.run(rowMenu.pick)
                else if (k === Qt.Key_Escape || k === Qt.Key_Menu) rowMenu.close()
                else return
                event.accepted = true
            }
            Column {
                id: menuColumn
                width: rowMenu.width - 12
                LayoutMirroring.enabled: win.rightToLeft
                LayoutMirroring.childrenInherit: true
                Text {
                    textFormat: Text.PlainText
                    width: parent.width
                    leftPadding: 10
                    rightPadding: 10
                    topPadding: 4
                    bottomPadding: 6
                    horizontalAlignment: Text.AlignLeft
                    elide: Text.ElideRight
                    text: rowMenu.title
                    color: pal.dim
                    font.pixelSize: 11
                }
                Repeater {
                    model: rowMenu.actions
                    delegate: Rectangle {
                        required property var modelData
                        required property int index
                        objectName: "menu-" + modelData.id
                        width: menuColumn.width
                        height: 30
                        radius: Math.min(5, theme.radius)
                        color: index === rowMenu.pick ? pal.bg2 : "transparent"
                        Text {
                            textFormat: Text.PlainText
                            anchors { left: parent.left; leftMargin: 10; verticalCenter: parent.verticalCenter }
                            width: parent.width - keyText.width - 30
                            horizontalAlignment: Text.AlignLeft
                            elide: Text.ElideRight
                            text: modelData.name
                            color: pal.ink
                            font.pixelSize: 13
                        }
                        Text {
                            textFormat: Text.PlainText
                            id: keyText
                            anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                            text: modelData.key
                            color: pal.dim
                            font.family: win.glyphs
                            font.pixelSize: 11
                        }
                        MouseArea {
                            anchors.fill: parent
                            hoverEnabled: true
                            onEntered: rowMenu.pick = index
                            onClicked: rowMenu.run(index)
                        }
                    }
                }
            }
        }
    }

    // Settings in four groups, as the bottom bar has them, and General.
    Ui.Panel {
        id: settings
        pal: win.colours
        corner: Math.min(8, theme.radius)
        objectName: "settings"
        readonly property bool narrow: win.width < 560
        width: Math.min(narrow ? 460 : 660, win.width - 24)
        // ↑ ↓ choose a row, ← → or Enter change it; Tab goes to the next group.
        property int tab: 0
        property int row: -1
        property string said: ""
        property bool toGuide: false       // the guide, once this is closed
        // The menu: General first, the three parts, a page for each add-on
        // that is on, then all of them. tab: 0 Song, 1 Radio, 2 Book,
        // 3 General, 4 all add-ons, 5 one add-on's (addonId).
        property string addonId: ""
        property bool inMenu: false        // a narrow window shows the menu first
        property string sure: ""           // the add-on "Remove" was pressed for once
        readonly property var entries: menuEntries()
        property bool typingSize: false    // the cache size is being typed in
        property int stamp: 0              // bumped when a saved choice changes
        onOpened: {
            tab = win.deck === "radio" ? 1 : win.deck === "book" ? 2 : 0
            row = -1; said = ""; sure = ""; typingSize = false
            inMenu = narrow
            settingsKeys.forceActiveFocus()
        }
        onClosed: { win.keysToList(); if (toGuide) { toGuide = false; Qt.callLater(guidePage.open) } }
        onTabChanged: { row = -1; said = ""; sure = ""; inMenu = false; page.contentY = 0 }
        onAddonIdChanged: { row = -1; said = ""; sure = ""; page.contentY = 0 }
        onAboutToShow: {
            if (typeof shortcut !== "undefined") shortcut.check()
            if (typeof addons !== "undefined") addons.reload()
        }
        Connections { target: prefs; function onChanged() { settings.stamp++ } }

        readonly property var seconds: [5, 10, 15, 30, 60]
        readonly property var languages: ["en", "hi", "gu", "mr", "bn", "ta", "te", "ur", "es", "fr", "de", "pt", "it", "ja", "zh", "ru"]
        function keep(name, key, value) { win[name] = value; prefs.setValue(key, value) }
        function languageName(code) {
            return code === "en" ? "English" : Qt.locale(code).nativeLanguageName || code
        }
        // The kinds of row: each says how ← → Enter change it.
        function toggle(label, on, set, note) {
            return { kind: "switch", label: label, on: on, note: note || "", run: () => set(!on) }
        }
        function chips(label, names, chosen, set, note) {
            return { kind: "chips", label: label, names: names, chosen: chosen, note: note || "", pick: set,
                     run: by => set((chosen + (by < 0 ? names.length - 1 : 1)) % names.length) }
        }
        function link(label, text, run, note) { return { kind: "link", label: label, value: text, note: note || "", run: run } }
        function info(label, note) { return { kind: "link", label: label, value: "", note: note, run: () => {} } }
        function stepper(label, shown, less, more, type, note) {
            return { kind: "stepper", label: label, value: shown, less: less, more: more, type: type, note: note || "",
                     run: by => by < 0 ? less() : more() }
        }
        function input(label, value, placeholder, commit, name, note) {
            return { kind: "input", label: label, value: value, placeholder: placeholder, commit: commit, name: name, note: note || "", run: null }
        }
        function secondsRow(label, value, set, name) {
            const step = by => set(Math.max(1, Math.min(600, value + by * (value + Math.min(by, 0) * 5 >= 5 ? 5 : 1))))
            const out = stepper(label, String(value), () => step(-1), () => step(1), text => set(Math.max(1, Math.min(600, parseInt(text) || value))))
            out.name = name
            return out
        }
        function head(title, rows) { if (rows.length) rows[0].head = title; return rows }

        function songRows() {
            const out = []
            const files = [link(qsTr("Music folder"), qsTr("Change…"), () => rootDialog.open(), library.root)]
            files[0].name = "changeRoot"
            if (typeof downloads !== "undefined" && downloads.format !== undefined)
                files.push(chips(qsTr("Download as"), ["Opus", "MP3"], downloads.format === "mp3" ? 1 : 0,
                                 i => downloads.format = i === 1 ? "mp3" : "opus"))
            if (typeof downloads !== "undefined" && downloads.cutAds !== undefined) {
                files.push(toggle(qsTr("Cut ads and talk from downloads"), downloads.cutAds, v => downloads.cutAds = v,
                                  qsTr("asks SponsorBlock; YouTube only")))
                files.push(toggle(qsTr("A downloaded list gets its own folder"),
                                  stamp >= 0 && String(prefs.value("downloads/listFolder", false)) === "true",
                                  v => prefs.setValue("downloads/listFolder", v)))
            }
            if (typeof imports !== "undefined")
                files.push(toggle(qsTr("Find imported songs on YouTube"), imports.findOnline, v => imports.findOnline = v,
                                  qsTr("every list, now and later: sends artist and title of songs you don’t have")))
            out.push(...head(qsTr("Files"), files))
            const playing = [secondsRow(qsTr("Back and forward, seconds"), win.jump, v => win.setJump(v), "jumpField")]
            if (typeof comfort !== "undefined") {
                const joins = [0, 2, 5], backs = [0, 5, 10, 30]
                const off = list => list.map(n => n === 0 ? qsTr("Off") : qsTr("%1 s").arg(n))
                playing.push(toggle(qsTr("Fade on pause and play"), comfort.fade, v => comfort.fade = v))
                playing.push(chips(qsTr("Fade between songs"), off(joins), Math.max(0, joins.indexOf(comfort.join)), i => comfort.join = joins[i]))
                playing.push(chips(qsTr("Go back after a long pause"), off(backs), Math.max(0, backs.indexOf(comfort.rewind)), i => comfort.rewind = backs[i]))
                playing.push(toggle(qsTr("Even out loudness"), comfort.even, v => comfort.even = v, qsTr("loud songs are turned down")))
            }
            out.push(...head(qsTr("Playing"), playing))
            out.push(...head(qsTr("View"), [toggle(qsTr("Songs as a grid of covers"), win.showCovers, v => win.setShowCovers(v), qsTr("or press G"))]))
            const offset = win.lyricsOffset
            const shift = by => keep("lyricsOffset", "lyrics/offset", Math.max(-5000, Math.min(5000, offset + by * 500)))
            const words = []
            if (typeof lyrics !== "undefined")
                words.push(toggle(qsTr("Look up online"), lyrics.enabled, v => lyrics.enabled = v, qsTr("found ones are kept on this computer")))
            words.push(toggle(qsTr("Open with the card"), win.lyricsAuto, v => keep("lyricsAuto", "lyrics/auto", v)))
            words.push(stepper(qsTr("Timing"), qsTr("%1 s").arg(offset / 1000), () => shift(-1), () => shift(1), null, qsTr("− earlier · + later")))
            words.push(chips(qsTr("Text size"), [qsTr("Normal"), qsTr("Large")], win.lyricsLarge ? 1 : 0,
                             i => keep("lyricsLarge", "lyrics/large", i === 1)))
            out.push(...head(qsTr("Lyrics"), words))
            const tagged = []
            if (typeof genres !== "undefined")
                tagged.push(toggle(qsTr("Look up genres online (iTunes)"), genres.enabled, v => genres.enabled = v,
                                  qsTr("Sends each song’s artist and title to Apple, and to Last.fm with your key")))
            if (typeof autoTags !== "undefined") {
                tagged.push(toggle(qsTr("Tag songs by genre"), autoTags.byGenre, v => autoTags.byGenre = v))
                tagged.push(toggle(qsTr("Tag songs by where they came from"), autoTags.bySource, v => autoTags.bySource = v))
            }
            if (typeof genres !== "undefined")
                tagged.push(input(qsTr("Last.fm key, for its tags"), genres.lastfmKey, qsTr("free, from last.fm"),
                                  text => genres.lastfmKey = text, "lastfmKey", genres.lastfmError))
            out.push(...head(qsTr("Tags"), tagged))
            if (typeof online !== "undefined") {
                const limit = online.cacheLimitMb
                const custom = typingSize || (limit !== 1000 && limit !== 2000)
                const cache = [chips(qsTr("Keep up to"), ["1 GB", "2 GB", qsTr("custom")], custom ? 2 : limit === 2000 ? 1 : 0,
                                     i => { typingSize = i === 2; if (i < 2) online.cacheLimitMb = i === 0 ? 1000 : 2000 })]
                if (custom)
                    cache.push(input(qsTr("Your size, in GB"), String(limit / 1000), "", text => {
                        const gb = parseFloat(text.replace(",", "."))
                        if (gb > 0) online.cacheLimitMb = Math.round(Math.min(gb, 500) * 1000)
                    }, "cacheSize"))
                cache.push(link(qsTr("In use now: %1").arg(win.megabytes(online.cacheBytes)), qsTr("Empty"),
                                () => said = qsTr("Let go of %1").arg(win.megabytes(online.emptyCache())),
                                qsTr("songs saved to your library stay")))
                out.push(...head(qsTr("Online songs"), cache))
            }
            return out
        }
        function radioRows() {
            const rates = [0, 64, 128, 192]
            const never = input(qsTr("Never show"), radio.neverGenres.join(", "), qsTr("genres, like news, talk"),
                                text => radio.setNeverGenresText(text), "neverGenres")
            return head(qsTr("Which stations show"), [
                toggle(qsTr("Hide ones that don't work"), radio.hideBroken, v => radio.hideBroken = v),
                toggle(qsTr("Hide slow ones"), radio.hideSlow, v => radio.hideSlow = v),
                chips(qsTr("Lowest quality"), [qsTr("Any"), "64", "128", "192"], Math.max(0, rates.indexOf(radio.minBitrate)),
                      i => radio.minBitrate = rates[i]),
                never
            ]).concat(head(qsTr("Your stations"), [
                link(qsTr("Import stations…"), qsTr("Choose…"), () => stationFile.open(), qsTr("M3U, PLS, XSPF")),
                link(qsTr("Export stations"), qsTr("Save"), () => {
                    const path = radio.exportStations(library.root + "/Songbook stations.m3u")
                    said = path !== "" ? qsTr("Saved to %1").arg(path) : qsTr("Couldn't save the stations")
                }, qsTr("as an M3U"))
            ])).concat(head(qsTr("Privacy"), [
                toggle(qsTr("Tell RadioBrowser what you play"), radio.reportPlays, v => radio.reportPlays = v, qsTr("sends which of its stations you start"))
            ]))
        }
        function bookRows() {
            const out = []
            if (typeof books !== "undefined")
                out.push(...head(qsTr("Files"), [info(qsTr("Books folder"), books.folder)]))
            out.push(...head(qsTr("Playing"), [
                secondsRow(qsTr("Back, seconds"), win.bookBack, v => keep("bookBack", "book/back", v), "bookBack"),
                secondsRow(qsTr("Forward, seconds"), win.bookForward, v => keep("bookForward", "book/forward", v), "bookForward")
            ]))
            if (typeof dictionary !== "undefined") {
                const meanings = [toggle(qsTr("Show word meanings"), dictionary.enabled, v => dictionary.enabled = v)]
                if (dictionary.language !== undefined) {
                    const at = Math.max(0, languages.indexOf(dictionary.language))
                    meanings.push(link(qsTr("Words in"), languageName(dictionary.language) + "  ›",
                                       by => dictionary.language = languages[(at + (by < 0 ? languages.length - 1 : 1)) % languages.length]))
                    const sources = ["auto", "online", "offline"]
                    meanings.push(chips(qsTr("Look up"), [qsTr("Auto"), qsTr("Online"), qsTr("Offline")], Math.max(0, sources.indexOf(dictionary.source)),
                                        i => dictionary.source = sources[i], qsTr("Offline keeps the word here")))
                }
                if (dictionary.downloadMb !== undefined) {
                    const got = dictionary.offlineInstalled, coming = dictionary.downloading >= 0
                    meanings.push(link(qsTr("Offline dictionary (English)"),
                                       coming ? dictionary.downloading + "%" : got ? qsTr("Delete") : qsTr("Download"),
                                       () => { if (dictionary.downloading >= 0) return; got ? dictionary.removeOffline() : dictionary.downloadOffline() },
                                       dictionary.downloadError !== "" ? dictionary.downloadError : got ? "" : qsTr("%1 MB").arg(dictionary.downloadMb)))
                }
                out.push(...head(qsTr("Word meanings"), meanings))
            }
            return out
        }
        function generalRows() {
            const out = []
            const saved = (key, fallback) => stamp >= 0 ? prefs.value(key, fallback) : fallback
            const openAs = chips(qsTr("Open as"), [qsTr("Card"), qsTr("Side panel")], saved("window/openAs", "card") === "panel" ? 1 : 0,
                                 i => prefs.setValue("window/openAs", i === 1 ? "panel" : "card"))
            openAs.name = "window/openAs"
            const side = chips(qsTr("Side"), [qsTr("Left"), qsTr("Right")], saved("window/side", "right") === "left" ? 0 : 1,
                               i => prefs.setValue("window/side", i === 0 ? "left" : "right"))
            side.name = "window/side"
            const wide = []
            if (saved("window/openAs", "card") === "panel") {
                const now = Math.max(360, Math.min(900, Number(saved("panel/width", 360)) || 360))
                const set = v => { prefs.setValue("panel/width", Math.max(360, Math.min(900, v))); stamp++ }
                const row = stepper(qsTr("Side panel width"), String(now), () => set(now - 20), () => set(now + 20),
                                    text => set(parseInt(text) || now), qsTr("360 at the narrowest, 900 at the widest"))
                row.name = "panelWidth"
                wide.push(row)
            }
            out.push(...head(qsTr("Window"), [openAs, side, ...wide, info(qsTr("Theme"), qsTr("Following your Omarchy theme"))]))
            if (typeof unguarded !== "undefined" && unguarded)
                out.push(...head(qsTr("Network"), [info(qsTr("Your proxy is used"),
                    qsTr("so Songbook can't check that stations and links don't lead to devices on your home network"))]))
            if (typeof sound !== "undefined")
                out.push(...head(qsTr("Sound"), [
                    toggle(qsTr("Pause when headphones unplug"), sound.pauseOnUnplug, v => sound.pauseOnUnplug = v),
                    toggle(qsTr("Pause for other players"), sound.pauseForOthers, v => sound.pauseForOthers = v, qsTr("plays on after 3 s of quiet"))
                ]))
            if (typeof comfort !== "undefined")
                out.push(...head(qsTr("Comfort"), [
                    toggle(qsTr("Sleep timer fades out"), comfort.sleepFade, v => comfort.sleepFade = v),
                    toggle(qsTr("Notice when the song changes"), comfort.notify, v => comfort.notify = v),
                    toggle(qsTr("Song title on the bar"), comfort.barTitle, v => comfort.barTitle = v, qsTr("beside Songbook's icon")),
                    link(qsTr("First steps"), qsTr("Show"), () => { settings.close(); tour.open() }),
                    link(qsTr("Guide"), qsTr("Open"), () => { settings.toGuide = true; settings.close() })
                ]))
            const part = (id, label) => toggle(label, win.shown[id], v => {
                if (!win.setShown(id, v))
                    said = qsTr("One of Song, Radio and Book stays on")
            })
            out.push(...head(qsTr("Bottom row"), [part("song", qsTr("Song")), part("radio", qsTr("Radio")), part("book", qsTr("Book"))]))
            const keys = []
            if (typeof shortcut !== "undefined" && shortcut.state !== "")
                keys.push(link(qsTr("Super + M opens Songbook"),
                               shortcut.state === "added" ? qsTr("Set ✓") : shortcut.state === "free" ? qsTr("Add")
                                                          : qsTr("used for %1").arg(shortcut.takenBy),
                               () => { const why = shortcut.add(); if (why !== "") said = why }))
            keys.push(link(qsTr("All keys"), qsTr("Show"), () => { settings.close(); help.open() }))
            out.push(...head(qsTr("Keyboard"), keys))
            if (typeof backup !== "undefined") {
                const marks = [
                    link(qsTr("Back up your marks"), qsTr("Back up"), () => {
                        const file = backup.write()
                        said = file !== "" ? qsTr("Saved “%1” in %2").arg(file.split("/").pop()).arg(backup.folder) : qsTr("Couldn't write the backup")
                    }, qsTr("likes, plays, tags, stations")),
                    link(qsTr("Restore from a backup…"), qsTr("Choose…"), () => restoreFile.open(), qsTr("merged, with Undo")),
                    link(qsTr("Backups folder"), qsTr("Open"), () => { if (!backup.openFolder()) said = qsTr("Couldn't open the folder") })
                ]
                marks[0].name = "marks-0"
                out.push(...head(qsTr("Your marks"), marks))
            }
            return out
        }
        // Every add-on: the built-in ones, then the folders in the add-ons folder.
        function addonList() {
            const out = [
                { id: "ai", name: qsTr("AI control"),
                  note: qsTr("an assistant you connect can see your library’s names, play them, add to lists and tags, and change settings"),
                  on: stamp >= 0 && win.flag("addons/ai", false), set: v => prefs.setValue("addons/ai", v) }
            ]
            const folders = typeof addons !== "undefined" && addons.all ? addons.all : []
            return out.concat(folders.map(a => ({ id: "x:" + a.id, folder: a.id, name: a.name, error: a.error,
                note: (a.about !== "" ? a.about + " · " : "") + qsTr("asks %1").arg(a.hosts), on: a.on,
                set: v => addons.setOn(a.id, v), info: a })))
        }
        function menuEntries() {
            const fixed = [[3, qsTr("General")], [0, qsTr("Song")], [1, qsTr("Radio")], [2, qsTr("Book")]]
                .map(t => ({ tab: t[0], id: "", label: t[1] }))
            const on = addonList().filter(a => a.on && !a.error).map(a => ({ tab: 5, id: a.id, label: a.name }))
            if (on.length)
                on[0].head = qsTr("Add-ons")
            const all = { tab: 4, id: "", label: qsTr("All add-ons") }
            if (!on.length)
                all.head = qsTr("Add-ons")
            return fixed.concat(on, [all])
        }
        // Where the menu's mark is: a switched-off add-on's page is under All.
        function at() {
            const i = entries.findIndex(e => e.tab === tab && (tab !== 5 || e.id === addonId))
            return i < 0 ? entries.length - 1 : i
        }
        function goTo(to, id) {
            addonId = id || ""
            tab = to
            inMenu = false
        }
        function step(by) {
            const menu = inMenu
            const e = entries[(at() + by + entries.length) % entries.length]
            goTo(e.tab, e.id)
            inMenu = menu
        }
        function removeAddon(folder) {
            if (sure !== folder) {
                sure = folder
                return
            }
            if (addons.remove(folder))
                goTo(4)
            else
                said = qsTr("Couldn't move it to the Trash")
        }
        function updateAddon(from) {
            addonBox.pending = from
            addonBox.open()
        }
        // Right-click, or M, on an add-on: what can be done with it.
        function askAddon(id, x, y) {
            const a = addonList().find(p => p.id === id)
            if (!a)
                return
            const actions = [{ name: qsTr("Open its settings"), key: "", run: () => goTo(5, id) }]
            if (a.info && a.info.from)
                actions.push({ name: qsTr("Update…"), key: "", run: () => updateAddon(a.info.from) })
            if (!a.error)
                actions.push({ name: a.on ? qsTr("Switch off") : qsTr("Switch on"), key: "", run: () => a.set(!a.on) })
            if (a.folder)
                actions.push({ name: qsTr("Remove…"), key: "", run: () => { goTo(5, id); sure = a.folder } })
            rowMenu.title = a.name
            rowMenu.actions = actions
            rowMenu.x = Math.max(8, Math.min(x, win.width - rowMenu.width - 8))
            rowMenu.askY = y
            rowMenu.open()
        }
        // One add-on's own page.
        function onePage(id) {
            const a = addonList().find(p => p.id === id)
            if (!a)
                return addonRows()
            const out = []
            if (a.error)
                out.push(info(qsTr("Can't be used"), a.error))
            else {
                const on = toggle(qsTr("On"), a.on, a.set, id === "ai" ? a.note : qsTr("adds a button to the bottom row"))
                on.name = "addonOn"
                out.push(on)
            }
            if (id === "ai") {
                const connect = link(qsTr("Connect an assistant"), qsTr("Copy"), () => {
                    copier.text = "songbook mcp"
                    copier.selectAll()
                    copier.copy()
                    said = qsTr("Copied")
                }, qsTr("add “songbook mcp” as an MCP server in the assistant"))
                connect.name = "aiCopy"
                out.push(connect, info(qsTr("It cannot"), qsTr("delete or download")))
            } else {
                const i = a.info
                if (!a.error)
                    out.push(info(qsTr("About"), [i.about, i.version ? qsTr("version %1").arg(i.version) : ""].filter(t => t).join(" · ")),
                             info(qsTr("Websites it asks"), i.hosts))
                if (i.from)
                    out.push(link(qsTr("Added from"), qsTr("Update…"), () => updateAddon(i.from), i.from))
                const gone = link(qsTr("Remove"), sure === a.folder ? qsTr("Remove it?") : qsTr("Remove…"), () => removeAddon(a.folder),
                                  qsTr("its folder goes to the Trash"))
                gone.name = "addonRemove"
                out.push(gone)
            }
            return head(a.name, out)
        }
        function addonRows() {
            const all = addonList()
            const out = all.map(a => {
                const r = a.error ? link(a.name, "", () => goTo(5, a.id), a.error) : toggle(a.name, a.on, a.set, a.note)
                r.addon = a.id
                return r
            })
            if (typeof addons !== "undefined") {
                if (addons.all !== undefined) {
                    const manage = link(qsTr("Add an add-on…"), qsTr("Open"), () => addonBox.open(), qsTr("from a link someone shared, or a folder"))
                    manage.name = "addonManage"
                    out.push(manage)
                }
            }
            return head(qsTr("All add-ons"), out)
        }
        readonly property var rows: tab === 0 ? songRows() : tab === 1 ? radioRows() : tab === 2 ? bookRows() : tab === 3 ? generalRows() : tab === 5 ? onePage(addonId) : addonRows()

        function change(i, by) {
            row = i
            const item = rows[i]
            if (!item)
                return
            if (item.kind === "input")
                lines.itemAt(i).type()
            else
                item.run(by)
        }
        function choose(by) {
            row = Math.max(0, Math.min(rows.length - 1, row + by))
            const line = lines.itemAt(row)
            if (!line)
                return
            if (line.y < page.contentY)
                page.contentY = line.y
            else if (line.y + line.height > page.contentY + page.height)
                page.contentY = line.y + line.height - page.height
        }

        // A backup to restore: merged in, after a copy of the present that
        // Undo restores exactly.
        FileDialog {
            id: restoreFile
            title: qsTr("A backup of your marks")
            currentFolder: typeof backup !== "undefined" ? "file://" + backup.folder : ""
            nameFilters: [qsTr("Songbook backups (*.json)")]
            onAccepted: {
                const result = backup.restore(decodeURIComponent(selectedFile.toString().replace(/^file:\/\//, "")))
                if (result.error) {
                    settings.said = result.error
                    return
                }
                settings.said = qsTr("Merged in: %Ln songs and stations", "", result.songs)
                const before = result.before
                win.say(qsTr("Your marks were merged with the backup"), () => backup.restore(before, true))
            }
        }
        FolderDialog {
            id: rootDialog
            title: qsTr("Your music folder")
            currentFolder: "file://" + library.root
            onAccepted: library.chooseRoot(decodeURIComponent(selectedFolder.toString().replace(/^file:\/\//, "")))
        }
        FileDialog {
            id: stationFile
            title: qsTr("Stations to import")
            nameFilters: [qsTr("Station lists (*.m3u *.m3u8 *.pls *.xspf *.toml)")]
            onAccepted: {
                const added = radio.importStations(selectedFile.toString())
                settings.said = added < 0 ? qsTr("Couldn't read that file") : qsTr("%Ln new stations in Your stations", "", added)
            }
        }

        contentItem: Item {
            id: settingsKeys
            objectName: "radioSettings"
            implicitHeight: Math.min(600, win.height - 80)
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            TextEdit { id: copier; visible: false }
            Keys.onPressed: event => {
                const k = event.key
                const enter = k === Qt.Key_Return || k === Qt.Key_Enter || k === Qt.Key_Space
                if (k === Qt.Key_Tab) settings.step(1)
                else if (k === Qt.Key_Backtab) settings.step(-1)
                else if (settings.narrow && settings.inMenu) {
                    if (k === Qt.Key_Down || k === Qt.Key_J) settings.step(1)
                    else if (k === Qt.Key_Up || k === Qt.Key_K) settings.step(-1)
                    else if (enter || k === Qt.Key_Right) settings.inMenu = false
                    else return
                }
                else if (settings.narrow && (k === Qt.Key_Escape || k === Qt.Key_Backspace || (k === Qt.Key_Left && settings.row < 0)))
                    settings.inMenu = true
                else if (k === Qt.Key_Down || k === Qt.Key_J) settings.choose(1)
                else if (k === Qt.Key_Up || k === Qt.Key_K) settings.choose(-1)
                else if ((k === Qt.Key_M || k === Qt.Key_Menu) && (settings.rows[settings.row] || {}).addon) {
                    const p = lines.itemAt(settings.row).mapToItem(null, 24, 24)
                    settings.askAddon(settings.rows[settings.row].addon, p.x, p.y)
                } else if (k === Qt.Key_Right || k === Qt.Key_Left) {
                    if (settings.row < 0)
                        settings.step(k === Qt.Key_Right ? 1 : -1)
                    else
                        settings.change(settings.row, k === Qt.Key_Right ? 1 : -1)
                } else if (enter && settings.row >= 0)
                    settings.change(settings.row, 1)
                else return
                event.accepted = true
            }
            Column {
                id: heading
                width: parent.width
                spacing: 10
                Text {
                    objectName: "settingsTitle"
                    readonly property bool back: settings.narrow && !settings.inMenu
                    textFormat: Text.PlainText
                    text: (back ? "‹  " : "") + qsTr("Settings")
                    color: pal.ink; font.pixelSize: 14; font.weight: Font.Medium
                    MouseArea { anchors.fill: parent; anchors.margins: -6; enabled: parent.back; cursorShape: Qt.PointingHandCursor; onClicked: settings.inMenu = true }
                }
                Rectangle { width: parent.width; height: 1; color: pal.line }
            }
            Flickable {
                id: side
                objectName: "settingsMenu"
                visible: !settings.narrow || settings.inMenu
                anchors { top: heading.bottom; topMargin: 10; left: parent.left; bottom: parent.bottom }
                width: settings.narrow ? parent.width : 150
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentHeight: sideBody.height
                Column {
                    id: sideBody
                    width: side.width
                    spacing: 2
                    Repeater {
                        model: settings.entries.length
                        delegate: Column {
                            id: entry
                            required property int index
                            readonly property var item: settings.entries[index] || ({ tab: 3, id: "", label: "" })
                            width: sideBody.width
                            Text { textFormat: Text.PlainText; visible: !!entry.item.head; text: entry.item.head || ""; color: pal.dim; font.pixelSize: 11; leftPadding: 8; topPadding: 8; bottomPadding: 2 }
                            Rectangle {
                                objectName: "settingsTab-" + (entry.item.tab === 5 ? entry.item.id : entry.item.tab)
                                width: parent.width
                                height: 30
                                radius: Math.min(5, theme.radius)
                                color: settings.at() === entry.index || over.containsMouse ? pal.bg2 : "transparent"
                                Text {
                                    anchors { left: parent.left; leftMargin: 8; right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter }
                                    textFormat: Text.PlainText; elide: Text.ElideRight; horizontalAlignment: Text.AlignLeft
                                    text: entry.item.label; color: pal.ink; font.pixelSize: 12
                                }
                                Text { visible: settings.narrow; anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                                       textFormat: Text.PlainText; text: "›"; color: pal.dim; font.pixelSize: 15 }
                                MouseArea {
                                    id: over
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    onClicked: mouse => {
                                        if (mouse.button === Qt.RightButton && entry.item.id !== "") {
                                            const p = mapToItem(null, mouse.x, mouse.y)
                                            settings.askAddon(entry.item.id, p.x, p.y)
                                        } else {
                                            settings.goTo(entry.item.tab, entry.item.id)
                                        }
                                        settingsKeys.forceActiveFocus()
                                    }
                                }
                            }
                        }
                    }
                }
            }
            Rectangle { id: divider; visible: !settings.narrow; anchors { top: side.top; bottom: parent.bottom; left: side.right; leftMargin: 8 } width: 1; color: pal.line }
            Flickable {
                id: page
                visible: !settings.narrow || !settings.inMenu
                anchors { top: heading.bottom; topMargin: 10; left: settings.narrow ? parent.left : divider.right; leftMargin: settings.narrow ? 0 : 8
                          right: parent.right; bottom: parent.bottom }
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentHeight: body.height
                ScrollBar.vertical: ScrollBar { policy: page.contentHeight > page.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
                Column {
                    id: body
                    width: page.width - (page.contentHeight > page.height ? 10 : 0)
                    spacing: 2
                    Repeater {
                        id: lines
                        model: settings.rows.length
                        delegate: Column {
                            id: line
                            required property int index
                            readonly property var item: settings.rows[index] || ({ kind: "link", label: "", value: "", note: "" })
                            function type() { field.forceActiveFocus() }
                            width: body.width
                            Text { textFormat: Text.PlainText; visible: !!line.item.head; text: line.item.head || ""; color: pal.dim; font.pixelSize: 11; topPadding: 8; bottomPadding: 2 }
                            Rectangle {
                                objectName: line.item.name && line.item.kind !== "stepper" && line.item.kind !== "input" ? line.item.name : ""
                                width: parent.width
                                height: Math.max(32, words.height + 8, control.height + 8)
                                radius: Math.min(5, theme.radius)
                                color: settings.row === line.index || area.containsMouse ? pal.bg2 : "transparent"
                                MouseArea {
                                    id: area
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    onClicked: mouse => {
                                        if (mouse.button === Qt.RightButton) {
                                            const p = mapToItem(null, mouse.x, mouse.y)
                                            if (line.item.addon)
                                                settings.askAddon(line.item.addon, p.x, p.y)
                                        } else if (line.item.kind !== "chips" && line.item.kind !== "stepper") {
                                            settings.change(line.index, 1)
                                        }
                                    }
                                }
                                Column {
                                    id: words
                                    anchors { left: parent.left; leftMargin: 8; right: control.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                                    Text { textFormat: Text.PlainText; width: parent.width; wrapMode: Text.Wrap; text: line.item.label; color: pal.ink; font.pixelSize: 12 }
                                    Text { width: parent.width; visible: text !== ""; textFormat: Text.PlainText
                                           // a path is cut in the middle; words go on to the next line
                                           readonly property bool path: text.startsWith("/")
                                           elide: path ? Text.ElideMiddle : Text.ElideNone
                                           wrapMode: path ? Text.NoWrap : Text.Wrap
                                           text: line.item.note || ""; color: pal.dim; font.pixelSize: 11 }
                                }
                                Item {
                                    id: control
                                    anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                                    readonly property var shown: ({ "switch": knob, chips: picks, stepper: steps, link: action, input: field })[line.item.kind]
                                    width: shown ? shown.width : 0
                                    height: shown ? shown.height : 0
                                    Ui.Switch {
                                        id: knob
                                        visible: line.item.kind === "switch"
                                        width: visible ? 34 : 0
                                        height: visible ? 20 : 0
                                        pal: win.colours
                                        on: !!line.item.on
                                    }
                                    Row {
                                        id: picks
                                        visible: line.item.kind === "chips"
                                        spacing: 4
                                        Repeater {
                                            model: line.item.kind === "chips" ? line.item.names : []
                                            delegate: Ui.Button {
                                                required property string modelData
                                                required property int index
                                                height: 28
                                                corner: Math.min(5, theme.radius)
                                                pal: win.colours
                                                text: modelData
                                                chosen: line.item.chosen === index
                                                onClicked: { settings.row = line.index; line.item.pick(index) }
                                            }
                                        }
                                    }
                                    Ui.Stepper {
                                        id: steps
                                        visible: line.item.kind === "stepper"
                                        pal: win.colours
                                        corner: Math.min(5, theme.radius)
                                        value: line.item.kind === "stepper" ? line.item.value : ""
                                        editable: !!line.item.type
                                        inputName: line.item.kind === "stepper" ? line.item.name || "" : ""
                                        onLess: line.item.less()
                                        onMore: line.item.more()
                                        onTyped: text => line.item.type(text)
                                        onDone: settingsKeys.forceActiveFocus()
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        id: action
                                        visible: line.item.kind === "link" && text !== ""
                                        text: line.item.kind === "link" ? line.item.value : ""
                                        color: pal.accent
                                        font.pixelSize: 12
                                    }
                                    TextInput {
                                        id: field
                                        objectName: line.item.kind === "input" ? line.item.name : ""
                                        visible: line.item.kind === "input"
                                        width: visible ? body.width * 0.55 : 0
                                        horizontalAlignment: TextInput.AlignRight
                                        text: line.item.kind === "input" ? line.item.value : ""
                                        color: pal.accent
                                        font.pixelSize: 12
                                        clip: true
                                        selectByMouse: true
                                        onAccepted: settingsKeys.forceActiveFocus()
                                        onActiveFocusChanged: if (!activeFocus && line.item.kind === "input" && text !== line.item.value) line.item.commit(text)
                                        Keys.onEscapePressed: { text = line.item.value; settingsKeys.forceActiveFocus() }
                                        Text {
                                            textFormat: Text.PlainText
                                            anchors.right: parent.right
                                            visible: field.text === "" && !field.activeFocus
                                            text: line.item.placeholder || ""
                                            color: pal.dim
                                            font.pixelSize: 12
                                        }
                                    }
                                }
                            }
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        visible: settings.said !== ""
                        width: parent.width
                        wrapMode: Text.Wrap
                        leftPadding: 8
                        text: settings.said
                        color: pal.soft
                        font.pixelSize: 11
                    }
                    Text { textFormat: Text.PlainText; width: parent.width; wrapMode: Text.Wrap; topPadding: 8; color: pal.dim; font.pixelSize: 11
                           text: settings.narrow ? qsTr("↑ ↓ choose, ← → change · Tab next group · Esc back") : qsTr("↑ ↓ choose, ← → change · Tab next group · Esc closes") }
                }
            }
        }
    }

    // The first look round: shown once on a new computer, and from Settings.
    Ui.Tour {
        id: tour
        parent: Overlay.overlay
        pal: win.colours
        corner: Math.min(8, theme.radius)
        accent: theme.accent
        programs: opened && typeof comfort !== "undefined" ? comfort.programs() : []
        steps: [
            { items: [track, controls], title: qsTr("What is playing"),
              text: qsTr("Space pauses. Under it: sleep timer, shuffle, repeat, previous, next, like and Settings.") },
            { items: [searchWrap, places], title: qsTr("One box"),
              text: qsTr("Press / to search. Paste a YouTube, SoundCloud or playlist link here to add it.") },
            { items: [win.gridded ? grid : list], title: qsTr("Your music"),
              text: qsTr("Your music folder shows here; change it in Settings (Ctrl+,). Enter plays, and a right-click shows everything for a row.") },
            { items: [tabs], title: qsTr("Song, Radio and Book"),
              text: qsTr("They are along the bottom; Tab goes round them.") },
            { items: [], title: qsTr("When you want more"),
              text: qsTr("The Guide is in Settings › General. Ctrl+K does anything by name, and ? shows every key.") }
        ]
        onGuideWanted: guidePage.open()
        onClosed: { if (typeof comfort !== "undefined") comfort.tourSeen(); win.keysToList() }
    }
    Ui.GuidePage {
        id: guidePage
        pal: win.colours
        corner: Math.min(8, theme.radius)
        accent: theme.accent
        glyphs: win.glyphs
        width: Math.min(500, win.width - 40)
        height: Math.min(720, win.height - 60)
        padding: 24
        // An add-on's topic is there when the add-on is on; AI control always,
        // so it is known of.
        topics: typeof guideTopics === "undefined" ? []
                : guideTopics.filter(t => t.addon === "" || t.addon === "ai" || win.shown[t.addon])
        onClosed: list.forceActiveFocus()
    }
    Component.onCompleted: {
        if (view === "radio") radio.wake()
        keepToShown()
        if (typeof comfort !== "undefined" && comfort.firstRun)
            Qt.callLater(tour.open)
    }

    // The tag box: type a new tag, or pick one with the arrows; Enter puts it
    // on the songs, or takes it off when they all carry it.
    Ui.Panel {
        id: tagBox
        pal: win.colours
        corner: Math.min(8, theme.radius)
        objectName: "tagBox"
        property var paths: []
        property var known: []       // every tag, with whether the songs carry it
        property var options: []     // what the box shows for what's typed
        property int pick: 0
        width: Math.min(420, win.width - 80)
        onOpened: {
            tagField.text = ""
            known = tags.tagsFor(paths)
            filter()
            tagField.forceActiveFocus()
        }
        function filter() {
            const typed = tagField.text.trim()
            const t = typed.toLowerCase()
            const shown = known.filter(o => t === "" || o.name.toLowerCase().indexOf(t) >= 0)
            // The song's own genre, ready to be put on it as a tag.
            const genre = paths.length === 1 ? search.genreFor(paths[0]) : ""
            const offer = genre !== "" && t === "" && !known.some(o => o.all && o.name.toLowerCase() === genre.toLowerCase())
            if (typed !== "" && !known.some(o => o.name.toLowerCase() === t))
                shown.unshift({ name: typed, create: true })
            const i = shown.findIndex(o => o.name.toLowerCase() === genre.toLowerCase())
            if (offer && i >= 0)
                shown.splice(i, 1)
            if (offer)
                shown.unshift({ name: genre, genre: true })
            options = shown
            pick = 0
        }
        function apply() {
            const o = options[pick]
            if (!o)
                return
            const keep = pick
            tags.toggle(paths, o.name)
            known = tags.tagsFor(paths)
            tagField.text = ""
            filter()
            pick = Math.min(keep, options.length - 1)
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                textFormat: Text.PlainText
                font.pixelSize: 15
                text: qsTr("Tag %Ln songs", "", tagBox.paths.length)
            }
            Ui.Field {
                id: tagFrame
                Layout.fillWidth: true
                Layout.preferredHeight: 40
                pal: win.colours
                corner: Math.min(6, theme.radius)
                selectedInk: theme.accentForeground
                inputName: "tagField"
                placeholder: qsTr("A new tag, or pick one below")
                onKeyed: event => {
                if (event.key === Qt.Key_Down) {
                    tagBox.pick = Math.min(tagBox.pick + 1, tagBox.options.length - 1)
                    event.accepted = true
                } else if (event.key === Qt.Key_Up) {
                    tagBox.pick = Math.max(tagBox.pick - 1, 0)
                    event.accepted = true
                } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                    tagBox.apply()
                    event.accepted = true
                } else if (event.key === Qt.Key_Escape) {
                    tagBox.close()
                    event.accepted = true
                }
                }
                Connections { target: tagField; function onTextChanged() { tagBox.filter() } }
            }
            Repeater {
                model: tagBox.options.slice(0, 8)
                delegate: Rectangle {
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    Layout.preferredHeight: 32
                    radius: Math.min(4, theme.radius)
                    color: index === tagBox.pick ? win.line : "transparent"
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 10
                        Label {
                            textFormat: Text.PlainText
                            Layout.preferredWidth: 14
                            color: theme.accent
                            text: modelData.create || modelData.genre ? "+" : modelData.all ? "✓" : modelData.some ? "–" : ""
                        }
                        Label {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            horizontalAlignment: Text.AlignLeft
                            text: modelData.create ? qsTr("New tag “%1”").arg(modelData.name)
                                  : modelData.genre ? qsTr("#%1  —  the song’s genre").arg(modelData.name) : "#" + modelData.name
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: { tagBox.pick = parent.index; tagBox.apply() }
                    }
                }
            }
            Label {
                textFormat: Text.PlainText
                color: win.dim
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Enter puts it on or takes it off. Esc closes.")
            }
        }
    }

    // A book opens over everything; Esc in it comes back here.
    Ui.Panel {
        id: bookDetails
        pal: win.colours
        corner: Math.min(8, theme.radius)
        objectName: "bookDetails"
        width: Math.min(420, win.width - 24)
        property var info: ({})
        Column {
            width: parent.width
            spacing: 8
            Text { width: parent.width; wrapMode: Text.Wrap; textFormat: Text.PlainText; text: bookDetails.info.name || ""; color: pal.ink; font.pixelSize: 16 }
            Repeater {
                model: [ bookDetails.info.author || "",
                         (bookDetails.info.files || 0) > 0 ? qsTr("%Ln chapters", "", bookDetails.info.files) : "",
                         (bookDetails.info.progress || 0) > 0 ? qsTr("%1% read").arg(Math.round(bookDetails.info.progress * 100)) : qsTr("Not started"),
                         qsTr("%1 MB").arg(((bookDetails.info.size || 0) / 1048576).toFixed(1)),
                         bookDetails.info.path || "" ].filter(t => t !== "")
                delegate: Text {
                    required property string modelData
                    width: parent.width
                    wrapMode: Text.WrapAnywhere
                    textFormat: Text.PlainText
                    text: modelData
                    color: pal.soft
                    font.pixelSize: 12
                }
            }
        }
    }
    // An add-on someone shared: from its link or folder, looked at, then added.
    Ui.Panel {
        id: addonBox
        pal: win.colours
        corner: Math.min(8, theme.radius)
        objectName: "addonBox"
        width: Math.min(440, win.width - 40)
        property string pending: ""    // where an update is to be read from
        readonly property var offer: typeof addons !== "undefined" && addons.offer ? addons.offer : ({})
        onOpened: { addonField.input.text = pending; addons.look(pending); pending = ""; addonField.input.forceActiveFocus() }
        onClosed: settings.opened ? settingsKeys.forceActiveFocus() : list.forceActiveFocus()
        Column {
            width: parent.width
            spacing: 10
            Text { textFormat: Text.PlainText; text: qsTr("Add an add-on"); color: pal.ink; font.pixelSize: 14 }
            Ui.Field {
                id: addonField
                inputName: "addonLink"
                pal: win.colours
                corner: Math.min(6, theme.radius)
                width: parent.width
                placeholder: qsTr("Its folder, or an https link to it")
                onAccepted: addons.look(input.text)
            }
            Text {
                visible: text !== ""
                width: parent.width
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: addonBox.offer.error || (addonBox.offer.name ? [addonBox.offer.name, addonBox.offer.version, addonBox.offer.author].filter(t => t).join(" · ") : "")
                color: pal.ink
                font.pixelSize: 13
            }
            Text {
                visible: !!addonBox.offer.about
                width: parent.width
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: addonBox.offer.about || ""
                color: pal.soft
                font.pixelSize: 12
            }
            Text {
                visible: !!addonBox.offer.name
                width: parent.width
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: qsTr("It can ask these websites: %1. It cannot read your files or run programs.").arg(addonBox.offer.hosts || "")
                      + " " + (!addonBox.offer.update ? qsTr("It is added switched off.")
                               : addonBox.offer.fresh ? qsTr("The update asks %1 too, so it is switched off.").arg(addonBox.offer.fresh) : "")
                color: pal.dim
                font.pixelSize: 12
            }
            Row {
                anchors.right: parent.right
                spacing: 8
                Ui.Button { pal: win.colours; corner: Math.min(6, theme.radius); text: qsTr("Close"); onClicked: addonBox.close() }
                Ui.Button { objectName: "addonLook"; pal: win.colours; corner: Math.min(6, theme.radius); text: qsTr("Look"); onClicked: addons.look(addonField.input.text) }
                Ui.Button { objectName: "addonAdd"; visible: !!addonBox.offer.name; chosen: true; pal: win.colours; corner: Math.min(6, theme.radius)
                            text: addonBox.offer.update ? qsTr("Update") : qsTr("Add")
                            onClicked: if (addons.add()) addonField.input.text = "" }
            }
        }
    }
    // A list's name (new, renamed, Up next saved), or which list takes songs.
    Ui.Panel {
        id: listBox
        pal: win.colours
        corner: Math.min(8, theme.radius)
        objectName: "listBox"
        width: Math.min(420, win.width - 40)
        property string mode: "new"      // new, rename, save, add
        property var paths: []
        property var target: null        // the list or collection renamed, or the book
        property var shelves: []         // every collection, and whether the book is in it
        function shelve(name, there) {
            if (there) {
                books.takeFromCollection(target.contentId, name)
                win.say(qsTr("Taken out of “%1”").arg(name))
            } else if (books.addToCollection(target.contentId, name))
                win.say(qsTr("Added to “%1”").arg(name))
            else
                win.say(qsTr("Collections aren't being saved"))
            close()
        }
        function ask(how, songs, entry) {
            mode = how
            paths = songs || []
            target = entry || null
            listName.text = how === "file" ? library.fileTitle(entry.path) : how === "rename" || how === "reshelve" || how === "retag" || how === "folder" ? entry.name : ""
            shelves = how === "shelve" ? books.collectionsOf(entry.contentId) : []
            open()
        }
        onOpened: { listName.forceActiveFocus(); listName.selectAll() }
        function put(id, name) {
            const added = lists.add(id, paths)
            win.say(qsTr("Added %Ln songs to “%1”", "", added).arg(name))
            close()
        }
        function apply() {
            const name = listName.text.trim()
            if (name === "")
                return
            if (mode === "shelve")
                return shelve(name, false)
            if (mode === "reshelve") {
                if (books.renameCollection(target.name, name))
                    close()
                else
                    win.say(qsTr("There is a collection of that name"))
                return
            }
            if (mode === "retag") {
                if (tags.rename(target.name, name))
                    close()
                return
            }
            if (mode === "folder" || mode === "file") {
                const why = mode === "folder" ? library.renameFolder(target.path, name) : library.renameFile(target.path, name)
                if (why === "")
                    close()
                else
                    win.say(why)
                return
            }
            if (mode === "saveto") {
                if (downloads.download(target.path, name)) {
                    win.say(qsTr("Saving into “%1”").arg(name))
                    close()
                }
                return
            }
            if (mode === "rename") {
                if (lists.rename(target.id, name))
                    close()
                else
                    win.say(qsTr("There is a list of that name"))
                return
            }
            const id = lists.create(name)
            if (id === "")
                win.say(qsTr("Lists aren't being saved"))
            else if (mode === "new")
                close()
            else
                put(id, name)
        }
        Column {
            width: parent.width
            spacing: 8
            Text {
                textFormat: Text.PlainText
                text: listBox.mode === "rename" ? qsTr("Rename the list") : listBox.mode === "add" ? qsTr("Add to a list")
                      : listBox.mode === "save" ? qsTr("Save Up next as a list")
                      : listBox.mode === "shelve" ? qsTr("Add to a collection")
                      : listBox.mode === "reshelve" ? qsTr("Rename the collection")
                      : listBox.mode === "retag" ? qsTr("Rename the tag")
                      : listBox.mode === "folder" ? qsTr("Rename the folder")
                      : listBox.mode === "file" ? qsTr("Rename the file")
                      : listBox.mode === "saveto" ? qsTr("Save into a folder") : qsTr("New list")
                color: pal.ink
                font.pixelSize: 15
            }
            Ui.Field {
                id: listNameFrame
                width: parent.width
                pal: win.colours
                corner: Math.min(6, theme.radius)
                selectedInk: theme.accentForeground
                inputName: "listName"
                placeholder: qsTr("A name, then Enter")
                onAccepted: listBox.apply()
            }
            ListView {
                visible: (listBox.mode === "add" || listBox.mode === "shelve") && count > 0
                width: parent.width
                height: visible ? Math.min(contentHeight, 260) : 0
                clip: true
                model: listBox.mode === "shelve" ? listBox.shelves : lists.entries
                delegate: Rectangle {
                    required property var modelData
                    objectName: "listChoice"
                    width: ListView.view.width
                    height: 30
                    radius: 4
                    color: choiceArea.containsMouse ? pal.bg2 : "transparent"
                    Text { anchors { left: parent.left; right: parent.right; leftMargin: 8; rightMargin: 8; verticalCenter: parent.verticalCenter }
                           elide: Text.ElideRight; textFormat: Text.PlainText; text: (modelData.in ? "✓  " : "") + modelData.name; color: pal.ink; font.pixelSize: 13 }
                    MouseArea { id: choiceArea; anchors.fill: parent; hoverEnabled: true
                                onClicked: listBox.mode === "shelve" ? listBox.shelve(modelData.name, modelData.in) : listBox.put(modelData.id, modelData.name) }
                }
            }
        }
    }
    // Another match for a row of an import, when the one found is wrong.
    Ui.Panel {
        id: matchBox
        pal: win.colours
        corner: Math.min(8, theme.radius)
        objectName: "matchBox"
        width: Math.min(440, win.width - 32)
        padding: 16
        property int row: -1
        property var results: null
        function ask(i) { row = i; results = null; open(); imports.findOthers(i) }
        Connections {
            target: imports
            function onOthers(row, results) { if (row === matchBox.row) matchBox.results = results }
        }
        onClosed: list.forceActiveFocus()
        contentItem: Column {
            spacing: 4
            Text { textFormat: Text.PlainText; text: qsTr("Pick another match"); color: pal.ink; font.pixelSize: 14; font.weight: Font.Medium; bottomPadding: 4 }
            Text {
                textFormat: Text.PlainText
                visible: !matchBox.results || matchBox.results.length === 0
                text: matchBox.results ? qsTr("Nothing found") : qsTr("Searching…")
                color: pal.dim
                font.pixelSize: 12
            }
            Repeater {
                model: matchBox.results || []
                delegate: Rectangle {
                    required property var modelData
                    width: matchBox.availableWidth
                    height: 40
                    radius: Math.min(5, theme.radius)
                    color: pickArea.containsMouse ? pal.bg2 : "transparent"
                    Column {
                        anchors { left: parent.left; right: parent.right; margins: 8; verticalCenter: parent.verticalCenter }
                        Text { width: parent.width; elide: Text.ElideRight; textFormat: Text.PlainText; text: modelData.title; color: pal.ink; font.pixelSize: 12 }
                        Text { width: parent.width; elide: Text.ElideRight; textFormat: Text.PlainText; color: pal.dim; font.pixelSize: 11
                               text: modelData.artist + " · " + Math.floor(modelData.duration / 60) + ":" + String(Math.floor(modelData.duration % 60)).padStart(2, "0") }
                    }
                    MouseArea { id: pickArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                onClicked: { imports.pick(matchBox.row, modelData); matchBox.close() } }
                }
            }
        }
    }
    // A folder book's chapters, those heard marked, its bookmarks first.
    Ui.Panel {
        id: folderChapters
        pal: win.colours
        corner: Math.min(8, theme.radius)
        objectName: "folderChapters"
        width: Math.min(420, win.width - 24)
        height: Math.min(560, win.height - 80)
        padding: 12
        property var rows: []
        onAboutToShow: {
            if (!win.folderBook)
                return
            const id = win.deckBook.contentId
            const chapters = books.chaptersOf(id)
            rows = books.marksOf(id).map(m => ({ name: m.name + "  ·  " + win.clock(m.position), path: m.path, position: m.position, mark: true }))
                       .concat(chapters)
        }
        ListView {
            id: folderList
            anchors.fill: parent
            clip: true
            model: folderChapters.rows
            delegate: Rectangle {
                required property var modelData
                width: folderList.width
                height: 32
                radius: 4
                color: chapterArea.containsMouse ? pal.bg2 : "transparent"
                Text {
                    anchors { left: parent.left; right: parent.right; leftMargin: 8; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    text: (modelData.mark ? String.fromCharCode(0xf097) + "  " : modelData.heard ? "✓  " : "     ") + modelData.name
                    color: modelData.path === player.path ? pal.accent : pal.ink
                    font.family: win.glyphs
                    font.pixelSize: 12
                }
                MouseArea {
                    id: chapterArea
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: {
                        const book = win.deckBook
                        win.playFolderBook(book, books.filesOf(book.contentId).indexOf(modelData.path))
                        if (modelData.mark)
                            player.seek(modelData.position)
                        folderChapters.close()
                    }
                }
            }
        }
    }
    Loader {
        id: readerLoader
        anchors.fill: parent
        z: 10
        active: books.openId !== ""
        visible: !win.quietBook
        source: "qrc:/Reader.qml"
        onActiveChanged: if (!active) list.forceActiveFocus()
        onLoaded: {
            const then = win.afterOpen
            win.afterOpen = null
            if (then)
                Qt.callLater(() => then(item))
        }
    }

    DropArea {
        anchors.fill: parent
        onDropped: drop => {
            if (drop.hasUrls)
                for (const url of drop.urls)
                    imports.importAny(url.toString())
        }
    }

    // Adding a station of the user's own: its address, then a name for it.
    Ui.Panel {
        id: stationBox
        pal: win.colours
        corner: Math.min(8, theme.radius)
        objectName: "stationBox"
        width: Math.min(520, win.width - 80)
        onOpened: { stationUrlField.input.text = ""; stationNameField.input.text = ""; stationUrlField.input.forceActiveFocus() }
        onClosed: list.forceActiveFocus()
        function add() {
            if (radio.addStation(stationUrlField.input.text, stationNameField.input.text)) {
                win.say(qsTr("Added to your stations"))
                stationBox.close()
                win.selectPath(radio.stationKey(stationUrlField.input.text))
            } else {
                win.say(radio.error)
            }
        }
        component Field: Ui.Field {
            pal: win.colours
            corner: Math.min(6, theme.radius)
            selectedInk: theme.accentForeground
            implicitWidth: 480
        }
        Column {
            width: parent.width
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Text { textFormat: Text.PlainText; text: qsTr("Add a station"); color: pal.ink; font.pixelSize: 14; font.weight: Font.Medium }
            Field {
                id: stationUrlField
                width: parent.width
                placeholder: qsTr("Its address: a stream, or an .m3u or .pls link")
            }
            Field {
                id: stationNameField
                width: parent.width
                placeholder: qsTr("A name for it (optional)")
            }
            Text {
                textFormat: Text.PlainText
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("Enter adds it to %1, which you can also edit by hand (E).").arg(radio.stationsFile)
                color: pal.dim
                font.pixelSize: 11
            }
        }
        Connections {
            target: stationUrlField.input
            function onAccepted() { stationNameField.input.forceActiveFocus() }
        }
        Connections {
            target: stationNameField.input
            function onAccepted() { stationBox.add() }
        }
    }

    // The import box: paste lines of songs, a playlist link or a file's path.
    Ui.Panel {
        id: importBox
        pal: win.colours
        corner: Math.min(8, theme.radius)
        objectName: "importBox"
        width: Math.min(560, win.width - 24)
        onOpened: { importText.text = ""; importText.forceActiveFocus() }

        ColumnLayout {
            anchors.fill: parent
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label { textFormat: Text.PlainText; font.pixelSize: 15; text: qsTr("Import a playlist") }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 160
                radius: Math.min(6, theme.radius)
                color: "transparent"
                border.color: importText.activeFocus ? pal.accent : pal.line
                Label {
                    textFormat: Text.PlainText
                    anchors.fill: parent
                    anchors.margins: 10
                    visible: importText.text === ""
                    wrapMode: Text.Wrap
                    color: pal.dim
                    text: qsTr("Paste songs, one per line (Artist - Title), a playlist link (YouTube, SoundCloud, Spotify, Apple Music, Deezer, Bandcamp, ListenBrainz), or a playlist file's path (CSV, M3U, PLS, XSPF, text).")
                }
                Flickable {
                    anchors.fill: parent
                    anchors.margins: 10
                    clip: true
                    contentHeight: importText.contentHeight
                    TextEdit {
                        id: importText
                        objectName: "importText"
                        width: parent.width
                        wrapMode: TextEdit.Wrap
                        color: theme.foreground
                        selectionColor: theme.accent
                        selectedTextColor: theme.accentForeground
                        font.pixelSize: 14
                        Keys.onPressed: event => {
                            if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                    && (event.modifiers & Qt.ControlModifier || !importText.text.includes("\n"))) {
                                imports.importAny(importText.text)
                                event.accepted = true
                            } else if (event.key === Qt.Key_Escape) {
                                importBox.close()
                                event.accepted = true
                            }
                        }
                    }
                }
            }
            Text {
                textFormat: Text.PlainText
                objectName: "chooseFile"
                text: qsTr("Choose a file…")
                color: fileArea.containsMouse ? pal.ink : pal.accent
                font.pixelSize: 13
                MouseArea { id: fileArea; anchors.fill: parent; anchors.margins: -5; hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor; onClicked: playlistFile.open() }
                FileDialog {
                    id: playlistFile
                    title: qsTr("A playlist file")
                    nameFilters: [qsTr("Playlists (*.csv *.m3u *.m3u8 *.pls *.xspf *.txt *.json)"), qsTr("All files (*)")]
                    onAccepted: {
                        importBox.close()
                        imports.importFile(decodeURIComponent(selectedFile.toString().replace(/^file:\/\//, "")))
                    }
                }
            }
            Label {
                textFormat: Text.PlainText
                visible: imports.inDownloads > 0
                text: qsTr("Bring in %Ln files from Downloads", "", imports.inDownloads)
                color: theme.accent
                font.pixelSize: 13
                MouseArea {
                    objectName: "takeDownloads"
                    anchors.fill: parent
                    anchors.margins: -6
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        const n = imports.takeDownloads()
                        importBox.close()
                        win.say(qsTr("%Ln songs copied into your library", "", n))
                    }
                }
            }
            Label {
                textFormat: Text.PlainText
                color: win.dim
                text: imports.reading ? qsTr("Reading the link…") : qsTr("Enter imports one line; Ctrl+Enter imports several. Esc closes.")
                Layout.fillWidth: true
                Layout.preferredWidth: 100    // wraps in a narrow card instead of widening it
                wrapMode: Text.Wrap
            }
        }
    }

    // Do anything by name: Ctrl+K, a few letters, Enter. Each says its key.
    function commandList() {
        const out = []
        const add = (name, key, run) => out.push({ name: name, key: key, run: run })
        add(qsTr("Play or pause"), "Space", win.playPause)
        add(qsTr("Next"), "N", () => win.deckStep(1))
        add(qsTr("Previous"), "P", () => win.deckStep(-1))
        add(qsTr("Shuffle on or off"), "S", () => { player.toggleShuffle(); win.say(player.shuffle ? qsTr("Shuffle on") : qsTr("Shuffle off")) })
        add(qsTr("Repeat"), "R", () => player.cycleRepeat())
        add(qsTr("Like the song playing"), "", () => { if (win.mine) win.likePlaying() })
        add(qsTr("Show the song playing"), "", win.showPlaying)
        const chosen = win.rows[list.currentIndex]
        if (tags.available && chosen && chosen.kind === "song" && chosen.path && !/^(radio|web|ext):/.test(chosen.path))
            add(qsTr("Tag the chosen song…"), "T", win.tagCurrent)
        add(qsTr("Tag the song playing…"), "", win.tagPlaying)
        add(qsTr("Lyrics"), "W", () => lyricsPanel.open())
        if (chosen && chosen.kind === "song" && chosen.path && !/^(radio|ext):/.test(chosen.path)) {
            add(qsTr("Add the chosen song to a list…"), "V", win.addToList)
            add(qsTr("Add the chosen song to Up next"), "A", () => win.addToUpNext(false))
        }
        if (chosen && (chosen.kind === "episode" || (chosen.kind === "song" && win.isOnlineSong(chosen.path))))
            add(qsTr("Save the chosen one for offline"), "D", win.downloadCurrent)
        if (player.active && player.kind === "song") {
            add(qsTr("Add the song playing to a list…"), "", () => { online.remember(player.path); listBox.ask("add", [player.path]) })
            if (win.isOnlineSong(player.path))
                add(qsTr("Save the song playing for offline"), "", () => win.downloadSong(player.path, player.title))
        }
        add(qsTr("Forward %1 seconds").arg(win.jumpOf(1)), "", () => win.jumpBy(1))
        add(qsTr("Back %1 seconds").arg(win.jumpOf(-1)), "", () => win.jumpBy(-1))
        const aloud = typeof readAloud !== "undefined" && readAloud.reading
        if (aloud)
            add(qsTr("Change the speed"), "", () => {
                readAloud.speed = [1, 1.25, 1.5, 1.75, 2].find(r => r > readAloud.speed + 0.01) || 1
                win.say(qsTr("Speed %1×").arg(readAloud.speed))
            })
        for (const m of [15, 30, 60])
            add(qsTr("Sleep in %1 minutes").arg(m), "", () => { sleep.set(String(m)); win.say(win.sleepText()) })
        add(qsTr("Sleep at the end of this one"), "", () => { sleep.set("end"); win.say(win.sleepText()) })
        add(qsTr("Sleep timer off"), "", () => { sleep.set("off"); win.say(win.sleepText()) })
        if (win.shown.song) {
            add(qsTr("Your music"), "1", () => win.show("library"))
            add(qsTr("Liked"), "2", () => win.show("liked"))
            add(qsTr("Up next"), "3", () => win.show("queue"))
            add(qsTr("Show your tags"), "4", () => { tags.closeTag(); win.show("tags") })
            for (const tag of tags.entries)    // each found by its name, or by "tag"
                out.push({ name: "#" + tag.name, also: "tag", key: "", run: () => { win.show("tags"); tags.openTag(tag.name); list.currentIndex = 0 } })
            add(qsTr("Your lists"), "", () => win.show("lists"))
            add(qsTr("Imported playlists"), "7", () => win.show("imports"))
            add(qsTr("Import a playlist"), "I", () => importBox.open())
            add(qsTr("Most played"), "", () => win.openLink("most"))
            add(qsTr("Not heard lately"), "", () => win.openLink("lately"))
            add(qsTr("Rediscover"), "", () => win.openLink("rediscover"))
            add(qsTr("Kept from the radio"), "", () => win.show("kept"))
            add(qsTr("Your YouTube mixes"), "", () => win.show("mixes"))
        }
        if (win.shown.radio) {
            add(qsTr("Radio"), "9", () => win.show("radio"))
            add(qsTr("Add a station…"), "", () => stationBox.open())
        }
        if (win.shown.book)
            add(qsTr("Books"), "8", () => win.show("books"))
        for (const p of win.pages)
            add(p.name, "", () => win.show("page:" + p.id))
        add(qsTr("Settings"), "Ctrl+,", () => settings.open())
        add(qsTr("Guide"), "", () => guidePage.open())
        add(qsTr("All keys"), "?", () => help.open())
        add(qsTr("Quit (the music stops)"), "Q", () => Qt.quit())
        const own = (name, also, run) => out.push({ name: name, also: also, key: "", named: true, run: run })
        if (win.shown.radio) {
            const seen = {}
            for (const s of radio.saved.concat(radio.home)) {
                if (!/^(radio|web):/.test(s.path || "") || seen[s.path])
                    continue
                seen[s.path] = true
                own(qsTr("Play %1").arg(s.name), qsTr("station"), () => {
                    const titles = {}
                    titles[s.path] = s.name
                    player.setTitles(titles)
                    win.show("radio")
                    player.playQueue([s.path])
                })
            }
        }
        if (win.shown.book)
            for (const b of books.all.filter(b => b.path !== ""))
                own(b.folderBook ? qsTr("Play %1").arg(b.name) : qsTr("Open %1").arg(b.name), qsTr("book"), () => {
                    win.show("books")
                    if (b.folderBook)
                        win.playFolderBook(b)
                    else if (!books.openBook(b.contentId))
                        win.say(books.error)
                })
        if (win.shown.song)
            for (const l of lists.entries)
                own(qsTr("Open %1").arg(l.name), qsTr("list"), () => { win.show("lists"); lists.openList(l.id); list.currentIndex = 0 })
        return out
    }
    Shortcut { sequence: "Ctrl+K"; enabled: !win.reading; onActivated: commands.opened ? commands.close() : commands.open() }
    Ui.Panel {
        id: commands
        pal: win.colours
        corner: Math.min(8, theme.radius)
        objectName: "commands"
        width: Math.min(420, win.width - 24)
        height: Math.min(440, win.height - 80)
        padding: 12
        property var all: []
        // Every word typed is somewhere in the name; anything typed can also
        // be looked for among the songs.
        readonly property var found: {
            const typed = commandField.text.trim()
            const words = typed.toLowerCase().split(/\s+/).filter(w => w !== "")
            const out = all.filter(c => (!c.named || words.length > 0) && words.every(w => (c.name + " " + (c.also || "")).toLowerCase().indexOf(w) >= 0))
            if (typed !== "" && win.shown.song)
                out.push({ name: qsTr("Search for “%1”").arg(typed), key: "/", run: () => {
                    win.show("library")
                    searchField.text = typed
                } })
            return out
        }
        onAboutToShow: { all = win.commandList(); commandField.text = ""; commandRows.currentIndex = 0 }
        onOpened: commandField.forceActiveFocus()
        onClosed: win.keysToList()
        function run(i) {
            const c = found[i]
            if (!c)
                return
            close()
            Qt.callLater(c.run)
        }
        contentItem: Item {
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Ui.Field {
                id: commandBox
                anchors { left: parent.left; right: parent.right; top: parent.top }
                pal: win.colours
                corner: Math.min(6, theme.radius)
                selectedInk: theme.accentForeground
                inputName: "commandField"
                placeholder: qsTr("Type what you want to do")
                onKeyed: event => {
                if (event.key === Qt.Key_Down)
                    commandRows.currentIndex = Math.min(commandRows.count - 1, commandRows.currentIndex + 1)
                else if (event.key === Qt.Key_Up)
                    commandRows.currentIndex = Math.max(0, commandRows.currentIndex - 1)
                else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                    commands.run(commandRows.currentIndex)
                else
                    return
                event.accepted = true
                }
                Connections { target: commandField; function onTextChanged() { commandRows.currentIndex = 0 } }
            }
            ListView {
                id: commandRows
                objectName: "commandRows"
                anchors { left: parent.left; right: parent.right; top: commandBox.bottom; topMargin: 8; bottom: parent.bottom }
                clip: true
                ScrollBar.vertical: ScrollBar {}
                boundsBehavior: Flickable.StopAtBounds
                highlightMoveDuration: 0
                model: commands.found
                delegate: Rectangle {
                    required property var modelData
                    required property int index
                    width: commandRows.width
                    height: 30
                    radius: Math.min(6, theme.radius)
                    color: commandRows.currentIndex === index ? pal.bg2 : "transparent"
                    Text { textFormat: Text.PlainText; anchors { left: parent.left; right: keyText.left; leftMargin: 10; rightMargin: 8; verticalCenter: parent.verticalCenter }
                           text: modelData.name; elide: Text.ElideRight; color: pal.ink; font.pixelSize: 13 }
                    Text { textFormat: Text.PlainText; id: keyText; anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                           text: modelData.key; color: pal.dim; font.family: win.glyphs; font.pixelSize: 11 }
                    MouseArea { anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                onEntered: commandRows.currentIndex = index; onClicked: commands.run(index) }
                }
            }
        }
    }

    Ui.Panel {
        id: help
        pal: win.colours
        corner: Math.min(8, theme.radius)
        objectName: "help"
        padding: 24

        width: Math.min(500, win.width - 40)
        height: Math.min(720, win.height - 60)
        onOpened: { helpList.contentY = 0; helpList.forceActiveFocus() }
        Flickable {
            id: helpList
            objectName: "helpList"
            anchors.fill: parent
            clip: true
            contentHeight: helpColumn.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: helpList.contentHeight > helpList.height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded }
            function scroll(by) { contentY = Math.max(0, Math.min(contentHeight - height, contentY + by)) }
            Keys.onDownPressed: scroll(60)
            Keys.onUpPressed: scroll(-60)
            Keys.onPressed: event => {
                if (event.key === Qt.Key_J || event.key === Qt.Key_PageDown) { scroll(event.key === Qt.Key_J ? 60 : height); event.accepted = true }
                else if (event.key === Qt.Key_K || event.key === Qt.Key_PageUp) { scroll(event.key === Qt.Key_K ? -60 : -height); event.accepted = true }
            }
            ColumnLayout {
                id: helpColumn
                width: parent.width - 10
                spacing: 6
                // A popup is not an Item and doesn't inherit the window's
                // mirroring, so its content opts in.
                LayoutMirroring.enabled: win.rightToLeft
                LayoutMirroring.childrenInherit: true

                Repeater {
                    model: [
                        { group: qsTr("Playing") },
                        { keys: "Space", action: qsTr("Pause or play") },
                        { keys: "N  P", action: qsTr("Next or previous song") },
                        { keys: ",  .", action: qsTr("Back or forward %1 seconds (set in Settings)").arg(win.jumpSeconds) },
                        { keys: "S  R", action: qsTr("Shuffle, and repeat all, one or off") },
                        { keys: "Z", action: qsTr("Sleep timer: 15, 30, 45, 60 minutes, the end of this one, off") },
                        { keys: "G", action: qsTr("Songs as covers or as a list") },
                        { keys: "B", action: qsTr("Continue the browser's song here") },
                        { keys: "C", action: qsTr("Record the station playing, or stop") },
                        { keys: "F11", action: qsTr("Full screen, and back") },
                        { keys: "W", action: qsTr("The words of the song playing") },
                        { keys: qsTr("hold the box"), action: qsTr("Hold the search box a moment, then drag: volume") },
                        { keys: qsTr("wheel"), action: qsTr("Louder or softer, over the song and its buttons") },
                        { group: qsTr("The box") },
                        { keys: "/", action: qsTr("Search songs; on Radio, stations") },
                        { keys: "Esc", action: qsTr("Back one step, as Backspace; at the top, hide the card (the music plays on)") },
                        { keys: qsTr("a link"), action: qsTr("Paste a playlist link to import it") },
                        { group: qsTr("The list") },
                        { keys: "↑ ↓  J K", action: qsTr("Move through the list") },
                        { keys: "Enter", action: qsTr("Play from here, or open") },
                        { keys: "→  L", action: qsTr("Open a folder in place") },
                        { keys: "←  H  Backspace", action: qsTr("Close the folder, or go back") },
                        { keys: qsTr("Menu, right-click"), action: qsTr("Everything for the row, each with its key") },
                        { group: qsTr("A song") },
                        { keys: "F", action: qsTr("Like or unlike the song") },
                        { keys: "A  Shift+A", action: qsTr("Add to up next, at the end or to play next") },
                        { keys: "T", action: qsTr("Tag the song, or every song in the folder") },
                        { keys: "-", action: qsTr("Not for me: faded, skipped, left out of Made for you") },
                        { keys: "D", action: qsTr("Save an online song into your music folder") },
                        { keys: "Shift+Y", action: qsTr("A YouTube mix from this song: endless songs like it") },
                        { keys: "X  Shift+J  Shift+K", action: qsTr("In up next: remove, move down, move up") },
                        { keys: "Shift+X", action: qsTr("Clear Up next; drag a row to move it") },
                        { keys: "V", action: qsTr("Add the song or folder to one of your lists") },
                        { group: qsTr("Places") },
                        { keys: "1  9  8  3  Tab", action: qsTr("Song, radio, book, up next; Tab goes round them") },
                        { keys: "2  4  7", action: qsTr("Liked, tags, imports") },
                        { keys: "I", action: qsTr("Import a playlist") },
                        { keys: "Ctrl+E  Ctrl+Shift+E", action: qsTr("Export the list (or the folder chosen) as a playlist, or a CSV") },
                        { group: qsTr("Radio") },
                        { keys: "+  E  Ctrl+R", action: qsTr("Add a station, edit your stations, read the lists again") },
                        { keys: "O  Ctrl+P", action: qsTr("Sort the stations, pin a country") },
                        { keys: "Y  M", action: qsTr("A station's song: find it on YouTube, or keep it for later") },
                        { group: qsTr("Songbook") },
                        { keys: "Ctrl+K", action: qsTr("Do anything by name") },
                        { keys: "?", action: qsTr("Show or hide the shortcuts") },
                        { keys: "Ctrl+,", action: qsTr("Settings") },
                        { keys: "Q", action: qsTr("Quit (the music stops)") }
                    ]
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.topMargin: modelData.group ? 10 : 0
                        spacing: 18
                        Label {
                            textFormat: Text.PlainText
                            visible: !!modelData.group
                            text: modelData.group || ""
                            color: win.dim
                            font.pixelSize: 11
                            font.weight: Font.Medium
                        }
                        Label {
                            textFormat: Text.PlainText
                            visible: !modelData.group
                            Layout.preferredWidth: help.width < 420 ? 92 : 130
                            Layout.maximumWidth: help.width < 420 ? 92 : 130
                            wrapMode: Text.Wrap
                            text: modelData.keys || ""
                            color: theme.accent
                            font.family: win.glyphs
                            font.pixelSize: 12
                        }
                        Label {
                            textFormat: Text.PlainText
                            visible: !modelData.group
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: modelData.action || ""
                            font.pixelSize: 12
                        }
                    }
                }
            }
        }
    }
}
