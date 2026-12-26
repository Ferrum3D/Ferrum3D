# Editor

```powershell
cmake-build/windows-debug-msvc/GameSample/Debug/ferrum.exe editor --project Samples/GameSample/project.json
```

The editor opens the world of the project, paused: cameras, transforms and rendering work, physics and gameplay don't run.

## Windows

| Window | Contents |
|---|---|
| World | The hierarchy of entities. Right-click to create or destroy one. |
| Entity | Name, activation and components of the selected entity |
| Main Viewport | The scene |
| Asset Browser | The assets of the project. Double-click a world to open it. |
| Services | Settings of world services, such as the sun and sky |
| Console | Log and [Luau input](scripting.md) |
| History | The recorded edits |
| Rendering | [Debug modes, options and statistics](rendering-tools.md) |

The last three are opened from the **Window** menu. Windows can be docked, or dragged out of the main window.

## Navigating and selecting

| Input | Action |
|---|---|
| Hold the right mouse button | Look around |
| … with W, A, S, D | Fly |
| … with E, Q | Up, down |
| … with Shift | Faster |
| Click on geometry | Select |
| W, E, R | Move, rotate, scale |
| Delete | Destroy the selected entity |
| Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z | Undo, redo |
| Ctrl+S, Ctrl+O | Save, open a world |

All shortcuts [can be changed](key-bindings.md).

## Editing components

Changes are visible immediately, and each can be undone. Dragging a value is one step.

- A highlighted label means that the value differs from its default. Right-click the label to reset it.
- Rotations are shown as yaw, pitch and roll in degrees.
- Fields that change at runtime are read-only, and so are services whose settings can't change while they run.

## Saving

**File > Save** writes the world into its `.asset` file and builds it. An asterisk in the window title marks unsaved changes.

- Saving isn't possible while assets of the world are still loading.
- Entities that belong to a placed collection are read-only. Edit the collection instead.
- Changes in the Rendering window are not part of the world and are not saved.

Assets that change on disk are reloaded, so [`ferrum serve`](assets.md#while-you-work) goes well with the editor.
