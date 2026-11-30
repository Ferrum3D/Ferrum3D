#include <Core/IO/FileStream.h>
#include <Core/Utils/Icons.h>
#include <DevTools/Console.h>
#include <DevTools/ScriptHost.h>
#include <imgui.h>
#include <mutex>

namespace FE::Commands
{
    namespace
    {
        constexpr uint32_t kMaxLines = 4096;
        //! Lines dropped at once when the view is full, so the view does not move every line.
        constexpr uint32_t kDroppedLines = 512;
        constexpr uint32_t kMaxHistory = 200;

        thread_local ConsoleOrigin GOrigin = ConsoleOrigin::kLog;


        ImVec4 GetColor(const ConsoleEntry& entry)
        {
            if (entry.m_origin == ConsoleOrigin::kInput)
                return ImVec4(0.55f, 0.75f, 1.0f, 1.0f);

            switch (entry.m_severity)
            {
            case Logger::Severity::kTrace:
            case Logger::Severity::kDebug:
                return ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
            case Logger::Severity::kWarning:
                return ImVec4(0.97f, 0.82f, 0.49f, 1.0f);
            case Logger::Severity::kError:
            case Logger::Severity::kCritical:
                return ImVec4(1.0f, 0.45f, 0.45f, 1.0f);
            case Logger::Severity::kInfo:
                break;
            }

            return ImGui::GetStyleColorVec4(ImGuiCol_Text);
        }


        [[nodiscard]] bool IsCompletionByte(const char byte)
        {
            return ASCII::IsLetter(byte) || ASCII::IsDigit(byte) || byte == '_' || byte == '.';
        }


        //! @brief Byte offset where the name before a position starts, e.g. at "entity.cr" in "print(entity.cr".
        int32_t FindNameStart(const char* text, int32_t position)
        {
            while (position > 0 && IsCompletionByte(text[position - 1]))
                --position;

            return position;
        }


        uint32_t GetCommonPrefixSize(const festd::span<const festd::string> candidates)
        {
            uint32_t size = candidates[0].size();
            for (const festd::string& candidate : candidates)
            {
                uint32_t common = 0;
                while (common < size && common < candidate.size() && candidate.byte_at(common) == candidates[0].byte_at(common))
                    ++common;

                size = common;
            }

            return size;
        }
    } // namespace


    ConsoleOriginScope::ConsoleOriginScope(const ConsoleOrigin origin)
        : m_previous(Exchange(origin))
    {
    }


    ConsoleOriginScope::~ConsoleOriginScope()
    {
        Exchange(m_previous);
    }


    ConsoleOrigin ConsoleOriginScope::GetCurrent()
    {
        return GOrigin;
    }


    ConsoleOrigin ConsoleOriginScope::Exchange(const ConsoleOrigin origin)
    {
        const ConsoleOrigin previous = GOrigin;
        GOrigin = origin;
        return previous;
    }


    ConsoleSink::ConsoleSink(const uint32_t capacity)
        : m_capacity(Math::Max(capacity, 1u))
    {
        m_entries.reserve(m_capacity);
    }


    void ConsoleSink::Log(const Logger::Severity severity, const SourceLocation sourceLocation, const festd::string_view message)
    {
        const ConsoleOrigin origin = GOrigin;

        std::lock_guard lock{ m_lock };
        ConsoleEntry* entry = nullptr;
        if (m_entries.size() < m_capacity)
        {
            entry = &m_entries.push_back();
        }
        else
        {
            // Reusing the oldest entry keeps its text buffer, so a full ring stops allocating.
            entry = &m_entries[m_oldest];
            m_oldest = (m_oldest + 1) % m_capacity;
        }

        entry->m_sequence = m_nextSequence++;
        entry->m_severity = severity;
        entry->m_origin = origin;
        entry->m_location = sourceLocation;
        entry->m_text.assign(message.data(), message.size());
    }


    uint64_t ConsoleSink::CopySince(const uint64_t sequence, festd::vector<ConsoleEntry>& result) const
    {
        std::lock_guard lock{ m_lock };
        uint64_t newest = sequence;
        const uint32_t count = m_entries.size();
        for (uint32_t offset = 0; offset < count; ++offset)
        {
            const ConsoleEntry& entry = m_entries[(m_oldest + offset) % count];
            if (entry.m_sequence <= sequence)
                continue;

            result.push_back(entry);
            newest = entry.m_sequence;
        }

        return newest;
    }


    void ConsoleSink::Clear()
    {
        std::lock_guard lock{ m_lock };
        m_entries.clear();
        m_oldest = 0;
    }


    ConsoleWindow::ConsoleWindow(ConsoleSink& sink, ScriptHost& scripts)
        : m_sink(&sink)
        , m_scripts(&scripts)
    {
    }


