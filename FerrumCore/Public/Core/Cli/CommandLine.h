#pragma once
#include <Core/Memory/Memory.h>
#include <Core/RTTI/Reflection.h>
#include <festd/span.h>
#include <festd/string.h>

namespace FE::Cli
{
    namespace Internal
    {
        struct ParserState;
        void Parse(void* parser, const Rtti::Type& parserType, std::pmr::memory_resource* allocator,
                   festd::span<const festd::string_view> commandLine);
    } // namespace Internal


    //! @brief Get the arguments of the current process without the path of the executable.
    festd::span<const festd::string_view> GetArgs();

    //! @brief Check if the command line of the current process contains exactly this argument, e.g. `--shader-packages`.
    //!
    //! This is meant for modules that read a flag without access to the parsed command line. Such a flag still has to be declared
    //! by a command, since commands reject unknown options.
    bool Check(festd::string_view argument);

    //! @brief Value of an option in arguments without the executable path, given as "--name value" or "--name=value".
    festd::optional<festd::string_view> GetValue(festd::span<const festd::string_view> args, festd::string_view argument);

    //! @brief Value of an option on the command line of the process, which Env::Init sets.
    festd::optional<festd::string_view> GetValue(festd::string_view argument);


    //! @brief Attribute that sets the name of a command or an option on the command line.
    struct Name final : public Rtti::MetaAttributeBase
    {
        constexpr explicit Name(const festd::ascii_view value)
            : m_value(value)
        {
        }

        festd::ascii_view m_value;
    };


    struct Command;
    struct Subcommand;
    struct Extension;


    //! @brief The parser or command that a subcommand belongs to, e.g. `Cli::Parent::Of<FerrumCli::CommandLine>()`.
    struct Parent final : public Rtti::MetaAttributeBase
    {
        //! @brief Make a subcommand belong to the parser or command `T`.
        template<class TParent>
        [[nodiscard]] static constexpr Parent Of()
        {
            static_assert(std::derived_from<TParent, Command>, "A subcommand's parent is a Cli::Parser or another command");

            Parent result;
            result.m_type = Rtti::TypeReference::Of<TParent>();
            return result;
        }

        //! @brief Check the subcommand when it is reflected; see Rtti::BindAttributes.
        template<class T>
        [[nodiscard]] constexpr Parent Bind() const
        {
            static_assert(std::derived_from<T, Subcommand>, "Cli::Parent marks types derived from Cli::Subcommand");
            return *this;
        }

        Rtti::TypeReference m_type;
    };


    //! @brief Attribute that sets the text shown for a command or an option in the help message.
    struct Description final : public Rtti::MetaAttributeBase
    {
        constexpr explicit Description(const festd::ascii_view value)
            : m_value(value)
        {
        }

        festd::ascii_view m_value;
    };


    //! @brief Adds the options of a Cli::Extension to a command type and to every command type derived from it, e.g.
    //! `Cli::Extends::Of<FerrumCli::Launch>()`.
    struct Extends final : public Rtti::MetaAttributeBase
    {
        //! @brief Add the options of an extension to the command `T`.
        template<class TCommand>
        [[nodiscard]] static constexpr Extends Of()
        {
            static_assert(std::derived_from<TCommand, Command>, "Cli::Extends names a command type");

            Extends result;
            result.m_type = Rtti::TypeReference::Of<TCommand>();
            return result;
        }

        //! @brief Check the extension when it is reflected; see Rtti::BindAttributes.
        template<class T>
        [[nodiscard]] constexpr Extends Bind() const
        {
            static_assert(std::derived_from<T, Extension>, "Cli::Extends marks types derived from Cli::Extension");
            return *this;
        }

        Rtti::TypeReference m_type;
    };


    //! @brief Attribute that sets the placeholder of an option's value in the help message.
    struct ValueName final : public Rtti::MetaAttributeBase
    {
        constexpr explicit ValueName(const festd::ascii_view value)
            : m_value(value)
        {
        }

        festd::ascii_view m_value;
    };


    //! @brief A command field that is set when its option is present on the command line.
    struct Flag final
    {
        explicit operator bool() const
        {
            return m_value;
        }

    private:
        friend Internal::ParserState;
        bool m_value = false;
    };


