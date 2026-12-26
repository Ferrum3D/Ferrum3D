# Jobs and fibers

The job system runs small functions on a fixed set of worker threads. Every job runs on a fiber, so it can wait for other
jobs without blocking its thread.

## Dispatching

```cpp
const Rc<WaitGroup> completion = WaitGroup::Create();

Jobs::DispatchForeground(
    [this] {
        BuildVisibleList();
    },
    completion.Get());

completion->Wait();
```

| Function | Threads | Use it for |
|---|---|---|
| `Jobs::DispatchForeground` | All | Work that the current frame needs |
| `Jobs::DispatchBackground` | Background | Work that can span frames: loading, compiling, compression |
| `Jobs::DispatchMainThread` | Main | Window and platform APIs that are tied to the main thread |
| `Jobs::Dispatch` | You choose the affinity and priority | Everything else |

The system has separate foreground and background threads because a running job cannot be interrupted. If long loading jobs
occupied the foreground threads, the frame would have to wait for them. Never put work longer than a fraction of a frame on
the foreground threads.

A functor is moved to the heap and freed after it runs. Capture small values; capture references only when something
guarantees that they outlive the job, usually a `WaitGroup::Wait` in the same scope.

## Waiting

A `WaitGroup` is a counter that is signaled at zero. Create it with the number of jobs that will signal it:

```cpp
const Rc<WaitGroup> completion = WaitGroup::Create(batchCount);
for (uint32_t batchIndex = 0; batchIndex < batchCount; ++batchIndex)
{
    Jobs::DispatchForeground(
        [this, batchIndex] {
            ProcessBatch(batchIndex);
        },
        completion.Get());
}

completion->Wait();
```

`WaitGroup::Wait` suspends the fiber and may only be called in a job. The job may continue on a different thread.

Pass wait groups as *prerequisites* instead of waiting when a job has nothing to do until others complete. It costs neither a
fiber nor its stack:

```cpp
Jobs::DispatchForeground({ loaded, decoded }, [this] { Publish(); }, published.Get());
```

## Graphs

`Jobs::Graph` allocates related jobs together and tracks when all of them have completed. Each `Dispatch` returns a wait
group to use as a prerequisite of later jobs:

```cpp
Jobs::Graph graph;
const Rc<WaitGroup> cull = graph.Dispatch(Env::Name{ "Cull" }, [&] { Cull(); });
graph.Dispatch(Env::Name{ "Sort" }, { cull }, [&] { Sort(); });
graph.Wait();
```

Jobs start as soon as they are dispatched and their prerequisites are signaled; there is no separate submit step. Before the
graph is destroyed call either `Wait`, or `Detach` to let it finish and free itself.

## Threads and priorities

The number of workers is the number of physical cores, or of logical cores on processors with fewer than eight physical
ones, and at least four. Half of them, including the main thread, are foreground workers and the others are background
workers. Jobs with a higher priority start first, and jobs with the same priority start in the order in which they were
dispatched.

`Jobs::FiberAffinityMask::kForegroundWorkers` leaves out the main thread. Use it for long foreground work, so that the main
thread stays available for jobs that only it can run.

## Limits

A fiber has a stack of 512 KiB and there are 160 fibers in total. Each suspended job keeps its fiber. Avoid large local
arrays and deep recursion, and don't start hundreds of jobs that all wait: use prerequisites.

## Starting the system

`Jobs::StartJobSystem` turns the calling thread into the main worker and returns only after `Jobs::StopJobSystem`. Dispatch
the first job before calling it:

```cpp
Jobs::DispatchMainThread([] {
    RunTool();
    Jobs::StopJobSystem();
});
Jobs::StartJobSystem();
```

Applications don't do this themselves; `FerrumCli::Main` does.
