# DevTools

`FeDevTools` contains what the editor and development game clients share: commands, undo history, the console, key bindings and
the MCP server. It is not built when `FE_SHIPPING` is on.

**Every change that a tool makes to a world is a command.** The user interface, scripts, the console, shortcuts and AI agents
all execute the same commands, so everything can be undone and automated. Tools must never submit entity
command lists directly.

## Writing a command

A command is a reflected struct whose fields are its arguments:

```cpp
struct FE_META(Commands::Name("entity.rename") + Commands::Description("Rename an entity")) RenameEntityCommand final
    : public Command
{
    FE_RTTI("<UUID>");
    FE_RTTI_Reflect();

    Uuid m_entity = Uuid::kNull;
    Env::Name m_name;

    Result Execute(Context& context) override;
};
```

After you run [codegen](codegen.md) it is a Luau function, it is listed for AI agents together with a schema of its arguments,
and it can be bound to a key.

- Change state only through the documents in the `Commands::Context`. They record what is needed for undo.
- `Commands::WorldDocument` addresses entities by UUID and applies each edit at once. `Commands::SelectionDocument` holds the
  selection.
- Return an error message for people. If a command fails after some edits, the host reverts them.
- `CommandFlags::kNoHistory` marks commands that record nothing. `CommandFlags::kRuntime` makes a command available in a running
  game; set it only if the command is safe while systems run.

## Executing commands

`Commands::CommandHost` owns the history and the documents.

- Any thread may call `Enqueue`. The commands run at the next safe point, when `Drain` is called before a world update.
- Main-thread code at a safe point may call `Execute` directly.
- `BeginInteraction` and `EndInteraction` bracket a continuous edit such as a drag, so that it becomes one undo step.
- `BeginTransaction` and `EndTransaction` group different commands into one step.

`Commands::CommandHostExtension` attaches a host to an application.

`component.set` takes a text path such as `local` or `bindings[2].scale`. Text stays valid when fields are reordered, unlike the
indices of an `Rtti::ValuePath`.

## History

The history is a log of binary records in chunks of 1 MiB. Records never move, and the oldest transactions are
dropped when the log exceeds its budget. Consecutive edits of the same value within an interaction merge into one record.
A failed command leaves no records and doesn't discard the redo steps.

To record a new kind of edit, register an `OpDecoder` for its type ID that can undo and redo it. Store UUIDs and names, not
pointers.

## Saving

`world.save` captures the world, replaces its `.asset` file atomically and builds the asset. It keeps the systems of the
original definition, so the ones that the editor adds are not saved. Entities of placements are read-only, because
placements have no overrides yet.

## Scripts

`Commands::ScriptHost` is the development Luau environment. Each command becomes a function, with arguments by position in
the order of the fields, or by name in a table.

An `ArgumentHandler` customizes one argument. The existing ones accept component names without the `Component` suffix and entity
names instead of UUIDs, and start the value of `component.set` from the current one.

Each time a script resumes, the commands it executes form one undo step.

## Console

`Commands::ConsoleSink` keeps the newest log messages. `Commands::ConsoleWindow` displays them and evaluates input.
`DevClientExtension` adds the console, the Rendering window and MCP to a running game.

## Key bindings

`Commands::KeyBindings` maps key chords to actions, commands and Luau. Bindings belong to layers, and a layer is active
while the application's context has its tag.

- Add shortcuts here and never with `ImGui::Shortcut`, so that users can change them.
- Show the current key in menus with `KeyBindings::FindShortcut`.
- Use `AddAction` for native functions that are not commands, such as showing a window.
- Provide facts, such as `selection.any`, for the conditions of bindings.

The format for users is described in [Key bindings](../user-guide/key-bindings.md).

## MCP server

`Commands::McpServer` implements the Model Context Protocol. Messages are JSON-RPC 2.0, one per line. A dedicated thread
receives them from a named pipe, and they are handled on the main thread at the safe point.

The server writes an *instance file* with the name of the pipe, the project and a random token. A client must send
the token first. `ferrum mcp` finds the file of the requested project and connects standard input and output to the pipe.

Agents get new abilities from new commands, not from new tools. Building assets is deliberately not included: agents run
`ferrum build` or `ferrum serve`, and the running editor reloads the result.
