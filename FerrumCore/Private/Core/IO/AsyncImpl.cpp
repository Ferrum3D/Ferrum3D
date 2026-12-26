#include <Core/IO/AsyncImpl.h>
#include <Core/IO/Platform/PlatformFile.h>
#include <Core/Jobs/JobGraph.h>
#include <Core/Jobs/JobNode.h>
#include <Core/Logging/Trace.h>
#include <Core/Memory/Memory.h>

#if FE_PLATFORM_WINDOWS
#    include <Core/IO/Platform/Windows/OverlappedAsyncIOBackend.h>
#endif
#include <Core/IO/DefaultAsyncIOBackend.h>

namespace FE::IO::Async
{
    namespace
    {
        constexpr size_t kStagingHeapSize = 256 * 1024 * 1024;

        //! The rest stay in the queue, where priorities still apply to them.
        constexpr uint32_t kMaxRunningOperations = 256;


        bool IsRangeWithinLimit(const size_t offset, const size_t byteSize, const size_t limit)
        {
            if (offset > limit)
                return false;

            return byteSize <= limit - offset;
        }


        void SetOperationResult(const Operation* operation, const ResultCode result)
        {
            if (result == ResultCode::kSuccess)
                return;

            auto expected = ResultCode::kSuccess;
            operation->m_controller->m_lastResult.compare_exchange_strong(expected, result, std::memory_order_acq_rel);
        }


        void CompleteOperationWork(Operation* operation)
        {
            const uint32_t previousValue = operation->m_pendingWork.fetch_sub(1, std::memory_order_acq_rel);
            FE_Assert(previousValue > 0, "Async operation pending work underflow");
        }

        SchedulerImpl* GScheduler;
    } // namespace


    void Internal::Init(std::pmr::memory_resource* allocator)
    {
        FE_Assert(GScheduler == nullptr, "AsyncIO already initialized");
        GScheduler = Memory::New<SchedulerImpl>(allocator);
    }


    void Internal::Shutdown()
    {
        FE_Assert(GScheduler != nullptr, "AsyncIO not initialized");
        GScheduler->~SchedulerImpl();
        GScheduler = nullptr;
    }


    SchedulerImpl& SchedulerImpl::Get()
    {
        return *GScheduler;
    }


    Rc<IController> Read(Batch&& batch, const Priority priority)
    {
        return GScheduler->Read(std::move(batch), priority);
    }


    Rc<IController> Read(const Batch& batch, const Priority priority)
    {
        return GScheduler->Read(batch, priority);
    }


    void Batch::SetSource(const ResolvedDataSource& resolvedDataSource)
    {
        FE_Assert(!m_resolvedDataSource.IsValid());
        m_resolvedDataSource = resolvedDataSource;
    }


    void Batch::SetSource(const festd::string_view filePath, const size_t fileSize)
    {
        FE_Assert(!m_resolvedDataSource.IsValid());
        m_resolvedDataSource = ResolvedDataSource{
            .m_filePath = filePath,
            .m_byteOffset = 0,
            .m_byteSize = fileSize,
        };
    }


    void Batch::SetCompletionWaitGroup(WaitGroup* waitGroup)
    {
        FE_Assert(waitGroup);
        FE_Assert(!m_completionWaitGroup);
        m_completionWaitGroup = waitGroup;
    }


    void Batch::Read(void* destination, const size_t destinationSize, const size_t sourceOffset)
    {
        const bool hasDestination = destination != nullptr || destinationSize == 0;
        if (!hasDestination || !ValidateRead(sourceOffset, destinationSize))
        {
            m_validationResult = ResultCode::kInvalidArgument;
            return;
        }

        Command command;
        command.m_destination.m_byteBuffer = static_cast<std::byte*>(destination);
        command.m_sourceOffset = sourceOffset;
        command.m_compressedSize = destinationSize;
        command.m_uncompressedSize = destinationSize;
        command.m_compressionMethod = Compression::Method::kNone;
        command.m_vectorDestination = false;
        m_commands.push_back(command);
    }


