# Troubleshooting

## Building

### MSBuild reports MSB6001 or a duplicate key "Path"

The message is similar to `Invalid command line switch for "CL.exe"`, with
`Item has already been added. Key in dictionary: "Path" Key being added: "PATH"`. The shell has inherited the variable twice, as
`Path` and `PATH`. This happens in shells that are started by some tools and AI agents. `Get-ChildItem Env:` fails as well.

Remove the duplicate for the current shell and build again:

```powershell
[Environment]::SetEnvironmentVariable('PATH', $null, 'Process')
```

Do this only if you see the error. In a shell without the duplicate it removes the only `Path`, and no program is found
until you open a new shell.

### MSBuild rejects options in Git Bash

Git Bash turns options such as `/m` into paths. Write them with a dash: `cmake --build <directory> -- -m`.

### A new file is not compiled

Add it to `CMakeLists.txt` and run `configure.bat`, see [Codegen and build files](../programming-guide/codegen.md).

### codegen.py can't find compile_commands.json

Run `configure.bat` first. It creates the build tree that codegen reads.

### Unresolved symbols, or a new field is missing in the editor or in files

Run `python scripts/codegen.py` after each change to a reflected type.

## Running

### Unknown option

Options must follow the command: `ferrum editor --project ...`. See `ferrum <command> --help`.

### The window stays empty

Look at the log. Usually the assets were not built, or a [depot of the engine](assets.md#building-everything) is missing in
the catalog.

### An asset fails to load after a code change

Its type has changed. [Build the assets](assets.md) again.

### A type is not found at runtime

The `main` function doesn't call the linker anchor of the module or of one that links it, or codegen was not run after the linked
modules changed. See [Linker anchors](../programming-guide/codegen.md#linker-anchors).

### Pipelines or shaders behave strangely

Close the program and delete `ShaderCache/` next to the executable.

### Rendering errors or device loss

Run with `--api-validation`, and then with `--gpu-validation`.

## Assets

### A change is not built

Run `ferrum build --all`, or `ferrum serve --full-scan`. If that doesn't help, delete `.ferrum-build` in the output directory.

## Documentation

### docs.bat reports that a guide page doesn't exist

A comment in a header refers to it with `@guide`. Correct the path in the comment.

### Port 8000 is in use

Choose another one: `docs.bat serve --port 8001`.
