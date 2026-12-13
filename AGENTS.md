# Repository Guidelines

Scope: this file applies to the whole repository.

## Directory Structure

- `FerrumCore/` contains the core runtime library. Public API headers live under `FerrumCore/Public`, implementation details under `FerrumCore/Private`, and tests under `FerrumCore/Tests`.
- `Modules/` contains engine modules. Modules follow the same `Public` and `Private` split used by `FerrumCore`.
- `Modules/Framework/` contains the generic entity runtime, command processing, lifecycle, queries, scheduling, world/collection/snapshot assets, and `Framework::Project`, the settings in a project's `project.json`. Keep engine-independent runtime and asset integration tests in `Modules/Framework/Tests` (`FeFrameworkTests`).
- `Modules/GameFramework/` contains engine-specific components and systems, including transforms, graphics extraction and world streaming services. `GameFramework::Application` owns shared engine startup, execution and teardown; optional layers attach through `GameFramework::ApplicationExtension`. Keep these systems out of Framework; their tests live in `Modules/GameFramework/Tests` (`FeGameFrameworkTests` and the standalone `FeGameFrameworkReflectionLinkTests`).
- `Modules/FerrumCli/` (`FeCli`) contains the `ferrum` command line: the root parser, `run`, the launch options shared by every application, `ProjectDescriptor` and `FerrumCli::Main`, which a project's `main.cpp` calls. `Tools/FerrumCliTools/` (`FeCliTools`, not in shipping builds) adds `editor`, `script`, `mcp`, the asset commands and `--mcp` for every launch command, gives projects without editor code the engine's editor, and builds the engine's own `ferrum.exe` (target `FerrumCli`) for projects without gameplay code. Commands and options are reflected `Cli::Subcommand` types with `Cli::Option`/`Cli::Flag` fields; options that several commands share, or that a project adds to `run` and `editor`, are a `Cli::Extension` marked `Cli::Extends::Of<Command>()`; subcommands name their parser or parent command with `Cli::Parent::Of<T>()`. Launch commands reject unknown options, so declare a new flag that a module reads with `Cli::Check` in `FerrumCli::LaunchOptions`. Tests are `FeCliTests`.
- `Modules/Scripting/` (`FeScripting`, built in shipping too) contains the Luau VM wrapper: sandboxed globals, `require` aliases, coroutine scripts with `wait()`, and marshaling between reflected values and Luau driven by `Rtti::TypeShape`. Its tests are `FeScriptingTests`. Gameplay code never sees the development libraries; those come from `FeDevTools`.
- `Modules/DevTools/` (`FeDevTools`) contains editor and development commands, the undo history and the documents that edit world state, the development Luau API (`Commands::ScriptHost`, every command is a Luau function), the console sink and window, contextual key bindings (`Commands::KeyBindings`), the MCP server for AI agents (`Commands::McpServer`), and the development game client layer (`DevClientExtension`). Editor shortcuts are key bindings, not `ImGui::Shortcut` calls; menus show their keys with `KeyBindings::FindShortcut`. `Modules/Editor/` (`FeEditor`) contains the editor application and its panels. Neither is built when `FE_SHIPPING` is on; their tests are `FeDevToolsTests` and `FeEditorTests`. Editor UI changes world state only by executing commands, never by submitting entity command lists directly.
- `Modules/Graphics/Core/` is the low-level graphics module. Backend-independent public interfaces live in `Public/Graphics/Core`, shared private implementation lives in `Private/Graphics/Core/Common`, and Vulkan-specific implementation lives in `Private/Graphics/Core/Vulkan`.
- `Samples/` contains `GameSample`, a game project without gameplay code. It loads a cooked world of helmets, bunnies and lights and exercises GameFramework extraction, physics and rendering; `fe_add_game_project` builds its `ferrum.exe` into `cmake-build/<preset>/GameSample/<config>`, which runs the game by default and opens the editor with `ferrum editor`. Development executables load the `project.json` that `--project` names, which names the project, its asset directory, the world it opens first and the optional shader directory of its code relative to the file; `--project` is the only directory a game or editor needs. Shipping executables embed their project file and reject `--project`, so they run from the executable and the built artifacts alone. Source depots are never in the project file, because a game's depot can be a checkout of another VCS anywhere on the machine; asset commands take them with `--depot`, and each depot's source root is the directory with a `.ferrum-source-depot-root` marker. Executables in the build tree are run with `--project Samples/<Sample>/project.json`. Its Assets directory contains its own source depot, authored definitions, and cooked artifacts. Build them manually with FerrumCli.
- `Tools/` contains standalone tools such as `AssetBuilder` and `TextureCompressor`. Each product type's compiler in `FindCompiler` declares how it collects and reads inputs besides its asset's source; keep `AssetDepot` and the pipeline free of type-specific checks. Materials depend on the engine material library (`Modules/Graphics/Framework/Assets/MaterialLibrary.asset`), and builds read the built library from the catalog.
- Development machines always have the engine sources. `fe_configure_target` copies a `.ferrum-engine-root` file naming the engine tree an executable was built from next to every development executable, and `Env::GetEngineRoot` reads it; modules register their shader directories relative to it. Shipping builds and development runs with `--shader-packages` read shaders only from the packages in the catalog (`Graphics::LoadShaderAssets` requests them). `GameFramework::Application` never blocks on startup assets: its first frames poll the shader assets and fonts, compile the global pipelines and present cleared frames until the world can run, and a global pipeline that fails to compile ends startup with exit code 1.
- `ThirdParty/` contains vendored dependencies. Avoid style-only churn or broad edits there unless the task is explicitly about that dependency.
- `cmake/` contains project CMake helpers. `cmake-build/` contains generated build trees and should not be edited as source.
- Root files such as `CMakeLists.txt`, `CMakePresets.json`, `.clang-format`, and `.editorconfig` define build and formatting behavior for the repository.

