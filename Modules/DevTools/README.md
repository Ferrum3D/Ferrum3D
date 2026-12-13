# DevTools

`FeDevTools` holds the development command system shared by the editor and development game clients. It is not built when
`FE_SHIPPING` is on, so shipping executables cannot reach it.

## Commands

A command is a reflected struct derived from `Commands::Command`. Its fields are its arguments, and its metadata names it:

```cpp
struct FE_META(Commands::Name("entity.rename") + Commands::Description("Rename an entity")) RenameEntityCommand final
    : public Command
{
    FE_RTTI("E3E7641F-8AF6-4622-AB87-F6F19938B842");
    FE_RTTI_Reflect();

    Uuid m_entity = Uuid::kNull;
    Env::Name m_name;

    Result Execute(Context& context) override;
};
```

`CommandRegistry` finds every reflected command by its `Commands::Name`. `Commands::Flags` marks commands that record no history
(`kNoHistory`) or that development game clients may run (`kRuntime`). Built-in commands are in `DevTools/BuiltinCommands.h`:
`entity.create`, `entity.destroy`, `entity.rename`, `entity.set_parent`, `entity.set_active`, `component.add`,
`component.remove`, `component.set`, `service.set`, `selection.set`, `world.save`, `history.undo` and `history.redo`.

`component.set` takes a textual field path such as `local` or `bindings[2].scale` (`DevTools/ValuePathText.h`). Text paths stay
valid when fields are reordered, unlike `Rtti::ValuePath` indices.

`DevTools/RenderingCommands.h` adds runtime commands for the world's rendering. `rendering.set` applies
`GameFramework::CameraViewSettings` (the debug mode, culling and shadow settings of every camera view) through
`WorldGraphicsSceneService::SetCameraViewSettings`; its settings start from the current ones, so a table changes only the fields
it names. They last for the world session and are not saved. `rendering.stats` returns the culling, shadow atlas, exposure and
texture streaming statistics of the rendered camera view, which GPU readbacks deliver a few frames late. `camera.place` sets
the local transform of a camera entity, the first active root camera by default, as an undoable step; its transform also
starts from the current one.

## Scripts and the console

`ScriptHost` (`DevTools/ScriptHost.h`) is the development Luau environment over a command host, built on `FeScripting`. Every
command is a function named like it, so `entity.create`, `component.set` or `world.save` are callable from scripts and the
console. Arguments follow the order of the command's fields, or a single table names them:

```lua
local lamp = entity.create({ name = "Lamp" })
component.add(lamp, "Transform")
component.set(lamp, "Transform", "local", { translation = vec(0, 3, 0) })
sel():set("Transform", "local.rotation", euler(0, 90, 0))
for _, e in world.find({ with = { "Mesh" } }) do print(e.name) end
undo()
```

- Values convert through `Scripting::Read` and `Scripting::Push`. `ArgumentHandler`s customize single arguments: component and
  service arguments resolve names among the world's registered components and services (`"Transform"` is the
  `TransformComponent`, not the math type), entity arguments also accept entity names, and the values of `component.add`,
  `component.set` and `service.set` start from the current value at the path, so a table changes only the fields it names.
- Entities are userdata with `uuid`, `name`, `active`, `parent`, `children`, `components` and one property per component (a
  copy of its authored value), and the methods `get`, `has`, `set`, `add`, `remove`, `destroy`, `rename`, `setParent`,
  `setActive` and `select`. `sel()` is the primary selection, `selection.get()` all of it, `world.entity(id or name)` and
  `world.find(filter)` look entities up.
- Each resume of a script is one undo step labeled with the script's name: `CommandHost::BeginTransaction` groups the commands
  executed until `EndTransaction`. `wait(frames)` ends the step; `transaction(label, function)` records its commands as a step
  of its own and forbids waiting inside it. `run(path, ...)` runs another file in the caller's step.
- `Evaluate` runs console input. It first compiles `return <input>`, so expressions print their values, and shares globals
  between inputs. `Submit` queues input for `Tick`, which the host runs at the world safe point after the command host drained.
- `Complete` lists the names that complete a text and `DescribeCall` the signature of the command being called; the console
  window uses them for Tab completion and the hint above its input line. `WriteDeclarations` writes the luau-lsp declarations
  of `ferrum script api`.

