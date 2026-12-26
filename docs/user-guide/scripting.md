# Console and scripts

The console and script files use [Luau](https://luau.org). Every edit that the editor can make is a function, and everything a script
does can be undone.

Open the console with the backtick key, in the editor or in a development build of a game. Type an expression to see its value.
Tab completes names, the arrow keys go through earlier input, and a hint shows the arguments of the function. In a
game only functions that are safe while it runs are available.

```lua
sel().name
sel():set("Transform", "local.rotation", euler(0, 90, 0))
entity.create("Lamp")
```

## Entities

| Function | Result |
|---|---|
| `sel()` | The selected entity |
| `selection.get()` | All selected entities |
| `world.entity(nameOrId)` | One entity |
| `world.find({ with = { "Mesh" } })` | All entities that match |

An entity has the properties `uuid`, `name`, `active`, `parent`, `children`, `components`, and one per component with a copy of its
value: `sel().Transform`. Changing the copy doesn't change the entity. Use the methods for that: `get`, `has`, `set`, `add`, `remove`,
`destroy`, `rename`, `setParent`, `setActive`, `select`.

Component names can omit the suffix `Component`.

## Commands

| Command | Purpose |
|---|---|
| `entity.create`, `destroy`, `rename`, `set_parent`, `set_active` | Entities |
| `component.add`, `remove`, `set` | Components |
| `service.set` | Settings of a world service |
| `selection.set` | Selection |
| `camera.place` | Transform of a camera |
| `rendering.set`, `rendering.stats` | [Rendering options and statistics](rendering-tools.md) |
| `world.save` | Save the world |
| `undo()`, `redo()` | History |

Pass arguments in order or by name:

```lua
local lamp = entity.create({ name = "Lamp" })
component.add(lamp, "Transform")
component.set(lamp, "Transform", "local", { translation = vec(0, 3, 0) })
```

A table changes only the fields that it names. Field names have no `m_` prefix.

## Script files

```lua
-- Assets/Scripts/raise.luau
for _, e in world.find({ with = { "Mesh" } }) do
    local transform = e:get("Transform", "local")
    e:set("Transform", "local", { translation = transform.translation + vec(0, 1, 0) })
end
```

Run it from the console with `run("@project/Scripts/raise")`; `@project` is the asset directory of the project. From the command
line, `script run` opens the editor, runs the script when the world is ready and exits with code 0, or 1 if it failed:

```powershell
& $ferrum script run --project Samples/GameSample/project.json --file "@project/Scripts/raise"
```

`--keep-open` leaves the editor open. A script doesn't save by itself; call `world.save()`.

### Undo steps

A script is one undo step. `wait(frames)` lets the engine run and begins another step. To group commands under a name, use
`transaction("Place lamps", function() ... end)`, which can't contain a `wait`.

A script that runs for ten seconds without waiting is stopped.

## Code completion

Write declarations of all functions for [luau-lsp](https://github.com/JohnnyMorganz/luau-lsp), which also serve as the complete
reference:

```powershell
& $ferrum script api --output .
```