    void ConsoleWindow::Draw(const char* title, bool* isOpen)
    {
        Update();

        ImGui::SetNextWindowSize(ImVec2(720.0f, 360.0f), ImGuiCond_FirstUseEver);
        m_isFocused = false;
        if (!ImGui::Begin(title, isOpen))
        {
            ImGui::End();
            return;
        }

        m_isFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

        DrawToolbar();
        ImGui::Separator();

        const ImGuiStyle& style = ImGui::GetStyle();
        float footer = style.ItemSpacing.y + ImGui::GetFrameHeightWithSpacing();
        if (!m_hint.empty())
            footer += ImGui::GetTextLineHeightWithSpacing();

        if (ImGui::BeginChild("Lines", ImVec2(0.0f, -footer), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar))
            DrawLines();

        ImGui::EndChild();
        ImGui::Separator();
        DrawInput();
        ImGui::End();
    }


    void ConsoleWindow::SetHistoryFile(const IO::Path& path)
    {
        m_historyFile = path;
        m_history.clear();
        if (path.empty())
            return;

        auto file = IO::FileStream::Open(path, IO::OpenMode::kReadOnly);
        if (!file || (*file)->Length() > Constants::kMaxU32)
            return;

        festd::vector<char> bytes(static_cast<uint32_t>((*file)->Length()));
        if ((*file)->ReadToBuffer(bytes.data(), bytes.size()) != bytes.size() || !UTF8::IsValid(bytes.data(), bytes.size()))
            return;

        uint32_t start = 0;
        for (uint32_t index = 0; index <= bytes.size(); ++index)
        {
            if (index < bytes.size() && bytes[index] != '\n')
                continue;

            uint32_t end = index;
            if (end > start && bytes[end - 1] == '\r')
                --end;

            if (end > start)
                m_history.push_back(festd::string{ bytes.data() + start, end - start });

            start = index + 1;
        }

        while (m_history.size() > kMaxHistory)
            m_history.erase(m_history.begin());
    }


    void ConsoleWindow::Update()
    {
        m_incoming.clear();
        m_lastSequence = m_sink->CopySince(m_lastSequence, m_incoming);
        for (ConsoleEntry& entry : m_incoming)
            AddLine(std::move(entry));

        m_incoming.clear();
    }


    void ConsoleWindow::AddLine(ConsoleEntry&& entry)
    {
        if (!m_lines.empty())
        {
            Line& last = m_lines.back();
            const bool isRepeat = last.m_entry.m_severity == entry.m_severity && last.m_entry.m_origin == entry.m_origin
                && last.m_entry.m_text == entry.m_text;
            if (isRepeat && entry.m_origin != ConsoleOrigin::kInput)
            {
                ++last.m_repeats;
                return;
            }
        }

        if (m_lines.size() >= kMaxLines)
            m_lines.erase(m_lines.begin(), m_lines.begin() + kDroppedLines);

        Line& line = m_lines.push_back();
        line.m_entry = std::move(entry);
        if (m_autoScroll)
            m_scrollToBottom = true;
    }


    void ConsoleWindow::DrawToolbar()
    {
        if (ImGui::Button("Clear"))
            m_lines.clear();

        ImGui::SameLine();
        ImGui::Checkbox("Info", &m_showInfo);
        ImGui::SameLine();
        ImGui::Checkbox("Warnings", &m_showWarnings);
        ImGui::SameLine();
        ImGui::Checkbox("Errors", &m_showErrors);
        ImGui::SameLine();
        ImGui::Checkbox("Debug", &m_showDebug);
        ImGui::SameLine();
        ImGui::Checkbox("Console only", &m_consoleOnly);
        ImGui::SetItemTooltip("Show only console input and its output");
        ImGui::SameLine();
        ImGui::Checkbox("Auto-scroll", &m_autoScroll);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(Math::Max(ImGui::GetContentRegionAvail().x, 80.0f));
        ImGui::InputTextWithHint("##Filter", "Filter", m_filter, sizeof(m_filter));
    }


    void ConsoleWindow::DrawLines()
    {
        m_visible.clear();
        for (uint32_t index = 0; index < m_lines.size(); ++index)
        {
            if (IsVisible(m_lines[index]))
                m_visible.push_back(index);
        }

        for (const uint32_t index : m_visible)
        {
            const Line& line = m_lines[index];
            ImGui::PushID(static_cast<int32_t>(index));
            ImGui::PushStyleColor(ImGuiCol_Text, GetColor(line.m_entry));
            if (line.m_repeats > 1)
            {
                ImGui::TextDisabled("(%u)", line.m_repeats);
                ImGui::SameLine();
            }

            const festd::string& text = line.m_entry.m_text;
            ImGui::TextUnformatted(text.data(), text.data() + text.size());
            ImGui::PopStyleColor();

            const SourceLocation& location = line.m_entry.m_location;
            const bool hasLocation = location.m_fileName != nullptr && location.m_fileName[0] != 0;
            if (hasLocation && ImGui::IsItemHovered())
                ImGui::SetTooltip("%s(%u)\nClick to copy the location", location.m_fileName, location.m_lineNumber);

            if (hasLocation && ImGui::IsItemClicked())
            {
                const festd::fixed_string reference = Fmt::FixedFormat("{}({})", location.m_fileName, location.m_lineNumber);
                ImGui::SetClipboardText(reference.c_str());
            }

            ImGui::PopID();
        }

        if (m_scrollToBottom || (m_autoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY()))
            ImGui::SetScrollHereY(1.0f);

        m_scrollToBottom = false;
    }


