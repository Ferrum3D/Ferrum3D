# Input

Gameplay reads *actions*, such as "move" or "jump", not keys. Actions and their bindings to keys are assets, so controls can
change without code.

| Type | Meaning |
|---|---|
| `Input::Action` | An asset that names an action and defines its value type |
| `Input::MappingTable` | An asset that binds actions to controls |
| `Input::ActionReference` | A field that refers to an action and knows its value type |
| `Input::WorldInputService` | Holds the active tables of a world and publishes one input frame per update |

## Reading input

```cpp
Input::ActionReference<Vector2> m_moveAction; // An authored component field

const auto* input = context.m_world.FindService<Input::WorldInputService>();
const Vector2 move = input->GetFrame().Read(m_moveAction);
```

Missing, inactive and incompatible actions read as zero, so no checks are needed. The value stays the same for the whole
update.

Use values for things that are held, like movement. Use events for things that happen: *Started*, *Triggered*, *Completed*
and *Canceled*. A tap that begins and ends within one frame has a value of zero but still produces its events.

## Contexts

```cpp
const auto gameplay = input.Activate(gameplayTable, 0);
const auto menu = input.Activate(menuTable, 100, true);
// ...
input.Deactivate(menu);
```

`Activate` takes a table, a priority and whether the context is modal. Changes take effect in the next update.

- For each action, the highest-priority context that defines it wins, even while its keys are not pressed. Among equal
  priorities the newer context wins.
- A mapping that *consumes* reserves its keys: lower contexts don't see them.
- A modal context blocks everything below it, also while its table is still loading.

The contexts of a world are usually authored in the configuration of the input service in the world asset.

## Authoring mappings

A mapping connects an action to one or more alternative bindings: a button, an axis of two buttons, a direction of four
buttons, mouse movement, the wheel, or a chord of buttons pressed together. *Sum* adds the alternatives and *Strongest* takes
the largest. A condition is a button that must be held, such as the right mouse button for looking around.

Distinguish rates from displacements:

- Held keys give a rate. Let the binding integrate it over time if the action expects a displacement.
- Mouse movement is already a displacement. Never multiply it by the delta time.

Processing decides when an action triggers: once (the default), continuously, or after holding for some time.

Mistakes in tables are reported when the asset is built, and again when it is first used.

## Time

Register `Framework::WorldTimeService` before `Input::WorldInputService`. With the desktop backend, the time between two polls is the
input clock. Each world must update for each poll; skipping one asserts. A second update for the same poll sees no
new movement or events.

## Extending

Processors and binding types are polymorphic, reflected classes that are stored inside the assets. They must be default
constructible, have their own `FE_RTTI` and not contain mutable state: an asset is shared by all worlds, and timers belong to
each world's resolver.
