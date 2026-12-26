#pragma once
#include <Core/Jobs/JobNode.h>
#include <Core/Memory/Memory.h>

namespace FE::Jobs
{
    namespace Internal
    {
        template<class TFunctor>
        struct FunctorNode final : public JobNode
        {
            FunctorNode(TFunctor&& functor)
                : m_functor(std::forward<TFunctor>(functor))
            {
            }

            void Execute() override
            {
                m_functor();
                Memory::DefaultDelete(this);
            }

            TFunctor m_functor;
        };
    } // namespace Internal


    //! @brief Turn the calling thread into the main worker thread and run jobs until StopJobSystem is called.
    //!
    //! Dispatch the first job before calling this function, it does not return until the job system stops. The calling thread
    //! must be the main thread.
    void StartJobSystem();

    //! @brief Ask the job system to stop. StartJobSystem returns after the worker threads exit.
    void StopJobSystem();

    //! @brief Get the mask that contains only the current worker thread.
    //!
    //! Use it to schedule a job on the same thread, e.g. for APIs with thread affinity.
    FiberAffinityMask GetAffinityMaskForCurrentThread();


    //! @brief Schedule a function.
    //!
    //! The functor is moved to a heap allocation that is freed after it returns.
    //!
    //! @param affinity            The threads that are allowed to execute the job.
    //! @param prerequisites       The wait groups that must be signaled before the job starts.
    //! @param priority            The priority of the job.
    //! @param functor             The function to execute.
    //! @param completionWaitGroup The wait group to signal when the job completes.
    template<class TFunctor>
    void Dispatch(const FiberAffinityMask affinity, const festd::span<WaitGroup* const> prerequisites, const Priority priority,
                  TFunctor&& functor, WaitGroup* completionWaitGroup = nullptr)
    {
        using JobType = Internal::FunctorNode<TFunctor>;
        JobType* job = Memory::DefaultNew<JobType>(std::forward<TFunctor>(functor));
        if (!prerequisites.empty())
            job->AddPrerequisites(prerequisites);

        job->Dispatch(affinity, completionWaitGroup, priority);
    }

    template<class TFunctor>
    void Dispatch(const FiberAffinityMask affinity, const std::initializer_list<const Rc<WaitGroup>> prerequisites,
                  const Priority priority, TFunctor&& functor, WaitGroup* completionWaitGroup = nullptr)
    {
        using JobType = Internal::FunctorNode<TFunctor>;
        JobType* job = Memory::DefaultNew<JobType>(std::forward<TFunctor>(functor));
        if (!prerequisites.empty())
            job->AddPrerequisites(prerequisites);

        job->Dispatch(affinity, completionWaitGroup, priority);
    }


    //! @brief Schedule a function on any thread, for work that has to complete within the frame.
    //!
    //! @param prerequisites       The wait groups that must be signaled before the job starts.
    //! @param functor             The function to execute.
    //! @param completionWaitGroup The wait group to signal when the job completes.
    template<class TFunctor>
    void DispatchForeground(const festd::span<WaitGroup* const> prerequisites, TFunctor&& functor,
                            WaitGroup* completionWaitGroup = nullptr)
    {
        Dispatch(FiberAffinityMask::kAll, prerequisites, Priority::kNormal, std::forward<TFunctor>(functor), completionWaitGroup);
    }

    template<class TFunctor>
    void DispatchForeground(const std::initializer_list<const Rc<WaitGroup>> prerequisites, TFunctor&& functor,
                            WaitGroup* completionWaitGroup = nullptr)
    {
        Dispatch(FiberAffinityMask::kAll, prerequisites, Priority::kNormal, std::forward<TFunctor>(functor), completionWaitGroup);
    }


    //! @brief Schedule a function without prerequisites on any thread, for work that has to complete within the frame.
    template<class TFunctor>
    void DispatchForeground(TFunctor&& functor, WaitGroup* completionWaitGroup = nullptr)
    {
        Dispatch(FiberAffinityMask::kAll,
                 festd::span<WaitGroup* const>{},
                 Priority::kNormal,
                 std::forward<TFunctor>(functor),
                 completionWaitGroup);
    }


    //! @brief Schedule a function on background threads, for work that can span multiple frames.
    //!
    //! @param prerequisites       The wait groups that must be signaled before the job starts.
    //! @param functor             The function to execute.
    //! @param completionWaitGroup The wait group to signal when the job completes.
    template<class TFunctor>
    void DispatchBackground(const festd::span<WaitGroup* const> prerequisites, TFunctor&& functor,
                            WaitGroup* completionWaitGroup = nullptr)
    {
        Dispatch(FiberAffinityMask::kAllBackground,
                 prerequisites,
                 Priority::kNormal,
                 std::forward<TFunctor>(functor),
                 completionWaitGroup);
    }

    template<class TFunctor>
    void DispatchBackground(const std::initializer_list<const Rc<WaitGroup>> prerequisites, TFunctor&& functor,
                            WaitGroup* completionWaitGroup = nullptr)
    {
        Dispatch(FiberAffinityMask::kAllBackground,
                 prerequisites,
                 Priority::kNormal,
                 std::forward<TFunctor>(functor),
                 completionWaitGroup);
    }


    //! @brief Schedule a function without prerequisites on background threads, for work that can span multiple frames.
    template<class TFunctor>
    void DispatchBackground(TFunctor&& functor, WaitGroup* completionWaitGroup = nullptr)
    {
        Dispatch(FiberAffinityMask::kAllBackground,
                 festd::span<WaitGroup* const>{},
                 Priority::kNormal,
                 std::forward<TFunctor>(functor),
                 completionWaitGroup);
    }


    //! @brief Schedule a function on the main thread, e.g. for window management.
    //!
    //! @param prerequisites       The wait groups that must be signaled before the job starts.
    //! @param functor             The function to execute.
    //! @param completionWaitGroup The wait group to signal when the job completes.
    template<class TFunctor>
    void DispatchMainThread(const festd::span<WaitGroup* const> prerequisites, TFunctor&& functor,
                            WaitGroup* completionWaitGroup = nullptr)
    {
        Dispatch(FiberAffinityMask::kMainThread,
                 prerequisites,
                 Priority::kNormal,
                 std::forward<TFunctor>(functor),
                 completionWaitGroup);
    }

    template<class TFunctor>
    void DispatchMainThread(const std::initializer_list<const Rc<WaitGroup>> prerequisites, TFunctor&& functor,
                            WaitGroup* completionWaitGroup = nullptr)
    {
        Dispatch(FiberAffinityMask::kMainThread,
                 prerequisites,
                 Priority::kNormal,
                 std::forward<TFunctor>(functor),
                 completionWaitGroup);
    }


    //! @brief Schedule a function without prerequisites on the main thread.
    template<class TFunctor>
    void DispatchMainThread(TFunctor&& functor, WaitGroup* completionWaitGroup = nullptr)
    {
        Dispatch(FiberAffinityMask::kMainThread,
                 festd::span<WaitGroup* const>{},
                 Priority::kNormal,
                 std::forward<TFunctor>(functor),
                 completionWaitGroup);
    }
} // namespace FE::Jobs
