# Diagnostics

## Assertions

An assertion documents what the *programmer* guarantees. Bad input, missing files and failed devices are not programming
errors: report them with a result.

| Macro | In release builds | Use it for |
|---|---|---|
| `FE_Assert` | Checked | The default |
| `FE_Verify` | Checked | The same check for an expression with side effects; the name tells readers not to remove it |
| `FE_AssertDebug` | Not evaluated | Checks that are too expensive for release, e.g. in container element access |
| `FE_VerifyDebug` | Evaluated, not checked | Side effects with a check that is too expensive for release |
| `FE_AssertMsg` | Checked | A message with formatted values |

```cpp
FE_Assert(index < m_items.size());
FE_Assert(m_device != nullptr, "Initialize must be called first");
FE_AssertMsg(size <= kMaxSize, "The upload of {} bytes exceeds the limit of {}", size, kMaxSize);
```

The second argument of `FE_Assert` must be a string literal. `FE_DebugBreak` stops in the debugger without a condition.

Don't write your own check-and-abort code. Vulkan calls have `VerifyVk`; checked downcasts have `Rtti::AssertCast`,
`NativeCast` and `ImplCast`.

## Returning errors

| Return | When |
|---|---|
| A module's `ResultCode` | The caller may react to the reason, e.g. `IO::ResultCode` |
| `festd::expected` | There is a value or an error |
| `festd::optional`, a null pointer or an invalid handle | Absence is a normal answer |
| `bool` with an error string | The message is meant for a person, e.g. script and command errors |

Log an error where it is *handled*, not at each level it passes through.

## Logging

```cpp
Logger::LogInfo("Loaded {} in {} ms", path, milliseconds);
Logger::LogError("Failed to open {}: {}", path, IO::GetResultDesc(result));
```

The functions take format strings like `Fmt::Format` and record the source location themselves. Severities are trace, debug,
info, warning, error and critical. Expected conditions are not warnings: whoever reads the log should be able to act on each
one.

To receive messages, derive from `Logger::SinkBase`. The sink registers itself when it is constructed, and messages arrive
from any thread.

## Profiling

Put `FE_PROFILER_ZONE` at the start of functions that do a meaningful amount of work. `FE_PROFILER_ZONE_NAMED` names a block
and `FE_PROFILER_ZONE_TEXT` adds a formatted detail, such as a count. The zones appear in Tracy and compile to nothing
without `TRACY_ENABLE`. Don't put zones in functions that run per element: their cost distorts the result.

GPU timings are described in [Rendering tools](../../user-guide/rendering-tools.md).
