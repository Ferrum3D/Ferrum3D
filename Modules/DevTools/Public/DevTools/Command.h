#pragma once
#include <Core/RTTI/Any.h>
#include <Core/RTTI/RTTI.h>
#include <festd/string.h>

namespace FE::Commands
{
    struct Context;


    enum class CommandFlags : uint32_t
    {
        kNone = 0,
        //! Never recorded in the history, e.g. undo and redo.
        kNoHistory = 1 << 0,
        //! Available in development game clients, not only in the editor.
        kRuntime = 1 << 1,
    };

    FE_ENUM_OPERATORS(CommandFlags);


    struct Command;


    //! @brief Console, script and protocol name of a command, e.g. "component.set".
    struct Name final : public Rtti::MetaAttributeBase
    {
        constexpr explicit Name(const festd::ascii_view name)
            : m_name(name)
        {
        }

        //! @brief Check the command type when it is reflected; see Rtti::BindAttributes.
        template<class T>
        [[nodiscard]] constexpr Name Bind() const
        {
            static_assert(std::derived_from<T, Command>, "Commands::Name marks types derived from Commands::Command");
            static_assert(std::is_default_constructible_v<T> && std::is_move_constructible_v<T>,
                          "Commands must be default constructible and movable");
            return *this;
        }

        festd::ascii_view m_name;
    };


    struct Description final : public Rtti::MetaAttributeBase
    {
        constexpr explicit Description(const festd::ascii_view text)
            : m_text(text)
        {
        }

        festd::ascii_view m_text;
    };


    struct Flags final : public Rtti::MetaAttributeBase
    {
        constexpr explicit Flags(const CommandFlags flags)
            : m_flags(flags)
        {
        }

        CommandFlags m_flags;
    };


    //! @brief Where a command came from; shown in the history and used to label transactions.
    enum class Source : uint8_t
    {
        kUi,
        kConsole,
        kScript,
        kKeyBinding,
        kAgent,
        kTest,
    };


    enum class ResultCode : uint8_t
    {
        kSuccess,
        kFailed,
        kInvalidArguments,
        kNotFound,
        //! The command changes state that the history cannot record.
        kNotUndoable,
    };


    struct Result final
    {
        ResultCode m_code = ResultCode::kSuccess;
        festd::string m_message;
        //! Optional output, e.g. the UUID of a created entity.
        Rtti::Any m_output;

        [[nodiscard]] bool IsSuccess() const
        {
            return m_code == ResultCode::kSuccess;
        }

        static Result Success()
        {
            return {};
        }

        static Result Failure(ResultCode code, festd::string message);
    };


    //! @brief Identifies one continuous edit, e.g. a drag; its commands merge into one undo step.
    struct InteractionID final
    {
        uint32_t m_value = 0;

        [[nodiscard]] bool IsValid() const
        {
            return m_value != 0;
        }

        friend bool operator==(InteractionID, InteractionID) = default;
    };


    struct RequestOptions final
    {
        Source m_source = Source::kUi;
        InteractionID m_interaction;
        //! Scripts report failures as errors of their own instead.
        bool m_logsFailure = true;
    };


    //! @brief A user-facing action; its reflected fields are its arguments.
    //!
    //! Commands run on the main thread at a world safe point and change state only through the documents of the context,
    //! which record undo operations. Re-running a command is not required to reproduce its effect; the history replays the
    //! recorded operations instead.
    struct Command
    {
        FE_RTTI("6BED9857-B351-49AF-AA4A-09240C83AC56");
        FE_RTTI_Reflect();

        virtual ~Command() = default;

        virtual Result Execute(Context& context);
    };
} // namespace FE::Commands