    void Batch::Read(void* destination, const size_t destinationSize, const size_t compressedSize,
                     const Compression::Method compressionMethod, const size_t sourceOffset)
    {
        const bool hasDestination = destination != nullptr || destinationSize == 0;
        const bool hasMatchingRawSize = compressionMethod != Compression::Method::kNone || destinationSize == compressedSize;
        if (!hasDestination || !hasMatchingRawSize || !ValidateRead(sourceOffset, compressedSize))
        {
            m_validationResult = ResultCode::kInvalidArgument;
            return;
        }

        Command command;
        command.m_destination.m_byteBuffer = static_cast<std::byte*>(destination);
        command.m_sourceOffset = sourceOffset;
        command.m_compressedSize = compressedSize;
        command.m_uncompressedSize = destinationSize;
        command.m_compressionMethod = compressionMethod;
        command.m_vectorDestination = false;
        m_commands.push_back(command);
    }


    void Batch::Read(const festd::span<std::byte> destination, const size_t sourceOffset)
    {
        Read(destination.data(), destination.size_bytes(), sourceOffset);
    }


    void Batch::Read(const festd::span<std::byte> destination, const size_t compressedSize,
                     const Compression::Method compressionMethod, const size_t sourceOffset)
    {
        Read(destination.data(), destination.size_bytes(), compressedSize, compressionMethod, sourceOffset);
    }


    void Batch::ReadAppend(festd::pmr::vector<std::byte>& destination, const size_t bytesToRead, const size_t sourceOffset)
    {
        if (!ValidateRead(sourceOffset, bytesToRead))
        {
            m_validationResult = ResultCode::kInvalidArgument;
            return;
        }

        Command command;
        command.m_destination.m_vector = &destination;
        command.m_sourceOffset = sourceOffset;
        command.m_compressedSize = bytesToRead;
        command.m_uncompressedSize = bytesToRead;
        command.m_compressionMethod = Compression::Method::kNone;
        command.m_vectorDestination = true;
        m_commands.push_back(command);
    }


    void Batch::ReadAppendToEnd(festd::pmr::vector<std::byte>& destination, const size_t sourceOffset)
    {
        if (!ValidateRead(sourceOffset, 0))
        {
            m_validationResult = ResultCode::kInvalidArgument;
            return;
        }

        Command command;
        command.m_destination.m_vector = &destination;
        command.m_sourceOffset = sourceOffset;
        command.m_compressionMethod = Compression::Method::kNone;
        command.m_vectorDestination = true;
        command.m_readToEnd = true;
        m_commands.push_back(command);
    }


    void Batch::ReadAppend(festd::pmr::vector<std::byte>& destination, const Compression::Method compressionMethod,
                           const size_t compressedSize, const size_t uncompressedSize, const size_t sourceOffset)
    {
        const bool hasMatchingRawSize = compressionMethod != Compression::Method::kNone || uncompressedSize == compressedSize;
        if (!hasMatchingRawSize || !ValidateRead(sourceOffset, compressedSize))
        {
            m_validationResult = ResultCode::kInvalidArgument;
            return;
        }

        Command command;
        command.m_destination.m_vector = &destination;
        command.m_sourceOffset = sourceOffset;
        command.m_compressedSize = compressedSize;
        command.m_uncompressedSize = uncompressedSize;
        command.m_compressionMethod = compressionMethod;
        command.m_vectorDestination = true;
        m_commands.push_back(command);
    }


    bool Batch::ValidateRead(const size_t offset, const size_t byteSize)
    {
        if (!m_resolvedDataSource.IsValid())
            return false;

        if (!IsRangeWithinLimit(offset, byteSize, Constants::kMaxValue<size_t>))
            return false;

        if (m_resolvedDataSource.m_byteSize != 0)
        {
            return IsRangeWithinLimit(offset, byteSize, m_resolvedDataSource.m_byteSize);
        }

        return true;
    }


