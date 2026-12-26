#pragma once
#include <Core/Containers/ConcurrentQueue.h>
#include <Core/Jobs/WaitGroup.h>
#include <Core/Memory/RefCount.h>
#include <festd/span.h>

namespace FE::Jobs
{
    //! @brief Base of manually allocated jobs.
    //!
    //! Derive from it to control where the job is stored. The node must stay alive until it is executed and can be dispatched
    //! only once. Use the functions from `Jobs.h` or a Graph unless you need this.
    struct JobNode : public ConcurrentQueue::Node
    {
        JobNode() = default;
        virtual ~JobNode();

        JobNode(const JobNode&) = delete;
        JobNode& operator=(const JobNode&) = delete;
        JobNode(JobNode&&) = delete;
        JobNode& operator=(JobNode&&) = delete;

        //! @brief The function executed by the job system.
        virtual void Execute() = 0;

        //! @brief Add a wait group that must be signaled before the job starts. Call it before dispatching the job.
        void AddPrerequisite(WaitGroup* waitGroup);
        void AddPrerequisite(const Rc<WaitGroup>& waitGroup)
        {
            AddPrerequisite(waitGroup.Get());
        }

        //! @brief Add wait groups that must be signaled before the job starts. Call it before dispatching the job.
        void AddPrerequisites(festd::span<WaitGroup* const> waitGroups);
        void AddPrerequisites(festd::span<const Rc<WaitGroup>> waitGroups);

        void AddPrerequisites(const std::initializer_list<WaitGroup*> waitGroups)
        {
            AddPrerequisites(festd::span(waitGroups));
        }

        void AddPrerequisites(const std::initializer_list<const Rc<WaitGroup>> waitGroups)
        {
            AddPrerequisites(festd::span(waitGroups));
        }

        //! @brief Schedule the job.
        //!
        //! @param affinityMask        The threads that are allowed to execute the job.
        //! @param completionWaitGroup The wait group to signal when the job completes.
        //! @param priority            The priority of the job.
        void Dispatch(FiberAffinityMask affinityMask, WaitGroup* completionWaitGroup = nullptr,
                      Priority priority = Priority::kNormal);

        //! @brief Schedule the job without restricting it to background threads.
        void DispatchForeground(WaitGroup* completionWaitGroup = nullptr, const Priority priority = Priority::kNormal)
        {
            Dispatch(FiberAffinityMask::kAll, completionWaitGroup, priority);
        }

        //! @brief Schedule the job on background threads.
        void DispatchBackground(WaitGroup* completionWaitGroup = nullptr, const Priority priority = Priority::kNormal)
        {
            Dispatch(FiberAffinityMask::kAllBackground, completionWaitGroup, priority);
        }

        //! @brief Get the wait group signaled when the job completes or nullptr.
        [[nodiscard]] WaitGroup* GetCompletionWaitGroup() const
        {
            return m_completionWaitGroup.Get();
        }

    private:
        friend struct JobSystem;
        friend struct FE::WaitGroup;

        bool DependencySatisfied()
        {
            const uint32_t previousValue = m_dependencyCounter.fetch_sub(1, std::memory_order_acq_rel);
            FE_Assert(previousValue > 0, "Job dependency counter underflow");
            return previousValue == 1;
        }

        Rc<WaitGroup> m_completionWaitGroup;
        std::atomic<uint32_t> m_dependencyCounter = 1;
        std::atomic<bool> m_dispatchRequested = false;
        Priority m_priority = Priority::kNormal;
        FiberAffinityMask m_affinityMask = FiberAffinityMask::kNone;
        uint64_t m_orderHint = 0;
    };
} // namespace FE::Jobs