When adding C++ files, add them to the nearest `CMakeLists.txt` source list, usually `PUBLIC_HEADERS`, `COMMON_SOURCES`, backend-specific source groups such as `VULKAN_SOURCES`, or platform-specific groups such as `WINDOWS_SOURCES`.

After adding or removing files, run `configure.bat` from the repository root to regenerate the project files.

Build assets manually with FerrumCli and the existing AssetBuilder pipeline. Do not add asset-building commands or targets to CMake. Entity collections, placements, worlds and snapshots use the normal source-less serialized asset path.

Use random uppercase UUID strings for new reflected types; `python scripts/generate_uuid.py [count]` generates them.

When changing classes that use `FE_RTTI`, run `scripts/codegen.py` to regenerate the RTTI output. The generator also emits module linker anchors in `Reflection.gen.cpp` and public `Reflection.gen.h` headers; call those at application/tool entry points instead of discarding `Rtti::GetType<T>()` results to force linkage.

## Build Troubleshooting

### PowerShell `Path`/`PATH` duplication

On Windows, a Codex or shell process may inherit both `Path` and `PATH` environment entries. PowerShell treats environment variable names case-insensitively, so this duplicate can break environment enumeration and MSBuild tool launches.

Symptoms include:

- `Get-ChildItem Env:` failing with `An item with the same key has already been added.`
- MSBuild failing before compiling with `error MSB6001: Invalid command line switch for "CL.exe"` and an inner exception like `An item with the same key has already been added. Key in dictionary: "Path" Key being added: "PATH"`.

If this happens, clear the duplicate all-caps process variable before invoking CMake or the test binary:

```powershell
[Environment]::SetEnvironmentVariable('PATH', $null, 'Process')
cmake --build cmake-build/windows-debug-msvc --config Debug --target FeCoreTests
```

Use the same one-shot prefix when running tests from that shell:

```powershell
[Environment]::SetEnvironmentVariable('PATH', $null, 'Process')
cmake-build/windows-debug-msvc/Debug/FeCoreTests.exe --gtest_filter=Transform.*
```

This only changes the current process environment. It leaves the normal Windows `Path` entry intact for child tools and does not modify the user's persistent environment.

## Code Style

