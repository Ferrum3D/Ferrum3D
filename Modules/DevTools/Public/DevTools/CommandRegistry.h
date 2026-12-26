#pragma once
#include <DevTools/Command.h>
#include <festd/vector.h>

namespace FE::Commands
{
    struct CommandInfo final
    {
        const Rtti::Type* m_type = nullptr;
        //! Also the label of the transactions it records.
        Env::Name m_name;
        festd::ascii_view m_description;
        CommandFlags m_flags = CommandFlags::kNone;
    };


    //! @brief Reflected commands, found by their Name attribute.
    struct CommandRegistry final
    {
        //! @brief Collect every reflected command type; the entry point must call the linker anchors of their modules.
        void Refresh();

        [[nodiscard]] const CommandInfo* Find(festd::ascii_view name) const;
        [[nodiscard]] const CommandInfo* Find(Rtti::TypeID type) const;

        [[nodiscard]] festd::span<const CommandInfo> GetCommands() const
        {
            return m_commands;
        }

    private:
        festd::vector<CommandInfo> m_commands;
    };


    //! @brief Command interface of a constructed command value, or null when it is not a command.
    Command* AsCommand(const Rtti::Type& type, void* value);
} // namespace FE::Commands
