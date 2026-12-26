# Repository Guidelines

Scope: the whole repository.

## Documentation

The documentation is in `docs/` as Markdown. Read the pages for the area you work on **before** you change code. This file lists only
the rules that always apply; where it is brief, the linked page is authoritative.

| Task | Read |
|---|---|
| Find the module for new code | [architecture.md](docs/programming-guide/architecture.md) |
| Write any C++ | [code-style.md](docs/programming-guide/code-style.md) |
| Add files or reflected types | [codegen.md](docs/programming-guide/codegen.md) |
| Run or write tests | [testing.md](docs/programming-guide/testing.md) |
| Choose allocators, containers, locks, jobs, I/O | [core/](docs/programming-guide/core/index.md) |
| Reflection, serialization | [reflection.md](docs/programming-guide/core/reflection.md), [serialization.md](docs/programming-guide/core/serialization.md) |
| Entities, components, systems, worlds, input | [framework/](docs/programming-guide/framework/index.md) |
| Application, transforms, physics, graphics components | [game-framework/](docs/programming-guide/game-framework/index.md) |
| Rendering, shaders, materials | [graphics/](docs/programming-guide/graphics/core.md) |
| Editor, commands, scripts, key bindings, MCP | [devtools.md](docs/programming-guide/devtools.md), [editor.md](docs/programming-guide/editor.md), [scripting.md](docs/programming-guide/scripting.md) |
| `ferrum` commands and options | [command-line.md](docs/programming-guide/command-line.md) |
| Asset types and compilers | [assets.md](docs/programming-guide/assets.md) |
| Build, run, make assets | [building.md](docs/user-guide/building.md), [running.md](docs/user-guide/running.md), [user assets.md](docs/user-guide/assets.md) |
| A build or start fails | [troubleshooting.md](docs/user-guide/troubleshooting.md) |

For the exact contract of a function read the comments in the public header. They are the source of the API reference.

### Keep it current

- Change the documentation in the same change as the behavior it describes. Fix outdated statements that you find.
- Give new public types and functions a `//! @brief` comment.
- Don't add READMEs or notes elsewhere in the repository; add to `docs/` and to `nav` in `mkdocs.yml`.
- Run `docs.bat build` after editing `docs/` or header comments. It fails on broken links.
- How to write and link pages: [documentation.md](docs/user-guide/documentation.md#writing-documentation).

## Workflow

1. After adding, moving or removing C++ files, update the closest `CMakeLists.txt` and run `configure.bat`.
2. After changing reflected types (`FE_RTTI`, `FE_META`, their fields) or `.gpudb` files, run `python scripts/codegen.py`. Never edit
   `*.gen.*` files.
3. Format changed C++ files with `ThirdParty/llvm/clang-format.exe`.
4. Build and run the tests of the changed module and of the modules that depend on it:

```powershell
cmake --build cmake-build/windows-debug-msvc --config Debug --target FeCoreTests
cmake-build/windows-debug-msvc/Debug/FeCoreTests.exe --gtest_filter=Transform.*
```

- Get UUIDs for new reflected types from `python scripts/generate_uuid.py [count]`. Never copy one.
- Build assets with `ferrum build`. Don't add asset building to CMake.
- Don't edit `cmake-build/`. Change `ThirdParty/` only if the task is about that dependency.

## Rules that are easy to break

### Memory and libraries

- Never use anything from the standard library that can allocate, including `std::unique_ptr`, `std::vector`, `std::string` and
  `std::function`. Use `festd`, and `Core/Memory/Memory.h` instead of `new`.
- Avoid temporary heap allocations: prefer `festd::fixed_vector`, `festd::inline_vector`, or `Memory::FiberTempAllocator` inside
  jobs.
- Use `Threading` and the job system, not `std::thread` or `std::mutex`. Never hold a `Threading::Mutex` or `SpinLock` across a
  wait in a job.
- Use `FE_Assert`, `FE_AssertDebug`, `VerifyVk`, `FE_PROFILER_ZONE` and `Rtti::AssertCast` instead of ad hoc checks.

### Style that clang-format doesn't fix

- Declare types with `struct`, public members first. Write `public` or `private` for base classes.
- Template type parameters are `class`; in HLSL they are `typename`.
- Two blank lines between functions and between types at namespace scope. One between member functions. Never two inside a function
  or type.
- A blank line after `return`, `break` and `continue`, before a sequence of declarations, and between the steps of a function.
  Not next to a line with only a brace.
- No braces if condition and body are one line each. Braces if either spans several lines. If one branch of a chain has
  braces, all have them.
- No `auto` in lambda parameters. No redundant casts: `festd` sizes are already `uint32_t`.
- Members `m_camelCase`, constants and enum values `kPascalCase`, functions and types `PascalCase`.
- Comments explain what the code doesn't show.

### Architecture

- `Modules/Framework` must not depend on transforms, graphics or other engine systems. Those belong in `Modules/GameFramework`.
- Editor UI, tools and scripts change worlds only through commands, never by submitting entity command lists. Shortcuts are key
  bindings, not `ImGui::Shortcut`.
- Mark components with `FE_META(Framework::Component())`. Never call `world.Components().Register<T>()` from a system.
- Prefer `FE_RTTI_Serialize()` to a manual `Serializer`. A type with a manual one that contains references also needs an
  `Rtti::Shape` specialization.
- Find asset references with `IO::VisitAssetReferences` and nested values with `Rtti::Visit`, not by running serialization.
- Call the generated `CallLinkerAnchor_*` functions only at the start of `main`, one for each directly linked module that no other
  one links. Never call them in libraries or tests.
- Declare every flag that a module reads with `Cli::Check` in `FerrumCli::LaunchOptions`.
- Keep `AssetDepot` and the asset pipeline free of checks for particular asset types; those belong to the type's compiler.
- Don't block on assets during application startup.