    void Controller::DoRelease()
    {
        m_pool.Delete(this);
    }


    void Controller::Cancel()
    {
        m_cancellationRequested.store(true, std::memory_order_release);
    }


    Status Controller::GetStatus() const
    {
        return m_status.load(std::memory_order_acquire);
    }


    ResultCode Controller::GetLastOperationResult() const
    {
        return m_lastResult.load(std::memory_order_acquire);
    }


    void CachedFile::DoRelease()
    {
        // Cached entries are closed by the cache; uncached ones by their last reader.
        if (!m_isCached && m_fileHandle)
            Platform::CloseFile(m_fileHandle);

        m_pool.Delete(this);
    }


    void OpenFileCache::Init(const uint32_t cacheSize, IAsyncIOBackend* backend)
    {
        m_backend = backend;
        m_cacheSize = cacheSize;
        m_entries.reserve(cacheSize);
    }


    void OpenFileCache::Shutdown()
    {
        for (const Rc<CachedFile>& entry : m_entries)
            Platform::CloseFile(entry->m_fileHandle);

        m_cacheSize = 0;
        m_entries.clear();
    }


    festd::expected<Rc<CachedFile>, ResultCode> OpenFileCache::CreateFile(const festd::string_view path)
    {
        FE_AssertDebug(m_cacheSize > 0 && m_backend != nullptr);

        // Tools rewrite and replace sources and cooked artifacts while development builds run. A cached handle would keep
        // such a file locked and keep serving its old contents, so every operation opens the file again instead.
        if (Build::IsDevelopment())
            return OpenUncachedFile(path);

        const uint64_t hash = DefaultHash(path);
        for (uint32_t entryIndex = 0; entryIndex < m_entries.size(); ++entryIndex)
        {
            auto entry = m_entries[entryIndex];
            if (entry->m_nameHash == hash && entry->m_path == path)
            {
                m_entries.erase(m_entries.begin() + entryIndex);
                m_entries.push_back(entry);
                return entry;
            }
        }

        const festd::expected openFileResult = m_backend->OpenFile(path);
        if (!openFileResult.has_value())
            return festd::unexpected(openFileResult.error());

        if (m_entries.size() >= m_cacheSize)
        {
            for (uint32_t entryIndex = 0; entryIndex < m_entries.size(); ++entryIndex)
            {
                if (m_entries[entryIndex]->GetRefCount() == 1) // cache is the only owner
                {
                    DeleteEntry(entryIndex);
                    --entryIndex;

                    if (m_entries.size() < m_cacheSize)
                        break;
                }
            }
        }

        Rc newEntry = m_entryPool.New();
        newEntry->m_nameHash = hash;
        newEntry->m_path = path;
        newEntry->m_fileHandle = openFileResult.value();
        m_entries.push_back(newEntry);
        return newEntry;
    }


    festd::expected<Rc<CachedFile>, ResultCode> OpenFileCache::OpenUncachedFile(const festd::string_view path)
    {
        const festd::expected openFileResult = m_backend->OpenFile(path);
        if (!openFileResult.has_value())
            return festd::unexpected(openFileResult.error());

        Rc entry = m_entryPool.New();
        entry->m_isCached = false;
        entry->m_fileHandle = openFileResult.value();
        return entry;
    }


    void OpenFileCache::CollectGarbage()
    {
        const uint64_t timestamp = Platform::GetTicks();
        const double ticksPerSecond = Platform::GetSecondsPerTick();
        for (uint32_t entryIndex = 0; entryIndex < m_entries.size(); ++entryIndex)
        {
            if (m_entries[entryIndex]->GetRefCount() == 1) // cache is the only owner
            {
                const Rc<CachedFile> entry = m_entries[entryIndex];
                const double elapsedSeconds = static_cast<double>(timestamp - entry->m_lastUseTime) * ticksPerSecond;
                if (elapsedSeconds > 20)
                {
                    DeleteEntry(entryIndex);
                    --entryIndex;
                }
            }
        }
    }


