# Songbook

Your music folders, radio from around the world and your books in one small
card, opened from an icon on the Omarchy bar. It follows your theme.

<p align="center">
  <img src="images/card.png" alt="The music page" width="240">
  <img src="images/radio.png" alt="The radio page" width="240">
  <img src="images/reader.png" alt="The book reader" width="240">
</p>

- **Songs:** your folders, YouTube and SoundCloud, imported playlists, tags,
  lists and lyrics.
- **Radio:** stations from RadioBrowser or your own, with recording.
- **Books:** EPUB, PDF and text to read or hear read aloud, and audiobooks.

## Install

Adding the plugin puts the icon on the bar. The app behind it is built once on
your computer:

```bash
omarchy plugin add https://github.com/RushiSompuraWork/Songbook
sudo pacman -S --needed qt6-base qt6-declarative qt6-multimedia qt6-speech \
  qt6-svg qt6-webengine libzip layer-shell-qt cmake gcc pkgconf ffmpeg yt-dlp

cd ~/.config/omarchy/plugins/rushi.songbook
cmake -S . -B ~/.cache/songbook-build -DCMAKE_BUILD_TYPE=Release
cmake --build ~/.cache/songbook-build -j"$(nproc)"
cmake --install ~/.cache/songbook-build --prefix ~/.local
bin/setup-omarchy
```

`bin/setup-omarchy` puts the icon on the bar, makes the window a floating card
and binds **Super+M** (replacing what that key did). It keeps a backup of each
file it changes.

Read-aloud also needs [Piper](https://github.com/rhasspy/piper). After an
update (`omarchy plugin update rushi.songbook`), run the three `cmake` lines
again.

**Coming from Songbook 3?** It is now its own app and no longer uses MPD.
`omarchy plugin update` can't move you to it: run
`omarchy plugin remove rushi.songbook`, then follow the steps above. The old
version stays on the
[`v3` branch](https://github.com/RushiSompuraWork/Songbook/tree/v3).

## Use

Click the bar icon or press **Super+M**. Press **?** in the window for all the
keys, and **Ctrl+,** for settings.

## What goes online

Nothing is asked before you use it. The first time Radio is opened, a station
list is fetched from `radio.cliamp.stream`, and saved and listed stations are
tried to see that they work. Pictures for online songs and station logos are
fetched when they are shown.

With a proxy of your own set, Songbook can't check that stations and links
don't lead to devices on your home network; Settings › General says so.

As you use it: YouTube and SoundCloud through yt-dlp (a search is sent when you
press Enter), RadioBrowser and the stations you play, lrclib (lyrics), an online
dictionary (word meanings).

Off until you switch it on in Settings:

- genre lookup: your songs' artists and titles go to Apple, and to Last.fm if
  you add your own key;
- finding imported songs on YouTube: the artists and titles of songs you don't
  have (or press *Find on YouTube* inside one list, for that list only);
- telling RadioBrowser which of its stations you start;
- AI control: an assistant you connect sees the names in your library;
- cutting ads from downloads (SponsorBlock).

No account, no tracking of its own.

## Add-ons

An add-on is a small script that adds a page of sound from a website. Songbook
comes with none. You can write one (see
[making add-ons](docs/making-addons.md)) or add one from a link in Settings; it
stays off until you switch it on, and may only ask the websites it names.

## Your content

Songbook comes with no music, books or stations of its own. Use it only for
content you have the right to use.

## Remove

```bash
omarchy plugin remove rushi.songbook
xargs -d '\n' rm -f -- < ~/.cache/songbook-build/install_manifest.txt
```

Then delete the Songbook lines from `~/.config/hypr/hyprland.lua` and
`bindings.lua`. Your likes and settings stay in `~/.local/share/songbook` and
`~/.config/songbook`; delete them too if you want nothing left.

## License

MIT, see [LICENSE](LICENSE) and [CREDITS.md](CREDITS.md). `bin/test` builds
and runs the tests.