`ConsoleSink` is a log sink that keeps the newest messages in a ring; `ConsoleOriginScope` tags the messages of console input.
`ConsoleWindow` shows them with severity, text and "console only" filters, collapses repeats, copies a message's source
location on click, and has an input line with Tab completion and a persistent history (Up and Down). The editor docks it as
the "Console" window. `DevClientExtension` gives development game clients a command host, scripts and the console as an
overlay toggled with `` ` ``, and the Rendering window toggled with F2; it exposes only commands flagged `kRuntime`. `ferrum run`
attaches it through the `FerrumCli::LaunchLayer` that `FerrumCli::LinkTools` registers, and serves MCP from it with `--mcp`.

`RenderingWindow` (`DevTools/RenderingWindow.h`) shows the rendering settings and statistics of a world: texture streaming,
the debug mode, shadow and culling settings, shadow atlas and culling statistics, and post processing with the camera's
global exposure and the luminance histogram. It changes state only through commands of its host (`rendering.set`, and
`component.set` on the camera's `PostProcessComponent`), so its edits and those of scripts and agents are the same.
`DrawFrozenFrustum` draws the frustum of frozen culling over the image of the view. The editor shows the window under
Window > Rendering for its viewport's view.

## Key bindings

`KeyBindings` (`DevTools/KeyBindings.h`) runs key chords such as `Ctrl+Shift+Z` against layers. A layer has a context tag,
a priority and a modal flag; it is active while the application's `KeyContext` has its tag, and `global` layers always are.
While a text field has keyboard focus (`KeyContext::m_isTextInput`), only `textInput` layers are. A press runs the first
binding of the active layers, highest priority first, whose keys match and whose `when` holds; a modal layer stops the search.
Held keys do not repeat.

A binding's `run` is an action added with `AddAction` (native code such as `console.toggle`), a command name such as
`history.undo`, or Luau source; binding files may also give a function. Commands and Luau run with `Source::kKeyBinding`, as
one undo step labeled with the binding's label (or the command name). `when` is a Luau expression over the context's facts,
e.g. `selection.any and viewport.focused`; it is evaluated only when its keys are pressed.

`LoadOverrides` merges the layers a Luau file returns over the current ones: the same keys in the same context replace a
binding and `run = false` removes it.

```lua
return {
    { context = "global", bindings = {
        { keys = "Ctrl+Y", run = false },
        { keys = "F5", run = "world.save" },
    }},
    { context = "viewport", priority = 10, bindings = {
        { keys = "F", when = "selection.single", label = "Raise", run = function()
            sel():set("Transform", "local", { translation = vec(0, 2, 0) })
        end },
    }},
}
```

The editor tags `viewport`, `hierarchy`, `inspector`, `console` and `popup` (a modal layer that blocks the others), sets the
facts `selection.any`, `selection.single`, `selection.count`, `viewport.focused`, `viewport.hovered` and `world.canSave`, and
loads `editor-keybindings.luau` from the directory of its executable. It collects key events during its UI frame and dispatches them at
the next world safe point. Default bindings: Ctrl+Z, Ctrl+Y, Ctrl+Shift+Z, Ctrl+S, Ctrl+O, `` ` `` (console) and Delete in
the World panel and the viewport.

## MCP

`McpServer` (`DevTools/McpServer.h`) serves the Model Context Protocol for AI agents. Messages are JSON-RPC 2.0, one per
line; a pipe thread receives them and the server handles them at the world safe point on the main thread. Its tools:

| Tool | What it does |
|---|---|
| `list_commands` | Commands with their descriptions and the JSON Schema of their arguments, from reflection |
| `execute_command` | Runs a command through the script host, so arguments convert like Luau ones; one undo step labeled `MCP: <command>` |
| `run_script` | Runs Luau; replies with the returned values and the printed output when the script finishes, after any waits |
| `query_world` | Entities with UUIDs, names, parents and component values, through the `__queryWorld` Luau helper |
| `get_log` | The newest messages of the console sink, by sequence number and severity |
| `screenshot` | A PNG of the application's view, from its `McpHost`; game clients have none |
| `undo`, `redo`, `get_history` | The undo history |

