// Each of home(), search(text) and open(id) gives a list of rows.
// fetch(url) reads a page of a website named in addon.json.
function home() {
    return [{ id: "a", title: "A folder", kind: "folder" }];
}
function search(text) {
    return [];
}
function open(id) {
    return [{ id: "b", title: "A sound", kind: "audio", url: "https://example.org/sound.mp3" }];
}