    void OpenFileCache::DeleteEntry(const uint32_t entryIndex)
    {
        Rc<CachedFile> entry = m_entries[entryIndex];
        m_entries.erase(m_entries.begin() + entryIndex);
        Platform::CloseFile(entry->m_fileHandle);
        entry->m_fileHandle.Reset();
    }


    //! Returns false if the group has to wait until other groups release their memory.
    bool SchedulerImpl::TryAllocateStagingMemory(ReadGroup* group)
    {
        std::lock_guard lock{ m_stagingLock };
        group->m_stagingMemory = m_stagingAllocator.allocate(group->m_readSize, Memory::kDefaultAlignment);
        if (group->m_stagingMemory == nullptr)
        {
            // Waiting does not help a group that does not fit into an empty heap.
            if (m_stagingAllocationCount > 0)
                return false;

            SetOperationResult(group->m_operation, ResultCode::kFileTooLarge);
            return true;
        }

        group->m_stagingMemorySize = group->m_readSize;
        ++m_stagingAllocationCount;
        return true;
    }


    void SchedulerImpl::ReleaseStagingMemory(ReadGroup* group)
    {
        if (group->m_stagingMemory == nullptr)
            return;

        std::lock_guard lock{ m_stagingLock };
        m_stagingAllocator.deallocate(group->m_stagingMemory, group->m_stagingMemorySize, Memory::kDefaultAlignment);
        group->m_stagingMemory = nullptr;
        --m_stagingAllocationCount;
    }


    void SchedulerImpl::EnqueueImpl(Operation* operation)
    {
        std::unique_lock lk{ m_queueLock };

        // The queue is sorted from the highest priority to the lowest. Operations of the same priority keep their order.
        const auto iter = festd::upper_bound(m_queue, operation->m_priority, [](const Priority lhs, const Operation* rhs) {
            return lhs > rhs->m_priority;
        });

        m_queue.insert(iter, operation);
    }


    Operation* SchedulerImpl::TryDequeue()
    {
        std::unique_lock lk{ m_queueLock };
        if (m_queue.empty())
            return nullptr;

        Operation* operation = m_queue.front();
        m_queue.erase(m_queue.begin());
        return operation;
    }