    //! @brief A command field that stores the value following its option on the command line.
    struct Option final
    {
        explicit operator bool() const
        {
            return m_hasValue;
        }

        //! @brief Get the value of the option. The option must be present.
        [[nodiscard]] festd::string_view Get() const
        {
            FE_Assert(m_hasValue);
            return m_value;
        }

    private:
        friend Internal::ParserState;
        festd::string_view m_value;
        bool m_hasValue = false;
    };


    //! @brief Base of everything that has options and subcommands: Parser and Subcommand.
    struct Command
    {
        FE_RTTI("01DDD116-D090-49E4-98B9-4100CFB50509");
        FE_RTTI_Reflect();

        //! @brief Get the parsed subcommand.
        //!
        //! @return The subcommand or nullptr if another one or none was specified.
        template<class T>
        [[nodiscard]] const T* GetSubcommand() const
        {
            return Rtti::Cast<const T*>(m_subcommand);
        }

        //! @brief Options of an extension of this command; every extension of a parsed command exists.
        template<class T>
        [[nodiscard]] const T* GetExtension() const
        {
            for (const Command* extension = m_extension; extension != nullptr; extension = extension->m_extension)
            {
                if (const T* result = Rtti::Cast<const T*>(extension))
                    return result;
            }

            return nullptr;
        }

        //! @brief Get the reflected type that declares the options of the command.
        [[nodiscard]] const Rtti::Type& GetCliType() const
        {
            FE_Assert(m_cliType != nullptr);
            return *m_cliType;
        }

        virtual ~Command() = default;

        const Command* m_subcommand = nullptr;

    private:
        friend Internal::ParserState;
        friend festd::pmr::string BuildHelp(std::pmr::memory_resource*, festd::string_view, const Command&);
        const Rtti::Type* m_cliType = nullptr;
        //! The first extension of a command, or the next extension of the same command.
        Command* m_extension = nullptr;
    };


    //! @brief Base of reflected types that declare a command, e.g. `ferrum run`.
    //!
    //! Fields of type Option and Flag are the options of the command. Name its parser or parent command with the Parent
    //! attribute.
    struct Subcommand : public Command
    {
        FE_RTTI("0F01E827-C9D9-43F0-8969-47BF6D035B82");
        FE_RTTI_Reflect();
    };


    //! @brief Options that several commands share, or that a project adds to an engine command; see Cli::Extends.
    struct Extension : public Command
    {
        FE_RTTI("B21FB13E-51AE-4894-95B8-2D570BF1F8E3");
        FE_RTTI_Reflect();
    };


    //! @brief Base of reflected types that declare the root of a command line.
    struct Parser : public Command
    {
        FE_RTTI("C3C49654-FE98-4CE6-B759-06D7EF4EAA0F");
        FE_RTTI_Reflect();

        //! @brief Check if the command line was parsed without errors.
        [[nodiscard]] bool IsValid() const
        {
            return m_error.empty();
        }

        //! @brief Get the description of the parse error. Empty if there was no error.
        [[nodiscard]] festd::string_view GetError() const
        {
            return m_error;
        }

    private:
        friend Internal::ParserState;
        festd::string_view m_error;
    };


    //! @brief Parse a command line.
    //!
    //! @param allocator   The allocator used for the subcommands and the error message.
    //! @param commandLine The arguments without the path of the executable.
    //!
    //! @tparam TParser    The type derived from Parser.
    //!
    //! @return The filled parser. Check Parser::IsValid before using it.
    template<class TParser>
        requires std::derived_from<TParser, Parser>
    TParser Parse(std::pmr::memory_resource* allocator, const festd::span<const festd::string_view> commandLine)
    {
        TParser result;
        Internal::Parse(&result, Rtti::GetType<TParser>(), allocator, commandLine);
        return result;
    }


    //! @brief Build the help message of a command from its reflected options and subcommands.
    festd::pmr::string BuildHelp(std::pmr::memory_resource* allocator, festd::string_view executableName, const Command& command);
} // namespace FE::Cli

FE_RTTI_Reflect(FE::Cli::Flag, "9FF56E68-8757-43E2-8826-ACF3419F16FD");
FE_RTTI_Reflect(FE::Cli::Option, "301BC248-FF31-43DB-B285-926623B3326F");
