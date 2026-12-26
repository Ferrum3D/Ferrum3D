#pragma once
#include <Core/Base/BaseTypes.h>
#include <Core/Env/Environment.h>
#include <Core/Jobs/Base.h>
#include <Core/Memory/LinearAllocator.h>
#include <festd/vector.h>

namespace FE::Jobs
{
    //! @brief A set of jobs that are allocated together and share a completion.
    //!
    //! Jobs start running as soon as they are dispatched and their prerequisites are signaled. Call Wait or Detach before the
    //! graph is destroyed.
    //!
    //! See @guide{programming-guide/core/jobs,Jobs}.
    struct Graph final
    {
        explicit Graph(Env::Name name, FiberAffinityMask affinity = FiberAffinityMask::kAll,
                       Priority priority = Priority::kNormal);
        ~Graph();

        Graph(const Graph&) = delete;
        Graph& operator=(const Graph&) = delete;

        Graph(Graph&& other) noexcept;
        Graph& operator=(Graph&& other) noexcept;

        //! @brief Allocate memory that is released together with the graph, e.g. for data shared by its jobs.
        void* Allocate(const size_t byteSize, const size_t byteAlignment)
        {
            return m_allocator.do_allocate(byteSize, byteAlignment);
        }

        //! @brief Add a job without prerequisites.
        //!
        //! @param name    The name of the job for profiling.
        //! @param functor The function to execute.
        //!
        //! @return The wait group signaled when the job completes. Pass it as a prerequisite of dependent jobs.
        template<class TFunctor>
        Rc<WaitGroup> Dispatch(const Env::Name name, TFunctor&& functor)
        {
            return Dispatch<TFunctor>(name, festd::span<WaitGroup* const>{}, std::forward<TFunctor>(functor));
        }

        //! @brief Add a job that starts after all prerequisites are signaled.
        //!
        //! @param name          The name of the job for profiling.
        //! @param prerequisites The wait groups to wait for.
        //! @param functor       The function to execute.
        //!
        //! @return The wait group signaled when the job completes. Pass it as a prerequisite of dependent jobs.
        template<class TFunctor>
        Rc<WaitGroup> Dispatch(const Env::Name name, const std::initializer_list<WaitGroup*> prerequisites, TFunctor&& functor)
        {
            return Dispatch<TFunctor>(name, festd::span(prerequisites), std::forward<TFunctor>(functor));
        }

        template<class TFunctor>
        Rc<WaitGroup> Dispatch(const Env::Name name, const festd::span<WaitGroup* const> prerequisites, TFunctor&& functor)
        {
            using FunctorType = std::decay_t<TFunctor>;
            FunctorType* funcPtr = Memory::New<FunctorType>(&m_allocator, std::forward<FunctorType>(functor));
            const TaskFunction taskFunction = [](void* data) {
                (*static_cast<FunctorType*>(data))();
                static_cast<FunctorType*>(data)->~FunctorType();
            };

            return DispatchJobImpl(name, prerequisites, taskFunction, funcPtr);
        }

        template<class TFunctor>
        Rc<WaitGroup> Dispatch(const Env::Name name, const std::initializer_list<Rc<WaitGroup>> prerequisites, TFunctor&& functor)
        {
            return Dispatch<TFunctor>(name, festd::span(prerequisites), std::forward<TFunctor>(functor));
        }

        template<class TFunctor>
        Rc<WaitGroup> Dispatch(const Env::Name name, const festd::span<const Rc<WaitGroup>> prerequisites, TFunctor&& functor)
        {
            using FunctorType = std::decay_t<TFunctor>;
            FunctorType* funcPtr = Memory::New<FunctorType>(&m_allocator, std::forward<FunctorType>(functor));
            const TaskFunction taskFunction = [](void* data) {
                (*static_cast<FunctorType*>(data))();
                static_cast<FunctorType*>(data)->~FunctorType();
            };

            return DispatchJobImpl(name, prerequisites, taskFunction, funcPtr);
        }

        //! @brief Set a function to call after all jobs of the graph complete. Can be set only once.
        template<class TFunctor>
        void InvokeOnCompletion(TFunctor&& functor)
        {
            using FunctorType = std::decay_t<TFunctor>;

            FE_Assert(m_completionCallback == nullptr);
            FE_Assert(m_completionCallbackData == nullptr);

            FunctorType* funcPtr = Memory::New<FunctorType>(&m_allocator, std::forward<FunctorType>(functor));
            const TaskFunction taskFunction = [](void* data) {
                (*static_cast<FunctorType*>(data))();
                static_cast<FunctorType*>(data)->~FunctorType();
            };

            m_completionCallback = taskFunction;
            m_completionCallbackData = funcPtr;
        }

        //! @brief Invalidate the job graph and dispatch a cleanup task to free all memory upon completion.
        //!
        //! @return WaitGroup that will be signaled when all tasks are completed and graph memory is freed.
        Rc<WaitGroup> Detach();

        //! @brief Wait for all jobs in the graph to complete.
        //!
        //! This function can only be called from a fiber.
        void Wait();

        //! @brief Check if no jobs were added to the graph.
        [[nodiscard]] bool IsEmpty() const
        {
            return m_jobCount == 0;
        }

        friend void swap(Graph& lhs, Graph& rhs) noexcept;

    private:
        struct JobImpl;
        struct JobRecord;

        using TaskFunction = void (*)(void* data);

        festd::vector<WaitGroup*> MakeAllWaitGroupsArray();
        void CleanUp();

        Rc<WaitGroup> DispatchJobImpl(Env::Name name, festd::span<WaitGroup* const> prerequisites, TaskFunction taskFunction,
                                      void* data);

        Rc<WaitGroup> DispatchJobImpl(Env::Name name, festd::span<const Rc<WaitGroup>> prerequisites, TaskFunction taskFunction,
                                      void* data);

        Env::Name m_name;
        FiberAffinityMask m_affinity = FiberAffinityMask::kNone;
        Priority m_priority = Priority::kNormal;

        TaskFunction m_completionCallback = nullptr;
        void* m_completionCallbackData = nullptr;

        bool m_isValid = true;
        uint32_t m_jobCount = 0;
        JobRecord* m_jobRecords = nullptr;
        Memory::LinearAllocator m_allocator;
    };
} // namespace FE::Jobs
