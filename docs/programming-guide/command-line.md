# Command line

`ferrum` is one command line for games, the editor and asset tools. The available options are listed in
[Running games and the editor](../user-guide/running.md). This page explains how to extend it.

| Library | Contents |
|---|---|
| `Cli` in Core | The parser, which works from reflected types |
| `FeCli` (`Modules/FerrumCli`) | `run`, the shared launch options, `FerrumCli::ProjectDescriptor` and `FerrumCli::Main` |
| `FeCliTools` (`Tools/FerrumCliTools`) | Development commands: `editor`, `script`, `mcp` and assets. Not in shipping builds. |

## Adding a command

```cpp
struct FE_META(Cli::Parent::Of<FerrumCli::CommandLine>() + Cli::Description("Print statistics of a catalog")) CatalogStats final
    : public FerrumCli::Command
{
    FE_RTTI("<UUID>");
    FE_RTTI_Reflect();

    FE_META(Cli::Description("Artifact output directory") + Cli::ValueName("directory"))
    Cli::Option m_output;
    FE_META(Cli::Description("Include every asset"))
    Cli::Flag m_verbose;

    [[nodiscard]] int32_t Execute(const FerrumCli::ProjectDescriptor& project) const override;
};
```

Run [codegen](codegen.md). The names come from the types and fields: `catalog-stats`, `--output`, `--verbose`. Set others with
`Cli::Name`. The return value of `Execute` is the exit code of the process.

`Cli::Parent` names the parser or another command. That is how `ferrum script run` is nested.

## Adding options to existing commands

Derive from `Cli::Extension` and mark the type with `Cli::Extends::Of<T>()`. The options are added to the command `T` and to all
commands derived from it:

- `FerrumCli::Command` is the base of all commands.
- `FerrumCli::Launch` is the base of the commands that start an application: `run`, `editor` and `script run`.

A project adds its own options this way, and reads them in `CreateGame` from the `FerrumCli::LaunchContext`.

Commands reject options they don't know. A flag that an engine module reads with `Cli::Check` must therefore be declared in
`FerrumCli::LaunchOptions`.

## Launch layers

`FerrumCli::LaunchLayer` attaches optional parts to every started application. `FerrumCli::LinkTools` registers the layer of the
development tools. A shipping executable doesn't call it and therefore has none.