- Use C++20. The root `CMakeLists.txt` sets `CMAKE_CXX_STANDARD 20`, and `.clang-format` uses `Standard: c++20`.
- Prefer C++20 standard utilities and constraints where they simplify existing code, such as `<bit>`, `std::bit_cast`, `std::is_constant_evaluated`, and concepts/requires clauses instead of SFINAE.
- Format modified C++ sources with `ThirdParty/llvm/clang-format.exe`.
- Follow `.clang-format` for C++ formatting:
  - 4-space indentation, no tabs.
  - 130-column limit.
  - Use Allman-style braces for namespaces, classes, structs, functions, enums, extern blocks, and control statements that require a braced body.
  - `else`, `catch`, and `while` after `do` appear on their own lines.
  - Always declare classes as `struct`. All public fields and functions must be declared before protected and private.
  - Declare type template parameters as `class`, not `typename` except in shader code since HLSL only supports `typename`.
  - Pointer and reference stars bind to the type side, for example `Buffer*` and `BufferInstance*&`.
  - Keep short empty functions/lambdas compact only where the formatter allows it.
  - Preserve intentional empty lines when editing; do not remove them as incidental cleanup.
  - Add two empty lines between adjacent function definitions and between adjacent type definitions. **Never use two empty lines inside function bodies or directly in struct definitions**.
  - For `if`, `else`, `for`, `while`, `do`, and similar control statements, use braces when either the formatted condition or loop header spans multiple physical lines, or the body spans multiple physical lines.
  - Omit braces when both the condition or loop header and the body each occupy one physical line, unless another branch in the same `if`-`else` chain requires braces. Put that statement on the following indented line, not on the same line as the control header.
  - Use braces when the body contains multiple statements or one statement spanning multiple physical lines, including wrapped function calls and nested control statements.
  - Use consistent braces throughout an entire `if`-`else if`-`else` chain: **if any branch requires braces, every branch must use braces**.
  - Keep braces whenever removing them would change scope or lifetime, create a dangling `else`, or otherwise change behavior.
  - Preserve include blocks and sort includes case-sensitively when changing include lists.
- Treat whitespace as part of the code's structure. Keep related statements together, and use one empty line to separate distinct steps within a function, such as validation, setup, the main operation, and cleanup. Do not compress a multi-step function into one uninterrupted block, and do not add blank lines between every statement.
- Keep the existing two-empty-line separation between adjacent function definitions and adjacent type definitions. Apply it consistently to overloads, small helpers, and functions inside unnamed namespaces; do not reduce it to a single empty line when editing nearby code.
- Use blank lines to make changes in control flow and ownership easy to scan. Separate an early-return guard from the work that follows, and separate independently meaningful phases in loops or nested branches. Keep a condition with its body and keep short, tightly related operations on adjacent lines.
- Always use blank lines after `return`, `break` and `continue` and before sequences of variable declarations; except before or after lines containing only braces.
- When a function contains deeply nested logic, prefer extracting a small, purpose-named helper over compressing the code or letting one function become a wall of statements. Keep helpers focused and near their call site when local to the implementation.
- Do not rely on clang-format to add logical spacing: it formats indentation and line layout but cannot infer where the code's conceptual steps should be separated. Preserve intentional blank lines when formatting or editing a file.
- Include order in implementation files follows project headers grouped at the top, as in `Buffer.cpp`. Prefer angle-bracket project includes such as `#include <Graphics/Core/Vulkan/Buffer.h>`.
- Use namespaces in the `FE::...` hierarchy and close nontrivial namespaces with comments, for example `} // namespace FE::Graphics::Vulkan`.
- Keep anonymous helper functions in an unnamed namespace inside the implementation file when they are local to that translation unit.
- Prefer early returns for invalid or empty states.
- Avoid complex multi-line boolean conditions. Use named predicates, separate early-return checks, or focused validation helpers so each condition is easy to read.
- Use existing project diagnostics and helpers instead of ad hoc checks: `FE_Assert`, `FE_AssertDebug`, `FE_DebugBreak`, `VerifyVk`, `FE_PROFILER_ZONE`, `Rtti::AssertCast`, `NativeCast`, and `ImplCast`.
- Keep comments sparse. Use comments for namespace endings, complex intent, or non-obvious behavior rather than restating the code.
- Prefer generated serialization via `FE_RTTI_Serialize()` whenever reflection can express the serialized fields. Write a manual `Serializer` only when generated serialization cannot represent the required contract.
- Reflected field types are resolved by C++ (`Rtti::ResolveType`): types without generated reflection, such as containers and other template instances, get synthesized types. How traversal, copying and the editor see a type is its `Rtti::TypeShape`. A type with a manual `Serializer` that wraps references or other structure must also specialize `Rtti::Shape` next to it, as `IO::Link` and `Input::ActionReference` do; otherwise asset discovery and entity reference remapping cannot see inside it.
- Mark entity component types with `FE_META(Framework::Component())` (or `Component::Transient()`, `Component::RuntimeCompanionOf<T>()`); every world registers them on creation. Do not call `world.Components().Register<T>()` from systems.
- Find asset references with `IO::VisitAssetReferences` and walk nested values with `Rtti::Visit`; do not discover structure by running serialization.
- Avoid unnecessary casts, e.g. most `festd` containers' `size_type` is `uint32_t` so `static_cast<uint32_t>(vec.size())` is redundant.
- Never use `auto` in lambda parameters.
- Always add explicit `public`/`private` keywords for inheritance, even when it is not required.