    void SchedulerImpl::ProcessOperation(Operation* operation)
    {
        FE_PROFILER_ZONE();

        struct VectorDestinationPlan final
        {
            festd::pmr::vector<std::byte>* m_vector = nullptr;
            size_t m_finalSize = 0;
        };

        operation->m_controller->m_status.store(Status::kRunning, std::memory_order_release);

        if (operation->m_batch.m_validationResult != ResultCode::kSuccess)
        {
            SetOperationResult(operation, operation->m_batch.m_validationResult);
            return;
        }

        const bool canceledOnStart = operation->m_controller->m_cancellationRequested.load(std::memory_order_acquire);
        if (canceledOnStart)
        {
            SetOperationResult(operation, ResultCode::kCanceled);
            return;
        }

        const ResolvedDataSource dataSource = operation->m_batch.m_resolvedDataSource;
        if (operation->m_batch.m_commands.empty())
            return;

        const festd::expected fileOpenResult = m_fileCache.CreateFile(dataSource.m_filePath);
        if (!fileOpenResult.has_value())
        {
            SetOperationResult(operation, fileOpenResult.error());
            return;
        }

        Rc file = fileOpenResult.value();
        FileStats fileStats;
        bool hasFileStats = false;
        festd::inline_vector<VectorDestinationPlan, 4> vectorDestinationPlans;

        for (Batch::Command& command : operation->m_batch.m_commands)
        {
            if (command.m_readToEnd)
            {
                size_t sourceSize = dataSource.m_byteSize;
                if (sourceSize == 0)
                {
                    if (!hasFileStats)
                    {
                        const ResultCode statsResult = Platform::GetFileStats(file->GetFileHandle(), fileStats);
                        if (statsResult != ResultCode::kSuccess)
                        {
                            SetOperationResult(operation, statsResult);
                            return;
                        }
                        hasFileStats = true;
                    }

                    if (dataSource.m_byteOffset > fileStats.m_byteSize)
                    {
                        SetOperationResult(operation, ResultCode::kInvalidArgument);
                        return;
                    }
                    sourceSize = fileStats.m_byteSize - dataSource.m_byteOffset;
                }

                if (command.m_sourceOffset > sourceSize)
                {
                    SetOperationResult(operation, ResultCode::kInvalidArgument);
                    return;
                }

                command.m_compressedSize = sourceSize - command.m_sourceOffset;
                command.m_uncompressedSize = command.m_compressedSize;
            }

            if (command.m_sourceOffset > Constants::kMaxValue<size_t> - dataSource.m_byteOffset)
            {
                SetOperationResult(operation, ResultCode::kInvalidArgument);
                return;
            }

            if (!IsRangeWithinLimit(dataSource.m_byteOffset, command.m_sourceOffset, Constants::kMaxValue<size_t>))
            {
                SetOperationResult(operation, ResultCode::kInvalidArgument);
                return;
            }

            const size_t physicalOffset = dataSource.m_byteOffset + command.m_sourceOffset;
            if (!IsRangeWithinLimit(physicalOffset, command.m_compressedSize, Constants::kMaxValue<size_t>))
            {
                SetOperationResult(operation, ResultCode::kInvalidArgument);
                return;
            }

            if (dataSource.m_byteSize != 0)
            {
                if (!IsRangeWithinLimit(command.m_sourceOffset, command.m_compressedSize, dataSource.m_byteSize))
                {
                    SetOperationResult(operation, ResultCode::kInvalidArgument);
                    return;
                }
            }

            if (command.m_vectorDestination)
            {
                VectorDestinationPlan* destinationPlan = nullptr;
                for (VectorDestinationPlan& plan : vectorDestinationPlans)
                {
                    if (plan.m_vector == command.m_destination.m_vector)
                    {
                        destinationPlan = &plan;
                        break;
                    }
                }

                if (!destinationPlan)
                {
                    vectorDestinationPlans.push_back({ command.m_destination.m_vector, command.m_destination.m_vector->size() });
                    destinationPlan = &vectorDestinationPlans.back();
                }

                command.m_destinationOffset = destinationPlan->m_finalSize;
                if (!IsRangeWithinLimit(command.m_destinationOffset, command.m_uncompressedSize, Constants::kMaxValue<uint32_t>))
                {
                    SetOperationResult(operation, ResultCode::kInvalidArgument);
                    return;
                }

                destinationPlan->m_finalSize += command.m_uncompressedSize;
            }
        }

        for (const VectorDestinationPlan& plan : vectorDestinationPlans)
            plan.m_vector->resize(static_cast<uint32_t>(plan.m_finalSize));

        for (const Batch::Command& command : operation->m_batch.m_commands)
        {
            if (command.m_compressedSize == 0 && command.m_uncompressedSize == 0)
                continue;

            std::byte* destination = command.m_vectorDestination
                ? command.m_destination.m_vector->data() + command.m_destinationOffset
                : command.m_destination.m_byteBuffer;

            auto* group = m_groupPool.New();
            group->m_sourcePath = dataSource.m_filePath;
            group->m_file = file;
            group->m_operation = operation;
            group->m_destination = destination;
            group->m_destinationSize = command.m_uncompressedSize;
            group->m_readOffset = dataSource.m_byteOffset + command.m_sourceOffset;
            group->m_readSize = command.m_compressedSize;
            group->m_compressionMethod = command.m_compressionMethod;

            operation->m_pendingWork.fetch_add(1, std::memory_order_acq_rel);

            if (m_waitingGroups.full())
                m_waitingGroups.reserve(Math::Max(m_waitingGroups.capacity() * 2, 32u));

            m_waitingGroups.push_back(group);
        }

        DispatchWaitingGroups();
    }