There are no asset tools: agents run `ferrum build`, `ferrum import` or `ferrum serve` as separate processes, and the editor's
asset manager reloads the artifacts they replace.

`Start` creates the pipe `\\.\pipe\ferrum-mcp-<pid>-<id>` and writes an instance file with its name and a random token to
the server's instance directory; the first line a client sends must be the token. Edits by agents are history steps with
`Source::kAgent`. The editor serves MCP when started with `ferrum editor --mcp`, and a development game with `ferrum --mcp`
(`DevClientExtension::StartMcp`): the instance directory is `.ferrum/instances` next to the executable, and the instance file
names the project file, which `ferrum mcp` matches. The editor's `McpHost` captures the viewport with a `Graphics::Core::TextureReadback`,
which `RenderRequest::AddView` schedules after the view, and encodes it with stb. Replies go only to the connection that
sent the request; a client that disconnects before a script or screenshot finishes gets nothing, and the next client does
not receive its replies. `ferrum mcp --project <file>` is the stdio side for MCP clients: it finds the instance file of a
running game or editor of that project, or starts an editor with `--launch`, sends the token and forwards standard input and
output to the pipe.

## Execution

`CommandHost` owns the history and the documents. Any thread may `Enqueue` a command; it is moved into a request buffer and runs
in order when `Drain` is called on the main thread outside world updates. `CommandHostExtension` attaches a host to a
`GameFramework::Application`: it attaches to each loaded world and drains before every world update. Main-thread code at a safe
point may also `Execute` a command immediately. A command that fails after some of its writes succeeded reverts them, so a
failed command changes nothing and records nothing. `Attach` and `Detach` discard queued requests, because they address the
previous world.

Commands change state only through the documents in their `Context`:

- `WorldDocument` addresses entities by UUID, applies each edit immediately with `EntityWorld::Apply`, and records an op.
  `GetAuthoredComponent` returns a replacement that waits for asset preparation, otherwise the live value. Entities created by
  placements are read-only: saving leaves them to their placements, which have no overrides yet, so edits to them fail.
- `SelectionDocument` holds the selected UUIDs; its ops are soft and never make documents dirty.

## Saving

`WorldDocument::SetSource` records the `.asset` file and world artifact a world was loaded from, with its definition as
authored, before an application added its own systems and services. `world.save` captures the world with
`EntityWorld::CaptureSnapshot`, keeps the source's systems, writes the current settings of its services, and replaces the
artifact's build settings with the captured registries. Entities of placed collections are left to their placements, and a
warning reports how many placements were kept. The `.asset` file is written to a temporary file and then replaced, so a failed
save leaves the previous file intact. Saving marks the history as saved, so `History::IsDirty` reports later
changes until they are undone. A host with an `AssetBuildService` also builds the saved asset; the editor provides one backed
by `AssetBuilder::BuildAsset`.

## History

Each executed command opens a transaction unless it continues an interaction: commands with the same `InteractionID` merge into
one transaction, and consecutive ops of the same kind and target merge into one record. `BeginInteraction` and `EndInteraction`
bracket continuous edits such as drags. `component.set` with a path records only the nested value (`Ops::kComponentValue`), so
dragging one field of a large component does not copy and serialize the whole component every frame; the inspector sends the
edited value with its path.

A transaction's header is written with its first op, and only then are the undone transactions dropped, so a command that fails
or records nothing keeps the redo history. Undo and redo revert the ops they applied when one fails and leave the cursor where
it was.

The history is a flat record log (`DevTools/RecordLog.h`). A record is a 32-byte header with the op TypeID, its size and the size
of the previous record, followed by a payload of UUIDs, TypeIDs, names as text and values serialized with `TaggedBinaryFormat`.
Records live in 1 MiB chunks and never cross one, so appending never moves existing records and eviction frees whole chunks;
positions are absolute and continue across chunks. Undo walks
the log backwards and redo forwards through `OpDecoder`s registered per op TypeID. Starting a transaction after an undo truncates
the redo tail. `History::SetByteBudget` evicts the oldest applied transactions. `History::MarkSaved` and `IsDirty` track unsaved
changes. A failed command leaves no records: documents record only after their edit succeeds, and the host rolls back the rest.
