# Key bindings

To change the shortcuts of the editor, create `editor-keybindings.luau` next to `ferrum.exe`, for example in
`cmake-build/windows-debug-msvc/GameSample/Debug`. The file returns layers that are merged over the default ones:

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

| Field of a binding | Meaning |
|---|---|
| `keys` | For example `Ctrl+Shift+Z` or `F5` |
| `run` | A command, an action, Luau code or a function. `false` removes the binding. |
| `when` | Optional condition |
| `label` | Name of the undo step |

A binding replaces an existing one with the same keys and context.

## Contexts

| Context | Active when |
|---|---|
| `global` | Always |
| `viewport`, `hierarchy`, `inspector`, `console` | The viewport, World, Entity or Console window has the focus |
| `popup` | A menu or popup is open. It blocks all other layers. |
| `textInput` | You are typing in a text field. All other layers are inactive. |

If several active layers contain the keys, the one with the highest `priority` whose condition is true is used.

Conditions can use `selection.any`, `selection.single`, `selection.count`, `viewport.focused`, `viewport.hovered`, `viewport.flying`
and `world.canSave`, for example `selection.any and viewport.focused`.

## Defaults

| Keys | Context | Action |
|---|---|---|
| Ctrl+Z | `global` | `history.undo` |
| Ctrl+Y, Ctrl+Shift+Z | `global` | `history.redo` |
| Ctrl+S | `global` | `world.save` |
| Ctrl+O | `global` | `world.open` |
| Backtick | `global` | `console.toggle` |
| W, E, R | `viewport` | `gizmo.translate`, `gizmo.rotate`, `gizmo.scale` |
| Delete | `viewport`, `hierarchy` | Destroy the selected entity |
