import QtQuick
import Quickshell
import Quickshell.Services.Mpris
import qs.Commons
import qs.Ui

// Songbook on the bar, as v1 had it: one icon for what plays (a record for
// music, a tower for radio, YouTube's mark, a book for an audiobook), dim
// when nothing plays; the song in its tip. A click opens the card (starting
// Songbook, or showing the one running); middle click plays or pauses;
// right click or the wheel goes on to the next song.
BarWidget {
  id: root
  moduleName: "rushi.songbook"
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  // Songbook's player on the media bus, if it is running.
  readonly property var player: {
    const all = Mpris.players ? Mpris.players.values : []
    for (let i = 0; i < all.length; i++) {
      const p = all[i]
      if ((p.desktopEntry || "") === "songbook" || (p.identity || "") === "Songbook")
        return p
    }
    return null
  }
  readonly property bool playing: player !== null && player.isPlaying
  readonly property string url: player && player.metadata ? String(player.metadata["xesam:url"] || "") : ""
  readonly property string kindIcon: url.indexOf("radio:") >= 0 ? "󰐹"
                                     : url.indexOf("youtube.com") >= 0 ? "󰗃"
                                     : url.indexOf("/Books/") >= 0 ? "󰂺"
                                     : "󰦚"
  // The song's title beside the icon, when Songbook's settings ask for it
  // (not on a bar down the side).
  readonly property string barTitle: {
    if (!player || !player.metadata || !player.metadata["songbook:barTitle"] || vertical) return ""
    const name = plain(player.trackTitle)
    return name.length > 28 ? name.slice(0, 27) + "…" : name
  }
  // Plain words only: a song's name is never read as markup.
  function plain(text) { return String(text || "").replace(/[<>&]/g, " ").trim().slice(0, 200) }
  readonly property string tip: {
    if (!player || !(player.trackTitle || "")) return strings.t("nothing") + "\n" + strings.t("hint")
    const artist = plain(player.trackArtist)
    return plain(player.trackTitle) + (artist !== "" ? "\n" + artist : "")
           + (playing ? "" : "\n" + strings.t("paused")) + "\n" + strings.t("hint")
  }

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: root.kindIcon + (root.barTitle !== "" ? "  " + root.barTitle : "")
    dimmed: !root.playing
    horizontalMargin: 7
    tooltipText: root.tip
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.MiddleButton) {
        if (root.player && root.player.canTogglePlaying) root.player.togglePlaying()
      } else if (mouseButton === Qt.RightButton) {
        if (root.player && root.player.canGoNext) root.player.next()
      } else {
        Quickshell.execDetached(["sh", "-c",
          "command -v songbook >/dev/null && exec songbook; [ -x \"$HOME/.local/bin/songbook\" ] && exec \"$HOME/.local/bin/songbook\"; notify-send Songbook \"$1\"",
          "sh", strings.t("notBuilt")])
      }
    }
    onWheelMoved: function(delta) {
      if (!root.player) return
      if (delta > 0 && root.player.canGoPrevious) root.player.previous()
      else if (delta < 0 && root.player.canGoNext) root.player.next()
    }
  }
}
