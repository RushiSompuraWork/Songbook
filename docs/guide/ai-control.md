# AI control (add-on)

Switch it on in Settings › All add-ons; it is off at first. Lets an AI assistant you connect use Songbook: search, play, pause, make lists,
add tags and change settings. While it is on, the assistant can see the names in
your library. It cannot delete or download. To connect one, add `songbook mcp`
as an MCP server in the assistant. In Claude Code:

    claude mcp add songbook -- songbook mcp

Then ask in plain words: "play something calm", "add this to my night list".
