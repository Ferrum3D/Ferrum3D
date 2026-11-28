#include <DevTools/CommandContext.h>
#include <DevTools/CommandRegistry.h>
#include <algorithm>

namespace FE::Commands
{
    namespace
    {
        bool IsCommand(const Rtti::Type& type)
        {
            const Rtti::TypeID base = Rtti::GetTypeID<Command>();
            return festd::find(type.m_baseTypes, base) != type.m_baseTypes.end();
        }
    } // namespace


    Result Result::Failure(const ResultCode code, festd::string message)
    {
        Result result;
        result.m_code = code;
        result.m_message = std::move(message);
        return result;
    }


    Result Command::Execute(Context&)
    {
        return Result::Failure(ResultCode::kFailed, "The command is not implemented");
    }


    void CommandRegistry::Refresh()
    {
        m_commands.clear();
        for (const Rtti::Type& type : Rtti::TypeRegistry::GetTypes())
        {
            const auto* name = type.TryGetAttribute<Name>();
            if (name == nullptr || !IsCommand(type))
                continue;

            FE_Assert(type.m_defaultConstructor && type.m_moveConstructor && type.m_destructor && type.m_cast,
                      "Commands must be default constructible, movable and destructible");

            CommandInfo& info = m_commands.emplace_back();
            info.m_type = &type;
            info.m_name = Env::Name(name->m_name);
            if (const auto* description = type.TryGetAttribute<Description>())
                info.m_description = description->m_text;

            if (const auto* flags = type.TryGetAttribute<Flags>())
                info.m_flags = flags->m_flags;
        }

        std::sort(m_commands.begin(), m_commands.end(), [](const CommandInfo& lhs, const CommandInfo& rhs) {
            return festd::ascii_view(lhs.m_name) < festd::ascii_view(rhs.m_name);
        });
    }


    const CommandInfo* CommandRegistry::Find(const festd::ascii_view name) const
    {
        for (const CommandInfo& info : m_commands)
        {
            if (festd::ascii_view(info.m_name) == name)
                return &info;
        }

        return nullptr;
    }


    const CommandInfo* CommandRegistry::Find(const Rtti::TypeID type) const
    {
        for (const CommandInfo& info : m_commands)
        {
            if (info.m_type->m_id == type)
                return &info;
        }

        return nullptr;
    }


    Command* AsCommand(const Rtti::Type& type, void* value)
    {
        if (!type.m_cast || !IsCommand(type))
            return nullptr;

        return static_cast<Command*>(type.m_cast(value, Rtti::GetTypeID<Command>()));
    }
} // namespace FE::Commands
