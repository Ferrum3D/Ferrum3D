# Math

## Conventions

These rules hold in C++ and in shaders:

| Topic | Convention |
|---|---|
| Handedness | Left-handed: +X right, +Y up, +Z forward |
| Vectors | Row vectors, multiplied from the left |
| Units | Meters, kilograms, seconds, radians |
| Depth | Reversed: 1 at the near plane, 0 far away |
| Clip space | Depth in `[0, w]` |

Because vectors are rows, matrix products read from left to right in the order in which they are applied:

```cpp
const Matrix4x4 localToClip = localToWorld * worldToView * viewToClip;
```

**Quaternion products read the other way.** `a * b` rotates by `b` first and then by `a`, as is usual for quaternions.
Be careful when you translate a formula between the two.

Editor fields marked with `Editor::Degrees` show degrees, but the stored value is in radians. Luau's `euler` function
takes degrees.

## Choosing a type

| Type | When |
|---|---|
| `Vector3`, `Vector4`, `Quaternion` | Calculations; stored in SIMD registers and aligned to 16 bytes |
| `PackedVector3F` | Storage in files and in buffers shared with the GPU; 12 bytes |
| `Transform` | Object placement: translation, rotation and uniform scale |
| `Matrix4x4` | Projection, and transforms with shear or non-uniform scale |
| `Matrix3x4` | Compact affine transforms, e.g. for the GPU |
| `Aabb`, `Obb`, `Sphere`, `Frustum` | Bounds and culling |

Prefer `Transform` to a matrix where a uniform scale is enough. It is smaller, it can be inverted without loss of precision
and can be interpolated. `Transform::FromMatrix` asserts when the matrix has shear or a non-uniform scale; call
`Math::DecomposeTransform` when that is possible input.

Math functions are free functions in the `Math` namespace, not members: `Math::Dot(a, b)`, `Math::Normalize(v)`.
Pass vectors, quaternions and transforms by value, and matrices by constant reference.

## Default values

Default constructors of math types don't initialize them, so that arrays are cheap. Name the value you want:
`Vector3::kZero`, `Quaternion::kIdentity`, `Transform::Identity()`.

## Inverting matrices

Use `Math::InvertTransform` for affine matrices and `Math::Invert` for the rest, such as projections. Keep an inverse that is
already known, e.g. from the view, instead of computing it again.

## UUIDs and random numbers

`Uuid::Random` creates identifiers for types, assets and entities from the operating system's random source. Don't use
it in inner loops. The generators in `Core/Math/Random.h` are fast and repeatable for simulation and sampling, but unsuitable
for identifiers.
