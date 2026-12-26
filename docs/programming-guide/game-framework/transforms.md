# Transforms

| Component | Contents | Who writes it |
|---|---|---|
| `GameFramework::TransformComponent` | Translation, rotation and uniform scale relative to the parent | Authors and gameplay |
| `GameFramework::NonUniformScaleComponent` | Optional scale per axis, applied first | Authors and gameplay |
| `GameFramework::WorldTransformComponent` | The resulting world matrix | `TransformationSystem` only |
| `GameFramework::DynamicTagComponent` | Marks an entity that moves at runtime | Authors |

`WorldTransformComponent` is added automatically wherever there is a `TransformComponent`, and is never saved.

## Using transforms

- **Change** `TransformComponent` through a writing query term or a replacement command. The world transforms of the entity and
  its descendants follow in the `Transformation` phase of the same update.
- **Read** `WorldTransformComponent` in a phase after `Transformation`. Before it, the value is from the previous update.
- **Tag** entities that you move with `DynamicTagComponent`. The renderer treats the others as static and may keep data derived
  from their position, such as shadow pages. Dynamic physics bodies don't need the tag.

The composition uses row vectors, see [Math](../core/math.md#conventions):

```text
world = Scale(NonUniformScale) * Matrix(TransformComponent) * parentWorld
```

Only the *direct* parent counts. If it has no transform, the child is a transform root, even when an entity higher up has
one.

`TransformationSystem` visits only changed parts of the hierarchy, level by level and in parallel. A static world costs almost
nothing.

## Reparenting

`SetParent` keeps the world transform and computes a new local one. That is not always possible. The command list is rejected
when:

- the result has shear, or a non-uniform scale and the entity has no `NonUniformScaleComponent`;
- the new parent's transform can't be inverted.

Use `ReparentMode::kPreserveLocal` to keep the local values instead.

## In assets

The transform of a placement is a `TransformComponent` on its root. Framework itself knows nothing about transforms.
