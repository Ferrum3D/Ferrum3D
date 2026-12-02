#pragma once
#include <Core/Memory/LinearAllocator.h>
#include <Core/Threading/SpinLock.h>
#include <DevTools/AssetBuildService.h>
#include <DevTools/CommandContext.h>
#include <DevTools/CommandRegistry.h>
#include <DevTools/SelectionDocument.h>
#include <DevTools/WorldDocument.h>
#include <GameFramework/ApplicationExtension.h>

namespace FE::Commands
{
    //! @brief Executes commands at the world safe point and owns the history and the documents.
    //!
    //! Any thread may enqueue commands; they are moved into a request buffer and executed in order by Drain on the main
    //! thread, outside world updates. Main-thread callers at a safe point may also execute a command immediately.
    struct CommandHost final
    {
        CommandHost();
        ~CommandHost();

        CommandHost(const CommandHost&) = delete;
        CommandHost& operator=(const CommandHost&) = delete;

        //! @brief Edit a world; attaching and detaching drop the history, the selection and the queued requests, because they
        //! refer to the entities of the previous world.
        void Attach(Framework::EntityWorld& world);
        void Detach();

        template<std::derived_from<Command> T>
        void Enqueue(T&& command, const RequestOptions& options = {})
        {
            using Value = std::remove_cvref_t<T>;
            Value value(std::forward<T>(command));
            Enqueue(Rtti::GetType<Value>(), &value, options);
        }

        //! @brief Move a command of a reflected command type into the request buffer.
        void Enqueue(const Rtti::Type& type, void* command, const RequestOptions& options = {});

        //! @brief Execute a command now; requires the main thread outside world updates.
        Result Execute(const Rtti::Type& type, Command& command, const RequestOptions& options = {});

        template<std::derived_from<Command> T>
        Result Execute(T& command, const RequestOptions& options = {})
        {
            return Execute(Rtti::GetType<T>(), command, options);
        }

        //! @brief Execute the enqueued commands in order.
        void Drain();

        //! @brief Start a continuous edit; commands with its ID merge into one transaction until it ends.
        InteractionID BeginInteraction();
        //! @brief End a continuous edit after the commands enqueued before this call.
        void EndInteraction(InteractionID interaction);

        //! @brief Record the commands executed until EndTransaction as one undo step, e.g. one resume of a script.
        //!
        //! Undo and redo inside the transaction close the steps recorded so far; later commands start another step with
        //! the same label. Interactions do not merge while a transaction is open.
        void BeginTransaction(Source source, Env::Name label);
        void EndTransaction();

        [[nodiscard]] bool IsTransactionOpen() const
        {
            return m_transaction.m_isOpen;
        }

        Result Undo();
        Result Redo();

        [[nodiscard]] History& GetHistory()
        {
            return m_history;
        }

        [[nodiscard]] const History& GetHistory() const
        {
            return m_history;
        }

        [[nodiscard]] WorldDocument& GetWorld()
        {
            return m_world;
        }

        [[nodiscard]] const WorldDocument& GetWorld() const
        {
            return m_world;
        }

        [[nodiscard]] SelectionDocument& GetSelection()
        {
            return m_selection;
        }

        [[nodiscard]] CommandRegistry& GetRegistry()
        {
            return m_registry;
        }

        [[nodiscard]] OpRegistry& GetOps()
        {
            return m_ops;
        }

        //! @brief Borrow the service that builds changed asset files; null leaves them unbuilt.
        void SetAssetBuildService(AssetBuildService* service)
        {
            m_assetBuildService = service;
        }

        [[nodiscard]] AssetBuildService* GetAssetBuildService() const
        {
            return m_assetBuildService;
        }

        //! @brief Message of the last failed command, also logged; cleared by the next successful one.
        [[nodiscard]] festd::string_view GetLastError() const
        {
            return m_lastError;
        }

    private:
        struct Request final
        {
            const Rtti::Type* m_type = nullptr;
            void* m_command = nullptr;
            RequestOptions m_options;
            bool m_isLarge = false;
            bool m_endsInteraction = false;
        };

        struct OpenTransaction final
        {
            Source m_source = Source::kUi;
            Env::Name m_label;
            bool m_isOpen = false;
        };

        struct RequestBuffer final
        {
            Memory::LinearAllocator m_allocator;
            festd::vector<Request> m_requests;
        };

        void CloseInteraction();
        void DiscardRequests();
        void ReleaseRequests(RequestBuffer& buffer);
        OpContext GetOpContext();

        OpRegistry m_ops;
        History m_history;
        WorldDocument m_world;
        SelectionDocument m_selection;
        CommandRegistry m_registry;

        Threading::SpinLock m_lock;
        RequestBuffer m_buffers[2];
        uint32_t m_openBuffer = 0;
        std::atomic<uint32_t> m_nextInteraction = 1;
        InteractionID m_openInteraction;
        OpenTransaction m_transaction;
        festd::string m_lastError;
        AssetBuildService* m_assetBuildService = nullptr;
    };


    //! @brief Attaches a command host to an application's world and drains it at the world safe point.
    struct CommandHostExtension final : public GameFramework::ApplicationExtension
    {
        explicit CommandHostExtension(CommandHost& host)
            : m_host(&host)
        {
        }

        void OnWorldLoaded(Framework::EntityWorld& world) override;
        void OnWorldUnloading(Framework::EntityWorld& world) override;
        void BeforeWorldUpdate(Framework::EntityWorld& world) override;

        [[nodiscard]] bool IsAttached() const
        {
            return m_isAttached;
        }

    private:
        CommandHost* m_host = nullptr;
        bool m_isAttached = false;
    };


    //! @brief Register the ops of the built-in documents.
    void RegisterBuiltinOps(OpRegistry& registry);
} // namespace FE::Commands
