# Programming guide

This guide explains how to work on the engine and on games that use it: which part to choose for a task, the rules that code must
follow, and the reasons behind them. For the exact functions of a class see the [API reference](../api-reference/index.md). For
running and operating the tools see the [user guide](../user-guide/index.md).

## Start here

1. [Architecture](architecture.md): the modules and where new code belongs
2. [Code style](code-style.md): formatting, naming and patterns
3. [Codegen and build files](codegen.md): what to run after adding files or reflected types
4. [Testing](testing.md): which tests to run

## Common questions

| Question | Answer |
|---|---|
| Which mutex do I need? | [Choosing a lock](core/threading.md#choosing-a-lock) |
| How do I run something in parallel? | [Jobs](core/jobs.md) |
| Which container or allocator should I use? | [Containers](core/containers-and-strings.md), [Memory](core/memory.md) |
| How do I create a component or a system? | [Framework](framework/index.md#adding-gameplay) |
| How do I save my type, or show it in the editor? | [Reflection](core/reflection.md), [Serialization](core/serialization.md) |
| How do I load an asset? | [Asset manager](core/asset-manager.md) |
| How do I add an asset type? | [Asset pipeline](assets.md#adding-an-asset-type) |
| How do I add a render pass? | [Frame graph](graphics/core.md#frame-graph), [Renderer](graphics/renderer.md#adding-a-feature) |
| How do I write a material? | [Materials and shaders](graphics/materials.md) |
| How do I add an editor or console command? | [DevTools](devtools.md#writing-a-command) |
| How do I add a command line option? | [Command line](command-line.md#adding-options-to-existing-commands) |

## Writing documentation

Update these pages in the same change as the code they describe. What belongs where, and how to link between the parts, is
explained in [Documentation](../user-guide/documentation.md#writing-documentation).
