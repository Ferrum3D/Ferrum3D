# Files and streams

## Choosing an API

| I want to | Use |
|---|---|
| Read cooked data of an asset | [Asset manager](asset-manager.md); never open its files yourself |
| Read large data without blocking, or many files at once | `IO::Async::Read` |
| Read or write a file in a tool, or at startup | `IO::FileStream`, `IO::File` |
| Read or write an authored `.asset` file | `IO::LoadAssetDefinition`, `IO::SaveAssetDefinition` |
| Serialize to or from memory | The streams in `Core/IO/MemoryStream.h` |
| Talk to another process | `IO::Pipe`, `IO::PipeServer` |
| React to file changes | `IO::DirectoryWatcher`, `IO::ChangeJournal` |

`IO::FileStream` blocks the thread. In a frame, use asynchronous reads or a background job.

## Paths

`IO::Path` owns a path and `IO::PathView` refers to one. Use them instead of strings, so that joining and comparing follow
the rules of the platform:

```cpp
const IO::Path file = IO::Directory::GetExecutableDirectory() / "editor-keybindings.luau";
if (!IO::File::Exists(file))
    return;
```

Paths use forward slashes in assets, logs and messages. Compare paths with the functions in `Core/IO/Path.h`, because
whether case matters depends on the platform.

## Streams

`IO::IStream` is the interface of everything that can be read or written in sequence. `IO::FileStream::Open` returns
`festd::expected`:

```cpp
const auto file = IO::FileStream::Open(path, IO::OpenMode::kReadOnly);
if (!file)
{
    Logger::LogError("Failed to open {}: {}", path, IO::GetResultDesc(file.error()));
    return false;
}

const uint64_t size = (*file)->Length();
```

Reads can return fewer bytes than requested; check the returned size. Writes are buffered and are written out by
`FlushWrites`, `Close` and the destructor. To replace a file that must never be seen half-written, write a temporary file
next to it and call `IO::File::Replace`.

## Asynchronous reads

Collect the ranges of one file in an `IO::Async::Batch` and submit it. The wait group is signaled after all data has been
read and decompressed:

- The destination memory must stay valid until then.
- Ask the returned controller for the result. A finished batch is not necessarily a successful one.
- A completion callback runs on the I/O thread before the wait group is signaled. Keep it short and dispatch a job for real
  work.
- Decompression runs on background jobs.
- Waiting batches start in the order of their `IO::Priority`, and in the order of submission if it is the same. A batch that has
  started is not interrupted.

## Pipes

`IO::PipeServer` accepts connections by name and `IO::Pipe` transfers bytes. Reads and writes accept a timeout, and
`Shutdown` wakes a thread that is blocked in one, which is how a thread that serves a pipe is stopped. They block the
thread, so give them a [dedicated thread](threading.md#dedicated-threads).

## Compression

`Compression::Compressor` and `Compression::Decompressor` support Deflate and Zstd. Prefer Zstd, which is faster at a similar
size. Asset data is compressed by the asset builder and decompressed by asynchronous reads.
