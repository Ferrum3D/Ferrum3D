# Code style

The engine uses C++20. Formatting is defined by `.clang-format` and `.editorconfig`; this page adds what the tools
can't check. `ThirdParty` is exempt.

## Formatting

Format every changed C++ file:

```powershell
ThirdParty/llvm/clang-format.exe -i <file>
```

The most visible rules: 4 spaces, 130 columns, braces on their own line, `*` and `&` next to the type (`Buffer* buffer`), `else` and
`catch` on their own line.

### Braces

Leave out braces when the condition and the body each fit on one line. Use them when either spans several lines, or
the body has several statements. If one branch of an `if`-`else` chain needs braces, all branches get them.

```cpp
if (batch == nullptr)
    return;

for (MeshGroup* group : m_meshGroups)
{
    if (group != nullptr)
        UpdateGroup(group);
}

if (!acceptedChunks.empty())
{
    addDispatch("CullAndCountMeshInstances",
                pipeline,
                acceptedChunks.size());
}
```

A condition over several lines needs braces even for a body of one line:

```cpp
if (artifact.m_buildSettings.GetType() != nullptr
    && artifact.m_buildSettings.GetType()->m_id == artifact.m_assetTypeId)
{
    assetSchemaHash = artifact.m_buildSettings.GetType()->m_serializationSchemaHash;
}
else if (artifact.m_assetTypeId == Rtti::GetTypeID<MeshAsset>())
{
    assetSchemaHash = Serialization::GetSchemaHash<MeshAsset>();
}
```

Never put the body on the line of the condition. Keep braces that are needed for a scope, a lifetime or a dangling `else`.

### Blank lines

Blank lines show structure, and clang-format doesn't add them.

- **Two** between adjacent functions and between adjacent types at namespace scope, including overloads and small helpers in
  unnamed namespaces.
- **One** between member functions inside a type. Never two inside a type or a function body.
- One between the steps of a function: validation, setup, the main operation, cleanup.
- One after `return`, `break` and `continue`, unless only a brace follows.
- One before a sequence of variable declarations, unless only a brace precedes it.
- None between statements that belong together.

Keep existing blank lines when you edit nearby code.

### Includes

Include project headers with angle brackets: `#include <Graphics/Core/Buffer.h>`. In a source file they come first. Keep
the existing blocks and sort each case-sensitively.

## Naming

| Element | Style | Example |
|---|---|---|
| Types, functions | PascalCase | `ResourcePool`, `UpdateDebugNames` |
| Data members | `m_` and camelCase | `m_name` |
| Local variables, parameters | camelCase | `bufferDesc` |
| Constants, enum values | `k` and PascalCase | `kUndefined` |
| Booleans | Read as a statement | `isTexelBuffer`, `hasProgress` |
| Macros | `FE_` and upper case; function-like helpers in PascalCase | `FE_PROFILER_ZONE`, `FE_Assert` |
| Namespaces | `FE::<Module>` | `FE::Graphics::Vulkan` |
| CMake variables | Upper case | `PUBLIC_HEADERS` |

`festd` follows the naming of the standard library, because it replaces it.

## Types

- Declare types with `struct`, public members first, then protected and private. A few older types use `class`; don't
  add more.
- Write `public` or `private` for every base class.
- Mark types without derived types `final`, and overrides `override`.
- Use `[[nodiscard]]` for functions whose result must not be ignored, such as getters and factories.
- Write template type parameters as `class`. HLSL supports only `typename`.

## Functions

- Return early for invalid and empty states.
- Split long or deeply nested functions into helpers with meaningful names, near the place of use. Local helpers go into an unnamed
  namespace in the source file.
- Name parts of a complex condition instead of spreading it over several lines.
- Never use `auto` for lambda parameters.
- Avoid casts that change nothing. The sizes of most `festd` containers are already `uint32_t`.
- Prefer language and library features of C++20 to older techniques: concepts to SFINAE, `std::bit_cast` to `memcpy`.

## Use what exists

| Instead of | Use |
|---|---|
| `new`, `malloc`, `std::vector`, `std::unique_ptr` | [Memory](core/memory.md), [Containers](core/containers-and-strings.md) |
| `assert`, `abort`, `printf` | [Diagnostics](core/diagnostics.md) |
| `std::thread`, `std::mutex` | [Jobs](core/jobs.md), [Threading](core/threading.md) |
| `dynamic_cast` | `Rtti::Cast`, `Rtti::AssertCast`; `NativeCast` and `ImplCast` for graphics backends |
| A hand-written serializer | `FE_RTTI_Serialize()`, see [Serialization](core/serialization.md) |
| Serialization to find references or fields | `IO::VisitAssetReferences`, `Rtti::Visit` |

Standard headers that don't allocate, such as `<atomic>`, `<bit>` and `<concepts>`, are fine.

## Comments

Explain intent and behavior that is not obvious; don't repeat the code. Close long namespaces with a comment:
`} // namespace FE::Graphics`.

Public types and functions have documentation comments, which become the [API reference](../api-reference/index.md):

```cpp
//! @brief Get an asset that is ready, or an empty pointer. Never starts loading.
//!
//! @param assetId The ID of the asset.
//!
//! @return The asset, or an empty pointer if it is not loaded.
```

Use `//!<` after an enum value. See
[Writing documentation](../user-guide/documentation.md#writing-documentation) for links to the guides.
