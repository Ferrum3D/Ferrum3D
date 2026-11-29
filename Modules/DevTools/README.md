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
