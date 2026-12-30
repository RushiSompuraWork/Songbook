# Making a Songbook add-on

An add-on is a folder with two files. Songbook draws its page; the add-on only
says what to list.

1. `songbook addon new <id>` writes a working copy of the example into Songbook's add-ons folder. `<id>`: small letters, digits
   and hyphens.
2. Change `addon.json` and `main.js`.
3. `songbook addon check <folder>` runs it and prints the rows or the error.
   `songbook addon check <folder> some words` tries `search`, and
   `songbook addon check <folder> --open <id>` tries `open`.
4. In Songbook: Settings (Ctrl+,) → All add-ons, and switch it on.

## Sharing it

Put the two files in a public place over https, for example a folder of a
GitHub repository, and give people its link. In Songbook they open Settings →
All add-ons → **Add an add-on…**, paste the link and press Look. Songbook
shows the websites it asks, and adds it switched off. Change `version` when you
change the files; **Update…** reads the same link again, and an update that asks
a new website is switched off until they switch it on.

## addon.json

```json
{ "name": "My add-on", "version": "1", "about": "One line about it",
  "author": "you", "hosts": ["example.org"] }
```

`hosts` are the only websites `fetch` will ask and a sound may be on (the exact
name, over https). A row whose sound is elsewhere is left out.

## main.js

Plain JavaScript. Write `home()`, `search(text)` and `open(id)`; each returns a
list of rows:

```js
{ id: "x", title: "Shown", detail: "at the end of the row",
  kind: "folder" }                       // opens with open(id)
{ id: "y", title: "Shown", kind: "audio",
  url: "https://…/file.mp3" }            // or "yt:<video id>"
```

`fetch(url)` returns the text of a page, and throws when it can't.
`JSON.parse` reads it. There is nothing else: no files, no programs, no
`XMLHttpRequest`, no `console`, nothing kept between calls.

Limits: 20 seconds a call, 20 fetches, 5 MB a page, 500 rows.
