#include <Core/Logging/Logger.h>
#include <Core/Threading/Thread.h>
#include <DevTools/CommandHost.h>
#include <DevTools/Reflection.gen.h>
#include <mutex>

namespace FE::Commands
{
    CommandHost::CommandHost()
        : m_history(m_ops)
    {
        CallLinkerAnchor_DevTools();
        RegisterBuiltinOps(m_ops);
        m_registry.Refresh();
    }


    CommandHost::~CommandHost()
    {
        for (RequestBuffer& buffer : m_buffers)
            ReleaseRequests(buffer);
    }


    void CommandHost::Attach(Framework::EntityWorld& world)
    {
        DiscardRequests();
        CloseInteraction();
        m_world.Attach(&world);
        m_history.Clear();
        m_selection.Write({});
    }


    void CommandHost::Detach()
    {
        // Requests queued for this world must not apply to the next one.
        DiscardRequests();
        CloseInteraction();
        m_transaction = {};
        m_history.Clear();
        m_selection.Write({});
        m_world.Attach(nullptr);
        m_world.ClearSource();
    }


    void CommandHost::Enqueue(const Rtti::Type& type, void* command, const RequestOptions& options)
    {
        FE_Assert(type.m_moveConstructor && AsCommand(type, command), "Only reflected commands can be enqueued");

        std::lock_guard lock{ m_lock };
        RequestBuffer& buffer = m_buffers[m_openBuffer];

        Request request;
        request.m_type = &type;
        request.m_options = options;
        request.m_command = buffer.m_allocator.allocate(type.m_size, type.m_alignment);
        if (request.m_command == nullptr)
        {
            request.m_command = Memory::DefaultAllocate(type.m_size, type.m_alignment);
            request.m_isLarge = true;
        }

        type.m_moveConstructor(request.m_command, command);
        buffer.m_requests.push_back(request);
    }


    Result CommandHost::Execute(const Rtti::Type& type, Command& command, const RequestOptions& options)
    {
        FE_Assert(Threading::IsMainThread());

        const CommandInfo* info = m_registry.Find(type.m_id);
        const Env::Name name = info ? info->m_name : Env::Name(type.m_name);
        const CommandFlags flags = info ? info->m_flags : CommandFlags::kNone;
        const bool records = !festd::to_underlying(flags & CommandFlags::kNoHistory);
        const bool isGrouped = records && m_transaction.m_isOpen;
        const bool interactive = records && !isGrouped && options.m_interaction.IsValid();

        if (!records)
        {
            CloseInteraction();
        }
        else if (isGrouped)
        {
            if (!m_history.IsTransactionOpen())
                m_history.BeginTransaction(m_transaction.m_source, m_transaction.m_label);
        }
        else if (!interactive || options.m_interaction != m_openInteraction || !m_history.IsTransactionOpen())
        {
            CloseInteraction();
            m_history.BeginTransaction(options.m_source, name);
            m_openInteraction = options.m_interaction;
        }

        const LogPosition start = m_history.GetEnd();
        Context context{ *this, m_world, m_selection, records ? &m_history : nullptr, options.m_source, interactive };
        Result result = command.Execute(context);

        if (result.IsSuccess())
        {
            m_lastError.clear();
        }
        else
        {
            // Documents record only after their edits succeed; this reverts the ops of a command that failed midway.
            if (records)
            {
                OpContext opContext = GetOpContext();
                m_history.RollBack(start, opContext);
            }

            m_lastError = Fmt::Format("{}: {}", name, result.m_message);
            if (options.m_logsFailure)
                Logger::LogError("{}", m_lastError);
        }

        if (records && !interactive && !isGrouped)
            CloseInteraction();

        return result;
    }


    void CommandHost::Drain()
    {
        FE_Assert(Threading::IsMainThread());

        uint32_t index = 0;
        {
            std::lock_guard lock{ m_lock };
            index = m_openBuffer;
            m_openBuffer ^= 1;
        }

        RequestBuffer& buffer = m_buffers[index];
        for (const Request& request : buffer.m_requests)
        {
            if (request.m_endsInteraction)
            {
                if (request.m_options.m_interaction == m_openInteraction)
                    CloseInteraction();

                continue;
            }

            if (Command* command = AsCommand(*request.m_type, request.m_command))
                Execute(*request.m_type, *command, request.m_options);
        }

        ReleaseRequests(buffer);
    }


    InteractionID CommandHost::BeginInteraction()
    {
        return InteractionID{ m_nextInteraction.fetch_add(1, std::memory_order_relaxed) };
    }


    void CommandHost::EndInteraction(const InteractionID interaction)
    {
        if (!interaction.IsValid())
            return;

        Request request;
        request.m_options.m_interaction = interaction;
        request.m_endsInteraction = true;

        std::lock_guard lock{ m_lock };
        m_buffers[m_openBuffer].m_requests.push_back(request);
    }


    void CommandHost::BeginTransaction(const Source source, const Env::Name label)
    {
        FE_Assert(Threading::IsMainThread());

        CloseInteraction();
        m_transaction.m_source = source;
        m_transaction.m_label = label;
        m_transaction.m_isOpen = true;
    }


    void CommandHost::EndTransaction()
    {
        CloseInteraction();
        m_transaction = {};
    }


    Result CommandHost::Undo()
    {
        CloseInteraction();
        if (!m_history.CanUndo())
            return Result::Failure(ResultCode::kFailed, "Nothing to undo");

        OpContext context = GetOpContext();
        if (!m_history.Undo(context))
            return Result::Failure(ResultCode::kFailed, Fmt::Format("Undo failed: {}", m_world.GetLastError()));

        return Result::Success();
    }


    Result CommandHost::Redo()
    {
        CloseInteraction();
        if (!m_history.CanRedo())
            return Result::Failure(ResultCode::kFailed, "Nothing to redo");

        OpContext context = GetOpContext();
        if (!m_history.Redo(context))
            return Result::Failure(ResultCode::kFailed, Fmt::Format("Redo failed: {}", m_world.GetLastError()));

        return Result::Success();
    }


    void CommandHost::CloseInteraction()
    {
        m_history.EndTransaction();
        m_openInteraction = {};
    }


    void CommandHost::DiscardRequests()
    {
        std::lock_guard lock{ m_lock };
        for (RequestBuffer& buffer : m_buffers)
            ReleaseRequests(buffer);
    }


    void CommandHost::ReleaseRequests(RequestBuffer& buffer)
    {
        for (const Request& request : buffer.m_requests)
        {
            if (request.m_command == nullptr)
                continue;

            request.m_type->m_destructor(request.m_command);
            if (request.m_isLarge)
                Memory::DefaultFree(request.m_command);
        }

        buffer.m_requests.clear();
        buffer.m_allocator.Clear();
    }


    OpContext CommandHost::GetOpContext()
    {
        OpContext context;
        context.m_world = &m_world;
        context.m_selection = &m_selection;
        return context;
    }


    void CommandHostExtension::OnWorldLoaded(Framework::EntityWorld& world)
    {
        m_host->Attach(world);
        m_isAttached = true;
    }


    void CommandHostExtension::OnWorldUnloading(Framework::EntityWorld&)
    {
        m_host->Detach();
        m_isAttached = false;
    }


    void CommandHostExtension::BeforeWorldUpdate(Framework::EntityWorld&)
    {
        m_host->Drain();
    }
} // namespace FE::Commands
