# Editor

`FeEditor` contains `Editor::Application`, which derives from `GameFramework::Application`, and its panels. How to use the editor is
described in the [user guide](../user-guide/editor.md). It is not built in shipping configurations.

## Extending the editor for a project

Put editor code into its own library and name it with `EDITOR_DIRECTORY`, see
[Projects](../user-guide/projects.md#adding-editor-code). Derive from `Editor::Application` and override
`DrawGameEditorMenu` and `DrawGameEditorWindows`. Without such a library, projects use the engine's editor unchanged.

Windows display state and execute [commands](devtools.md#writing-a-command) to change it. ImGui code that writes to a component
directly breaks undo and change tracking.

## The inspector

The inspector draws any reflected component by its [shape](core/reflection.md#shapes). A new component needs no editor code. Improve
it with the attributes from `Core/RTTI/EditorAttributes.h`:

| Attribute | Effect |
|---|---|
| `Editor::Range`, `Editor::Speed` | Limits, drag speed |
| `Editor::Units`, `Editor::Degrees` | Unit label; degrees for a value in radians |
| `Editor::Color`, `Editor::Temperature` | Color controls |
| `Editor::Segmented` | Buttons for an enum |
| `Editor::Tooltip`, `Editor::Icon`, `Rtti::DisplayName` | Texts and icons |
| `Editor::Inline`, `Editor::NoInline` | Draw the fields of a struct at the level of its parent, or don't |
| `Editor::ReadOnly`, `Rtti::Hidden` | Not editable, not visible |

The only visible field of a struct is drawn in place of the struct, unless `NoInline` is set.

### Property drawers

For a special control, register a drawer with `Editor::RegisterPropertyDrawer`, either for a type or for an
attribute. A drawer reports a new value with `PropertyContext::Assign`; the inspector turns it into a `component.set` command.

## Icons and styling

Icons are string literals in `Core/Utils/Icons.h`, so they can be joined with text: `FE_ICON_COD_FOLDER_OPENED " Open..."`. Colors
and sizes come from the theme in `Framework/UI/Theme.h`, which scales with the display. Don't hard-code pixel sizes.

The fonts are assets in `Modules/GameFramework/Assets/Fonts`: Inter, JetBrains Mono, and the Nerd Fonts symbols that are merged into
both. If the catalog doesn't contain them, the default font of ImGui is used and a warning is logged. Import another font with
`ferrum import --asset <file>.ttf`.

## The editor world

- The editor opens worlds paused. Systems, services, transforms and rendering run, but fixed steps don't, and
  `m_deltaSeconds` is zero.
- Tools that move while the world is paused use `m_unpausedDeltaSeconds`.
- The editor camera is in a transient registry, which is excluded from snapshots and saving.
- Gizmos are drawn with `Graphics::DebugDraw`. Picking reads the visibility buffer: `Editor::SelectionSystem` publishes IDs that are
  read back later and resolved with the data of the frame that was picked.