    void ConsoleWindow::DrawInput()
    {
        if (!m_hint.empty())
            ImGui::TextDisabled("%s", m_hint.c_str());

        if (m_focusInput)
        {
            ImGui::SetKeyboardFocusHere();
            m_focusInput = false;
        }

        constexpr ImGuiInputTextFlags kFlags =
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_CallbackHistory;
        ImGui::SetNextItemWidth(-FLT_MIN);
        const char* hint = FE_ICON_CONSOLE " Luau, e.g. sel().name or entity.create(\"Lamp\")";
        if (ImGui::InputTextWithHint("##Input", hint, m_input, sizeof(m_input), kFlags, &ConsoleWindow::HandleInput, this))
        {
            Submit();
            ImGui::SetKeyboardFocusHere(-1);
        }

        const festd::string_view input{ m_input };
        if (!m_scripts->DescribeCall(input, m_hint))
            m_hint.clear();
    }


    void ConsoleWindow::Submit()
    {
        const festd::string_view input = festd::string_view{ m_input }.strip();
        if (input.empty())
            return;

        m_scripts->Submit(input);

        const festd::string entry{ input };
        if (m_history.empty() || m_history.back() != entry)
            m_history.push_back(entry);

        while (m_history.size() > kMaxHistory)
            m_history.erase(m_history.begin());

        SaveHistory();
        m_historyPosition = -1;
        m_input[0] = 0;
        m_scrollToBottom = true;
    }


    void ConsoleWindow::SaveHistory() const
    {
        if (m_historyFile.empty())
            return;

        auto file = IO::FileStream::Open(m_historyFile, IO::OpenMode::kCreate);
        if (!file)
            return;

        for (const festd::string& entry : m_history)
        {
            (*file)->WriteFromBuffer(entry.data(), entry.size());
            (*file)->WriteFromBuffer("\n", 1);
        }
    }


    void ConsoleWindow::ShowNote(const festd::string_view text)
    {
        ConsoleEntry entry;
        entry.m_origin = ConsoleOrigin::kOutput;
        entry.m_text = text;
        AddLine(std::move(entry));
    }


    bool ConsoleWindow::IsVisible(const Line& line) const
    {
        const ConsoleEntry& entry = line.m_entry;
        if (m_consoleOnly && entry.m_origin == ConsoleOrigin::kLog)
            return false;

        bool isShown = true;
        switch (entry.m_severity)
        {
        case Logger::Severity::kTrace:
        case Logger::Severity::kDebug:
            isShown = m_showDebug;
            break;
        case Logger::Severity::kInfo:
            isShown = m_showInfo || entry.m_origin == ConsoleOrigin::kInput;
            break;
        case Logger::Severity::kWarning:
            isShown = m_showWarnings;
            break;
        case Logger::Severity::kError:
        case Logger::Severity::kCritical:
            isShown = m_showErrors;
            break;
        }

        if (!isShown)
            return false;

        return m_filter[0] == 0 || festd::string_view{ entry.m_text }.find(festd::string_view{ m_filter }) != entry.m_text.end();
    }


    int32_t ConsoleWindow::HandleInput(ImGuiInputTextCallbackData* data)
    {
        auto& window = *static_cast<ConsoleWindow*>(data->UserData);
        if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion)
        {
            const festd::string_view beforeCursor{ data->Buf, static_cast<uint32_t>(data->CursorPos) };
            window.m_scripts->Complete(beforeCursor, window.m_candidates);
            if (window.m_candidates.empty())
                return 0;

            const int32_t start = FindNameStart(data->Buf, data->CursorPos);
            const festd::span<const festd::string> candidates{ window.m_candidates.data(), window.m_candidates.size() };
            const uint32_t prefixSize = GetCommonPrefixSize(candidates);
            data->DeleteChars(start, data->CursorPos - start);
            data->InsertChars(start, candidates[0].data(), candidates[0].data() + prefixSize);
            if (candidates.size() == 1)
                return 0;

            festd::string note;
            for (const festd::string& candidate : candidates)
            {
                if (!note.empty())
                    note += "   ";

                note.append(candidate.data(), candidate.size());
            }

            window.ShowNote(note);
            return 0;
        }

        if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory && !window.m_history.empty())
        {
            const auto count = static_cast<int32_t>(window.m_history.size());
            int32_t& position = window.m_historyPosition;
            if (data->EventKey == ImGuiKey_UpArrow)
                position = position < 0 ? count - 1 : Math::Max(position - 1, 0);
            else if (data->EventKey == ImGuiKey_DownArrow && position >= 0)
                position = position + 1 < count ? position + 1 : -1;

            data->DeleteChars(0, data->BufTextLen);
            if (position >= 0)
            {
                const festd::string& entry = window.m_history[position];
                data->InsertChars(0, entry.data(), entry.data() + entry.size());
            }
        }

        return 0;
    }
} // namespace FE::Commands