    bool SchedulerImpl::DispatchWaitingGroups()
    {
        bool isAnyDispatched = false;
        while (!m_waitingGroups.empty())
        {
            ReadGroup* group = m_waitingGroups.front();
            Operation* operation = group->m_operation;
            if (operation->m_controller->m_cancellationRequested.load(std::memory_order_acquire))
                SetOperationResult(operation, ResultCode::kCanceled);

            const bool isCompressed = group->m_compressionMethod != Compression::Method::kNone;
            const bool hasFailed = operation->m_controller->m_lastResult.load(std::memory_order_acquire) != ResultCode::kSuccess;
            if (!hasFailed && isCompressed && !TryAllocateStagingMemory(group))
                break;

            m_waitingGroups.pop_front();
            isAnyDispatched = true;

            if (hasFailed || (isCompressed && group->m_stagingMemory == nullptr))
            {
                CompleteOperationWork(operation);
                m_groupPool.Delete(group);
                continue;
            }

            AsyncIOPhysicalRead read;
            read.m_file = group->m_file;
            read.m_offset = group->m_readOffset;
            read.m_destination = isCompressed ? group->m_stagingMemory : group->m_destination;
            read.m_size = group->m_readSize;
            read.m_group = group;
            group->m_handle = m_backend->DispatchRead(read);
        }

        return isAnyDispatched;
    }


    void SchedulerImpl::ProcessBackendCompletions()
    {
        Jobs::Graph tg{ "IO/Async/RequestGraph", Jobs::FiberAffinityMask::kAllBackground };

        AsyncIOCompletion completion;
        while (m_backend->PollRequestCompletion(completion))
        {
            ReadGroup* group = completion.m_group;
            if (group == nullptr)
                continue;

            Operation* operation = group->m_operation;
            ResultCode result = completion.m_result;
            if (result == ResultCode::kSuccess && completion.m_bytesRead != group->m_readSize)
            {
                if (group->m_compressionMethod != Compression::Method::kNone)
                    result = ResultCode::kDecompressionError;
                else
                    result = ResultCode::kIOError;
            }

            if (operation->m_controller->m_cancellationRequested.load(std::memory_order_acquire))
                result = ResultCode::kCanceled;

            if (result != ResultCode::kSuccess)
            {
                SetOperationResult(operation, result);
                ReleaseStagingMemory(group);

                CompleteOperationWork(operation);
                m_groupPool.Delete(group);
                continue;
            }

            if (group->m_compressionMethod == Compression::Method::kNone)
            {
                CompleteOperationWork(operation);
                m_groupPool.Delete(group);
            }
            else
            {
                tg.Dispatch("Block", [this, operation, group] {
                    auto blockResult = ResultCode::kSuccess;
                    if (operation->m_controller->m_cancellationRequested.load(std::memory_order_acquire))
                    {
                        blockResult = ResultCode::kCanceled;
                    }
                    else
                    {
                        const auto decompressor = Compression::Decompressor::Create(group->m_compressionMethod);
                        const Compression::DecompressionResult decompressionResult =
                            decompressor.Decompress(group->m_stagingMemory,
                                                    group->m_stagingMemorySize,
                                                    group->m_destination,
                                                    group->m_destinationSize);

                        if (decompressionResult.m_result != Compression::ResultCode::kSuccess)
                        {
                            Logger::LogError("Compression error");
                            blockResult = ResultCode::kDecompressionError;
                        }
                        else if (decompressionResult.m_decompressedSize != group->m_destinationSize)
                        {
                            blockResult = ResultCode::kDecompressionError;
                        }
                    }

                    SetOperationResult(operation, blockResult);

                    ReleaseStagingMemory(group);

                    CompleteOperationWork(operation);
                    m_groupPool.Delete(group);

                    // Notify the scheduler of freed memory.
                    m_queueEvent.Send();
                });
            }
        }

        if (!tg.IsEmpty())
            tg.Detach();
    }


