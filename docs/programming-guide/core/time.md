# Time

| I want to | Use |
|---|---|
| Measure how long something takes | `HighResolutionTimer` |
| See where time goes | `FE_PROFILER_ZONE`, see [Diagnostics](diagnostics.md#profiling) |
| Advance gameplay | The delta time of the world, see [World time](../framework/queries.md#world-time) |
| Show or store a date | `DateTime` with `TZ::UTC` or `TZ::Local` |
| Represent a duration | `TimeSpan` |

```cpp
HighResolutionTimer timer;
timer.Start();
BuildAssets();
timer.Stop();
Logger::LogInfo("Built the assets in {:.1f} ms", timer.GetElapsedMilliseconds());
```

Gameplay code must not read clocks itself: the world can be paused, and simulation runs in fixed steps.

Store and compare dates in UTC and convert to local time only for display. The difference of two dates is a `TimeSpan`, which
can be formatted with a pattern: `{:%M:%S}` prints minutes and seconds.
