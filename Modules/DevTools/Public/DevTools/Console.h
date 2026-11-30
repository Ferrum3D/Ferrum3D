#pragma once
#include <Core/IO/Path.h>
#include <Core/Logging/Logger.h>
#include <Core/Threading/SpinLock.h>
#include <festd/string.h>
#include <festd/vector.h>

struct ImGuiInputTextCallbackData;

namespace FE::Commands
{
    struct ScriptHost;


    enum class ConsoleOrigin : uint8_t
    {
        //! Any other log message.
        kLog,
        //! Console input echoed back.
        kInput,
        //! Values, prints and errors of console input.
        kOutput,
    };


    struct ConsoleEntry final
    {
        uint64_t m_sequence = 0;
        Logger::Severity m_severity = Logger::Severity::kInfo;
        ConsoleOrigin m_origin = ConsoleOrigin::kLog;
        SourceLocation m_location;
        festd::string m_text;
    };


    //! @brief Marks the log messages of the current thread with an origin while it lives, e.g. the output of console input.
    struct ConsoleOriginScope final
    {
        explicit ConsoleOriginScope(ConsoleOrigin origin);
        ~ConsoleOriginScope();

        ConsoleOriginScope(const ConsoleOriginScope&) = delete;
        ConsoleOriginScope& operator=(const ConsoleOriginScope&) = delete;

        [[nodiscard]] static ConsoleOrigin GetCurrent();

        //! @brief Set the origin of the current thread's messages; returns the previous one.
        static ConsoleOrigin Exchange(ConsoleOrigin origin);

    private:
        ConsoleOrigin m_previous;
    };


    //! @brief Thread-safe ring of the newest log messages; the console window copies them on the main thread.
    struct ConsoleSink final : public Logger::SinkBase
    {
        explicit ConsoleSink(uint32_t capacity = 4096);

        void Log(Logger::Severity severity, SourceLocation sourceLocation, festd::string_view message) override;

        //! @brief Append the entries newer than a sequence number to a list, oldest first.
        //! @return The sequence number of the newest entry, or the given one when there is none.
        uint64_t CopySince(uint64_t sequence, festd::vector<ConsoleEntry>& result) const;

        void Clear();

    private:
        mutable Threading::SpinLock m_lock;
        festd::vector<ConsoleEntry> m_entries;
        uint32_t m_capacity = 0;
        //! Index of the oldest entry once the ring is full.
        uint32_t m_oldest = 0;
        uint64_t m_nextSequence = 1;
    };


    //! @brief Log view and Luau input line over a console sink and a script host.
    //!
    //! Enter submits the input, Tab completes names, Up and Down walk the input history, and clicking a message copies its
    //! source location.
    struct ConsoleWindow final
    {
        ConsoleWindow(ConsoleSink& sink, ScriptHost& scripts);

        //! @brief Draw the window; closing it clears isOpen.
        void Draw(const char* title, bool* isOpen);

        //! @brief Load the input history and save it after every submission; an empty path keeps it in memory.
        void SetHistoryFile(const IO::Path& path);

        //! @brief Whether the window or one of its children had focus when it was last drawn.
        [[nodiscard]] bool IsFocused() const
        {
            return m_isFocused;
        }

        //! @brief Give the input line keyboard focus the next time the window is drawn.
        void FocusInput()
        {
            m_focusInput = true;
        }

    private:
        struct Line final
        {
            ConsoleEntry m_entry;
            uint32_t m_repeats = 1;
        };

        static int32_t HandleInput(ImGuiInputTextCallbackData* data);

        void Update();
        void AddLine(ConsoleEntry&& entry);
        void DrawToolbar();
        void DrawLines();
        void DrawInput();
        void Submit();
        void SaveHistory() const;
        void ShowNote(festd::string_view text);
        [[nodiscard]] bool IsVisible(const Line& line) const;

        ConsoleSink* m_sink = nullptr;
        ScriptHost* m_scripts = nullptr;
        festd::vector<Line> m_lines;
        festd::vector<ConsoleEntry> m_incoming;
        festd::vector<uint32_t> m_visible;
        festd::vector<festd::string> m_candidates;
        festd::vector<festd::string> m_history;
        IO::Path m_historyFile;
        uint64_t m_lastSequence = 0;
        int32_t m_historyPosition = -1;
        char m_input[2048]{};
        char m_filter[128]{};
        festd::string m_hint;
        bool m_showInfo = true;
        bool m_showWarnings = true;
        bool m_showErrors = true;
        bool m_showDebug = false;
        bool m_consoleOnly = false;
        bool m_autoScroll = true;
        bool m_scrollToBottom = false;
        bool m_focusInput = true;
        bool m_isFocused = false;
    };
} // namespace FE::Commands