    bool SchedulerImpl::TryFinalizeOperation(const Operation* operation)
    {
        if (operation->m_pendingWork.load(std::memory_order_acquire) > 0)
            return false;

        const ResultCode result = operation->m_controller->m_lastResult.load(std::memory_order_acquire);

        auto status = Status::kSucceeded;
        if (result == ResultCode::kCanceled)
            status = Status::kCanceled;
        else if (result != ResultCode::kSuccess)
            status = Status::kFailed;

        operation->m_controller->m_status.store(status, std::memory_order_release);

        if (const auto& callback = operation->m_batch.m_completionCallback)
            callback(operation->m_controller.Get());

        if (operation->m_batch.m_completionWaitGroup)
            operation->m_batch.m_completionWaitGroup->Signal();

        m_operationPool.Delete(operation);
        return true;
    }


    bool SchedulerImpl::FinalizeOperations()
    {
        bool isAnyFinalized = false;
        for (uint32_t operationIndex = 0; operationIndex < m_runningOperations.size();)
        {
            if (TryFinalizeOperation(m_runningOperations[operationIndex]))
            {
                m_runningOperations.erase(m_runningOperations.begin() + operationIndex);
                isAnyFinalized = true;
            }
            else
            {
                ++operationIndex;
            }
        }

        return isAnyFinalized;
    }


    void SchedulerImpl::SchedulerThread()
    {
        for (;;)
        {
            m_queueEvent.Wait();

            for (;;)
            {
                ProcessBackendCompletions();

                bool hasProgress = DispatchWaitingGroups();
                if (m_waitingGroups.empty() && m_runningOperations.size() < kMaxRunningOperations)
                {
                    if (Operation* operation = TryDequeue())
                    {
                        m_runningOperations.push_back(operation);
                        ProcessOperation(operation);
                        hasProgress = true;
                    }
                }

                if (FinalizeOperations())
                    hasProgress = true;

                m_fileCache.CollectGarbage();
                if (!hasProgress)
                    break;
            }

            if (m_exitRequested)
                break;
        }
    }


    SchedulerImpl::SchedulerImpl()
    {
        m_stagingMemory = Memory::AllocateVirtual(kStagingHeapSize);
        m_stagingAllocator.Initialize(m_stagingMemory, kStagingHeapSize);

        m_queueEvent = Threading::Event::CreateAutoReset();

#if FE_PLATFORM_WINDOWS
        m_backend = Memory::DefaultNew<OverlappedAsyncIOBackend>(m_queueEvent);
#else
        m_backend = Memory::DefaultNew<DefaultAsyncIOBackend>();
#endif
        m_fileCache.Init(64, m_backend.Get());

        m_thread.Start("Async IO Scheduler", [this] {
            SchedulerThread();
        });
    }


    SchedulerImpl::~SchedulerImpl()
    {
        m_exitRequested = true;
        m_queueEvent.Send();
        m_thread.Join();

        m_fileCache.Shutdown();
        m_stagingAllocator.Shutdown();
        Memory::FreeVirtual(m_stagingMemory, kStagingHeapSize);
    }


    Rc<IController> SchedulerImpl::Read(const Batch& batch, const Priority priority)
    {
        Batch batchCopy(batch);
        return Read(std::move(batchCopy), priority);
    }


    Rc<IController> SchedulerImpl::Read(Batch&& batch, const Priority priority)
    {
        Rc controller = m_controllerPool.New();

        auto* operation = m_operationPool.New();
        operation->m_priority = priority;
        operation->m_batch = std::move(batch);
        operation->m_controller = controller;
        EnqueueImpl(operation);

        m_queueEvent.Send();
        return controller;
    }
} // namespace FE::IO::Async
