# DevTools

`FeDevTools` holds the development command system shared by the editor and, later, development game clients. It is not built
when `FE_SHIPPING` is on, so shipping executables cannot reach it.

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
overlay toggled with `` ` ``; it exposes only commands flagged `kRuntime`. `ferrum run` attaches it through the
`FerrumCli::LaunchLayer` that `FerrumCli::LinkTools` registers.

## Execution

`CommandHost` owns the history and the documents. Any thread may `Enqueue` a command; it is moved into a request buffer and runs
in order when `Drain` is called on the main thread outside world updates. `CommandHostExtension` attaches a host to a
`GameFramework::Application`: it attaches to each loaded world and drains before every world update. Main-thread code at a safe
point may also `Execute` a command immediately.

Commands change state only through the documents in their `Context`:

- `WorldDocument` addresses entities by UUID, applies each edit immediately with `EntityWorld::Apply`, and records an op.
  `GetAuthoredComponent` returns a replacement that waits for asset preparation, otherwise the live value.
- `SelectionDocument` holds the selected UUIDs; its ops are soft and never make documents dirty.

## Saving

`WorldDocument::SetSource` records the `.asset` file and world artifact a world was loaded from, with its definition as
authored, before an application added its own systems and services. `world.save` captures the world with
`EntityWorld::CaptureSnapshot`, keeps the source's systems, writes the current settings of its services, and replaces the
artifact's build settings with the captured registries. Entities of placed collections are left to their placements, and a
warning reports how many placements were skipped. Saving marks the history as saved, so `History::IsDirty` reports later
changes until they are undone. A host with an `AssetBuildService` also builds the saved asset; the editor provides one backed
by `AssetBuilder::BuildAsset`.

## History

Each executed command opens a transaction unless it continues an interaction: commands with the same `InteractionID` merge into
one transaction, and consecutive ops of the same kind and target merge into one record. `BeginInteraction` and `EndInteraction`
bracket continuous edits such as drags.

The history is a flat record log (`DevTools/RecordLog.h`). A record is a 32-byte header with the op TypeID, its size and the size
of the previous record, followed by a payload of UUIDs, TypeIDs, names as text and values serialized with `TaggedBinaryFormat`.
Records live in 1 MiB chunks and never cross one, so appending never moves existing records and eviction frees whole chunks;
positions are absolute and continue across chunks. Undo walks
the log backwards and redo forwards through `OpDecoder`s registered per op TypeID. Starting a transaction after an undo truncates
the redo tail. `History::SetByteBudget` evicts the oldest applied transactions. `History::MarkSaved` and `IsDirty` track unsaved
changes. A failed command leaves no records: documents record only after their edit succeeds, and the host rolls back the rest.
