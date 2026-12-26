# Threading

Most parallel work belongs in [jobs](jobs.md). This page covers what jobs share: locks, events and, rarely, threads.

## Choosing a lock

The engine runs jobs on fibers. When a fiber blocks its thread, the thread cannot run any other job in the meantime, so the
right lock depends on where the code runs and how long the lock is held.

| Lock | Waits by | Use it for |
|---|---|---|
| `Threading::SpinLock` | Spinning | A few instructions, such as pushing to a list |
| `Threading::SharedSpinLock` | Spinning | The same, when most accesses only read |
| `Threading::FiberMutex` | Suspending the job, so that the thread runs others | Longer work inside jobs, or a section that waits for other jobs |
| `Threading::Mutex` | Blocking the thread | Code on dedicated threads, code shared with threads outside the job system, or waiting on a condition variable |

In short: in a job use `Threading::FiberMutex`, on a dedicated thread use `Threading::Mutex`, and use a spin lock when the
critical section is so short that suspending would cost more than waiting.

All locks work with the standard guards:

```cpp
Threading::FiberMutex m_mutex;

void Cache::Insert(const Key key, const Value value)
{
    const std::lock_guard lock{ m_mutex };
    m_values.emplace(key, value);
}
```

### Rules

- Never wait while holding a spin lock or a `Threading::Mutex` in a job: no `WaitGroup::Wait`, no file access, no other
  mutex. The job can resume on another thread, and a `Threading::Mutex` must be unlocked by the thread that locked it. Only
  `Threading::FiberMutex` may be held across a wait.
- `Threading::FiberMutex` works only in jobs. It is not recursive. Waiting jobs get it in the order in which they arrived.
- Don't rely on recursive locking of any type.
- Prefer designs without locks: give each job its own output range and combine the results after a `WaitGroup`.

## Signals between threads

| Type | Use it for |
|---|---|
| `WaitGroup` | Waiting for jobs, in jobs, see [Jobs](jobs.md#waiting) |
| `Threading::Event` | Waking a dedicated thread |
| `Threading::Semaphore` | Counting available items or slots across threads |
| `Threading::ConditionVariable` | Waiting on a dedicated thread until a condition that a `Threading::Mutex` protects holds |

All except `WaitGroup` block the thread, so keep them out of jobs. A condition variable can wake without a reason. Pass a
predicate, or check the condition in a loop:

```cpp
std::unique_lock lock{ m_mutex };
m_condition.Wait(lock, [this] {
    return m_isStopping || !m_queue.empty();
});
```

## Dedicated threads

Start a `Threading::Thread` only for work that spends its time blocked in the operating system, such as serving a pipe or
waiting for file changes. Everything else is a job. The destructor of a thread waits until its function returns, so ask the
function to stop first. A running thread object can be moved.

Code on such a thread must not use `Memory::FiberTempAllocator`, `Threading::FiberMutex` or `WaitGroup::Wait`. It can
dispatch jobs and signal wait groups.

## Thread-local data

A job can continue on another thread after it waits. Don't keep the address of a `thread_local` variable, or the current
thread's ID, across a wait.