For example, the early return and inner conditional below have single-line bodies. The outer loop and wrapped call have multi-line bodies and require braces:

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

A multi-line condition requires braces even for a single-line body. Every branch in the same chain then uses braces:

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
else if (artifact.m_assetTypeId == Rtti::GetTypeID<MaterialAsset>())
{
    assetSchemaHash = Serialization::GetSchemaHash<MaterialAsset>();
}
```

## Memory management

Never use `std::unique_ptr` or anything else from the standard library that can allocate memory.
Instead of `operator new` use allocation functions from `Core/Memory/Memory.h`.
All memory allocations in the engine must go through the same entry point to enable tracking, DebugHeap etc.
Classes from `festd` namespace are allowed, e.g. `festd::unique_ptr`, `festd::vector` as they all use engine's global allocator instead of the one provided by the CRT.

Avoid unnecessary temporary memory allocations. Prefer fixed buffers on stack where possible, fixed containers, e.g. `festd::fixed_vector`, `festd::fixed_string`.
In other cases consider using `festd::inline_vector` or `festd::inline_string` unless it is clear that small buffer optimizations would introduce unnecessary overhead
like increasing struct sizes or stack usage without reducing allocations in the most common case.

If the code is not intended to run on a dedicated thread, consider using `Memory::FiberTempAllocator`.
It is a special fiber-local allocator that is fast and doesn't require deallocation. Using it outside of fibers causes undefined behavior.

## Naming Conventions

- Types use PascalCase: `Buffer`, `ResourcePool`, `BufferInstance`.
- Functions and methods use PascalCase: `Create`, `Map`, `Unmap`, `CommitInternal`, `UpdateDebugNames`.
- Data members use an `m_` prefix with lower camel case: `m_device`, `m_name`, `m_instance`, `m_vmaAllocation`.
- Constants and enum values commonly use a `k` prefix: `kBuffer`, `kUndefined`, `kHostRandomAccess`.
- Boolean variables should read as predicates where practical, for example `isTexelBuffer`.
- Local variables use lower camel case: `bufferCI`, `allocationCI`, `bufferInstance`.
- Macros use upper snake case and the project `FE_` prefix where applicable: `FE_RTTI`, `FE_DECLARE_VULKAN_OBJECT_POOL`, `FE_ENABLE_NATIVE_CAST`.
- CMake variables in module lists use upper snake case, for example `PUBLIC_HEADERS`, `COMMON_SOURCES`, and `VULKAN_SOURCES`.

## Class and API Patterns

- Public module headers should expose stable engine-facing interfaces. Backend-specific implementation headers, such as Vulkan resources, belong under `Private`.
- Resource-like Vulkan classes commonly:
  - Derive from the matching common interface.
  - Declare RTTI with `FE_RTTI`.
  - Provide a static `Create` factory using the project allocation or pool pattern.
  - Keep constructors private when creation must go through the factory.
  - Override virtual API methods with `override`.
  - Mark leaf classes with `final`.
  - Use `[[nodiscard]]` on simple getters where ignoring the result is likely a bug.
- Keep Vulkan object ownership explicit. Creation and destruction should flow through the existing device, pool, VMA, and debug-name helpers rather than raw unmanaged calls scattered through unrelated code.
