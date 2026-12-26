# AI agents (MCP)

AI agents can operate the editor or a running game through the Model Context Protocol (MCP). Their edits are
steps in the history, so you can undo them.

## Connecting

Add the server to the configuration of your MCP client. For Claude Code, in `.mcp.json`:

```json
{
  "mcpServers": {
    "ferrum": {
      "command": "<repository>/cmake-build/windows-debug-msvc/GameSample/Debug/ferrum.exe",
      "args": ["mcp", "--launch", "--project", "<repository>/Samples/GameSample/project.json"]
    }
  }
}
```

`ferrum mcp` connects to a running game or editor of that project. With `--launch` it starts the editor if there is none.

A game or an editor accepts agents only if you start it with `--mcp`:

```powershell
cmake-build/windows-debug-msvc/GameSample/Debug/ferrum.exe editor --mcp --project Samples/GameSample/project.json
```

## Tools

| Tool | Purpose |
|---|---|
| `list_commands` | All commands with descriptions and argument schemas |
| `execute_command` | Execute one command |
| `run_script` | Run Luau code and return its output |
| `query_world` | Read entities and components |
| `get_log` | Read log messages |
| `screenshot` | Capture the viewport. Editor only. |
| `undo`, `redo`, `get_history` | History |

A game offers only the commands that are safe while it runs.

Agents build assets with `ferrum build` or `ferrum serve` as a separate process. The editor reloads the results.

## Security

The server listens on a local pipe, not on the network. A client must send a random token that the server writes to
`.ferrum/instances` next to the executable. An agent with access can run any script in the editor and overwrite the open world, so
connect only agents that you trust with the project.
