#pragma once
#include <Core/Env/Environment.h>
#include <Core/Jobs/Base.h>
#include <Core/Memory/RefCount.h>
#include <festd/span.h>

namespace FE
{
    struct WaitGroupWaitEntry;

    //! @brief A counter that jobs can wait for.
    //!
    //! The group is signaled when its counter reaches zero. Waiting suspends the current fiber, so the worker thread executes
    //! other jobs in the meantime. The object is reference counted, store it in `Rc<WaitGroup>`.
    //!
    //! See @guide{programming-guide/core/jobs,Jobs}.
    struct WaitGroup final
    {
        WaitGroup() = default;

        //! @brief Get the current number of references.
        [[nodiscard]] uint32_t GetRefCount() const
        {
            return m_refCount.load(std::memory_order_relaxed);
        }

        //! @brief Add a reference. Prefer `Rc<WaitGroup>` to manual reference counting.
        uint32_t AddRef()
        {
            return ++m_refCount;
        }

        //! @brief Remove a reference and destroy the object if it was the last one.
        uint32_t Release()
        {
            const uint32_t refCount = --m_refCount;
            if (refCount == 0)
                DestroyImpl();

            return refCount;
        }

        //! @brief Create a wait group.
        //!
        //! @param counter The number of signals to wait for.
        static WaitGroup* Create(uint32_t counter = 1);

        //! @brief Wait until all groups are signaled. Must be called from a job.
        static void WaitAll(festd::span<WaitGroup* const> waitGroups);
        static void WaitAll(festd::span<const Rc<WaitGroup>> waitGroups);

        static void WaitAll(const std::initializer_list<WaitGroup*> waitGroups)
        {
            WaitAll(festd::span(waitGroups));
        }

        static void WaitAll(const std::initializer_list<const Rc<WaitGroup>> waitGroups)
        {
            WaitAll(festd::span(waitGroups));
        }

        //! @brief Increase the number of signals to wait for. Call it before the group is signaled.
        void Add(int32_t value);

        //! @brief Set the counter to zero and resume everything that waits for the group.
        void SignalAll();

        //! @brief Decrement the counter. Resumes everything that waits for the group when it reaches zero.
        void Signal();

        //! @brief Check if the counter is zero.
        bool IsSignaled() const;

        //! @brief Suspend the current fiber until the group is signaled. Must be called from a job.
        void Wait();

    private:
        friend struct Jobs::JobNode;

        std::atomic<uint32_t> m_refCount = 0;
        std::atomic<int32_t> m_counter = 0;
        std::atomic<uint64_t> m_lockAndQueue = 0;

        void SignalImpl();
        bool AddWaitEntry(WaitGroupWaitEntry* entry);
        void AddJobPrerequisite(Jobs::JobNode* job);
        bool SignalSlowImpl();
        static void SignalJobWaitEntry(WaitGroupWaitEntry* baseEntry);
        static void SignalFiberWaitEntry(WaitGroupWaitEntry* baseEntry);
        void DestroyImpl();
    };


    inline void WaitGroup::Add(const int32_t value)
    {
        FE_AssertDebug(value > 0, "Invalid value");
        m_counter.fetch_add(value);
    }


    FE_FORCE_INLINE void WaitGroup::SignalAll()
    {
        const int32_t prevValue = m_counter.exchange(0);
        FE_Assert(prevValue > 0);
        SignalImpl();
    }


    FE_FORCE_INLINE void WaitGroup::Signal()
    {
        const int32_t prevValue = m_counter.fetch_sub(1);
        if (prevValue > 1)
            return;

        FE_Assert(prevValue == 1);
        SignalImpl();
    }


    inline bool WaitGroup::IsSignaled() const
    {
        return m_counter.load() == 0;
    }
} // namespace FE
