# Codegen and build files

## What to run after a change

| Change | Run |
|---|---|
| Added, moved or removed a source file | `configure.bat` |
| Changed anything reflected: `FE_RTTI`, `FE_META`, fields, enums | `python scripts/codegen.py` |
| Changed a `.gpudb` file | `python scripts/codegen.py` |
| Added a reflected type in a new header | Both, `configure.bat` first |
| Changed the modules that a module links | Both, `configure.bat` first |

Commit the generated `*.gen.h` and `*.gen.cpp` files together with the change. Never edit them.

## Adding source files

Add the file to the closest `CMakeLists.txt`, usually to one of these lists:

| List | Files |
|---|---|
| `PUBLIC_HEADERS` | Headers under `Public` |
| `COMMON_SOURCES` | Sources and private headers for all platforms |
| `WINDOWS_SOURCES` | Platform-specific files |
| `VULKAN_SOURCES` | Vulkan backend files |

The gameplay and editor libraries of projects find their files themselves, but still need `configure.bat` to notice new ones.

`configure.bat` configures the Visual Studio and the codegen build trees and copies `compile_commands.json` to the repository root
for clangd.

Don't add asset building to CMake. Assets are built with `ferrum`, see [Building assets](../user-guide/assets.md).

## Running codegen

Codegen parses the headers with Clang and needs Python with the packages from `scripts/requirements.txt`:

```powershell
python -m pip install -r scripts/requirements.txt
```

It reads the compile commands of the `windows-codegen` build tree, so run `configure.bat` once before the first use.

Reflected types have a UUID. Generate new ones, in upper case, with:

```powershell
python scripts/generate_uuid.py 3
```

If two types have the same UUID, codegen reports both names and stops. Usually a type was copied together with its UUID.

A new module must be added to `REFLECTION_PROJECTS` in `scripts/codegen.py`.

## Linker anchors

The engine is linked from static libraries. The linker drops object files that nothing refers to, and with them the registration
of types that are only created through reflection.

Codegen therefore writes a function `CallLinkerAnchor_<Module>` for every module, which refers to its generated file. The function
also calls the anchors of the modules that the module links, so one call keeps the types of all modules below it. Codegen takes
these dependencies from the compile commands, that is, from `target_link_libraries`.

Only `main` calls anchors, before any other code. It calls the anchor of each module that the executable links directly, except
modules that another of them already links:

```cpp
#include <GameSample/Reflection.gen.h>

#if FE_DEVELOPMENT
#    include <FerrumCliTools/Reflection.gen.h>
#endif

int main(const int argc, const char** argv)
{
    FE::CallLinkerAnchor_GameSample();
#if FE_DEVELOPMENT
    FE::CallLinkerAnchor_FerrumCliTools();
#endif

    // ...
}
```

A test executable with reflected types of its own has an anchor too, such as `CallLinkerAnchor_FrameworkTests`, and calls only that
one. Never call anchors in libraries or in single tests, and don't write `(void)Rtti::GetType<T>()` to force linking.
