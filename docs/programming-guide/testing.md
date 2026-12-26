# Testing

Tests use GoogleTest. Each module has its own executable.

| Executable | Covers | Directory |
|---|---|---|
| `FeCoreTests` | Core | `FerrumCore/Tests` |
| `FeFrameworkTests` | Entity runtime, input, building and loading assets, without a graphics device | `Modules/Framework/Tests` |
| `FeGameFrameworkTests` | Engine components and systems, physics, streaming | `Modules/GameFramework/Tests` |
| `FeGameFrameworkReflectionLinkTests` | Linker anchors keep reflected types | `Modules/GameFramework/Tests` |
| `FeGraphicsTests` | Renderer, shaders, materials | `Modules/Graphics/Framework/Tests` |
| `FeScriptingTests` | Luau | `Modules/Scripting/Tests` |
| `FeDevToolsTests` | Commands, history, scripts, MCP | `Modules/DevTools/Tests` |
| `FeEditorTests` | Editor | `Modules/Editor/Tests` |
| `FeCliTests` | Command line | `Modules/FerrumCli/Tests` |

## Building and running

```powershell
cmake --build cmake-build/windows-debug-msvc --config Debug --target FeCoreTests
```

```powershell
cmake-build/windows-debug-msvc/Debug/FeCoreTests.exe --gtest_filter=Transform.*
```

Run tests from the repository root. Run the tests of the module you changed and of the modules that depend on it.

`GTEST_TOTAL_SHARDS` and `GTEST_SHARD_INDEX` split a slow suite over several processes.

## Writing tests

- `main` of each test executable changes the working directory to `TestFiles` next to the executable. Write temporary files
  there: use relative paths, or `IO::GetAbsolutePath` if the test needs an absolute one.
  Keep directory names short: staging paths of the asset builder come close to the 260 characters that Windows allows.
- Test behavior through public headers. Put a test into the lowest module that can express it.
- Job system features need a running job system; follow the fixtures in the module's tests.
- Reflected types for tests go into the test directory's own headers and codegen project, so that they don't get into the
  engine.
- Benchmarks are tests with the prefix `DISABLED_`. They report times and don't assert them, because results depend on
  the machine.

To test the whole application, run it for a limited number of frames:

```powershell
cmake-build/windows-debug-msvc/GameSample/Debug/ferrum.exe --project Samples/GameSample/project.json --frames 120 --api-validation --ecs-validation
```
