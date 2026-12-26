#pragma once
#include <Core/Base/Base.h>
#include <festd/string.h>

namespace FE::Threading
{
    typedef void (*ThreadFunction)(uintptr_t);


    //! @brief The priority of a thread relative to other threads of the process.
    enum class Priority : int32_t
    {
        kLowest = -2,
        kBelowNormal = -1,
        kNormal = 0,
        kAboveNormal = 1,
        kHighest = 2,
    };


#if FE_PLATFORM_WINDOWS
    //! @brief The parameters a thread was created with, its operating system handle and identifier.
    struct NativeThreadData final
    {
        uint32_t m_id;
        Priority m_priority;
        void* m_threadHandle;
        uintptr_t m_userData;
        ThreadFunction m_startRoutine;
    };
#else
#    error Not implemented :(
#endif


    //! @brief A handle to a thread created with CreateThread.
    struct ThreadHandle final : public TypedHandle<ThreadHandle, uint64_t, 0>
    {
    };


    //! @brief Create a thread. Prefer jobs, dedicated threads are for code that blocks.
    //!
    //! @param name         The name shown in debuggers and profilers.
    //! @param startRoutine The function to execute.
    //! @param pUserData    The value passed to the function.
    //! @param priority     The priority of the thread.
    //! @param stackSize    The size of the stack in bytes or zero for the default size.
    //!
    //! @return The handle, release it with CloseThread.
    ThreadHandle CreateThread(festd::string_view name, ThreadFunction startRoutine, uintptr_t pUserData = 0,
                              Priority priority = Priority::kNormal, size_t stackSize = 0);

    //! @brief Wait for a thread to exit and release its handle.
    void CloseThread(ThreadHandle& thread);

    //! @brief Block the current thread for at least the given time. Never use it in jobs.
    void Sleep(uint32_t milliseconds);

    //! @brief Get the operating system identifier of the current thread.
    uint64_t GetCurrentThreadID();

    //! @brief Get the identifier of the main thread, i.e. the one that initialized Core.
    uint64_t GetMainThreadID();

    //! @brief Check if the current thread is the main thread.
    inline bool IsMainThread()
    {
        return GetCurrentThreadID() == GetMainThreadID();
    }


    //! @brief Get the operating system handle and identifier of a thread.
    inline const NativeThreadData& GetNativeThreadData(const ThreadHandle threadHandle)
    {
        return *reinterpret_cast<const NativeThreadData*>(threadHandle.m_value);
    }


    //! @brief Get the operating system identifier of a thread.
    inline uint64_t GetThreadID(const ThreadHandle threadHandle)
    {
        return GetNativeThreadData(threadHandle).m_id;
    }


    //! @brief A thread that executes a functor. Joins the thread in the destructor.
    struct Thread final
    {
        Thread() = default;

        Thread(const Thread&) = delete;
        Thread& operator=(const Thread&) = delete;

        Thread(Thread&& other) noexcept
            : m_handle(other.m_handle)
        {
            other.m_handle.Reset();
            other.m_function = nullptr;
            other.m_functionDestructor = nullptr;
        }

        Thread& operator=(Thread&& other) noexcept
        {
            if (this == &other)
                return *this;

            Join();
            m_handle = other.m_handle;
            other.m_handle.Reset();
            other.m_function = nullptr;
            other.m_functionDestructor = nullptr;
            return *this;
        }

        ~Thread()
        {
            Join();
        }

        template<class TFunc>
        explicit Thread(const festd::string_view name, TFunc&& func, const Priority priority = Priority::kNormal,
                        const size_t stackSize = 0)
        {
            Start(name, std::forward<TFunc>(func), priority, stackSize);
        }

        //! @brief Start the thread.
        //!
        //! @param name      The name shown in debuggers and profilers.
        //! @param func      The function to execute.
        //! @param priority  The priority of the thread.
        //! @param stackSize The size of the stack in bytes or zero for the default size.
        template<class TFunc>
        void Start(const festd::string_view name, TFunc&& func, const Priority priority = Priority::kNormal,
                   const size_t stackSize = 0)
        {
            FE_Assert(!m_handle.IsValid(), "Thread already running");
            m_function = Memory::DefaultNew<TFunc>(std::forward<TFunc>(func));
            m_functionDestructor = [](void* function) {
                static_cast<TFunc*>(function)->~TFunc();
            };
            m_handle = CreateThread(name, &Thread::Trampoline<TFunc>, reinterpret_cast<uintptr_t>(this), priority, stackSize);
        }

        //! @brief Wait for the thread to exit.
        void Join()
        {
            if (m_handle.IsValid())
            {
                CloseThread(m_handle);
                DestroyFunction();
            }
            else
            {
                FE_Assert(m_function == nullptr);
                FE_Assert(m_functionDestructor == nullptr);
            }
        }

        //! @brief Check if the thread was started and not joined yet.
        [[nodiscard]] bool Joinable() const
        {
            return m_handle.IsValid();
        }

    private:
        ThreadHandle m_handle;
        void* m_function = nullptr;
        void (*m_functionDestructor)(void*) = nullptr;

        void DestroyFunction()
        {
            if (m_function)
            {
                m_functionDestructor(m_function);
                Memory::DefaultFree(m_function);
            }

            m_function = nullptr;
            m_functionDestructor = nullptr;
        }

        template<class TFunc>
        static void Trampoline(const uintptr_t userData)
        {
            auto* thread = reinterpret_cast<Thread*>(userData);
            (*static_cast<TFunc*>(thread->m_function))();
            thread->DestroyFunction();
        }
    };
} // namespace FE::Threading
