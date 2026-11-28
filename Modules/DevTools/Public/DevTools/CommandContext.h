#pragma once
#include <DevTools/History.h>

namespace FE::Commands
{
    struct CommandHost;
    struct SelectionDocument;
    struct WorldDocument;


    //! @brief State a command executes against.
    struct Context final
    {
        CommandHost& m_host;
        WorldDocument& m_world;
        SelectionDocument& m_selection;
        //! Null when the command records nothing, e.g. undo and redo.
        History* m_history = nullptr;
        Source m_source = Source::kUi;
        //! Ops merge into the previous op while an interaction continues.
        bool m_allowMerge = false;

        [[nodiscard]] bool IsRecording() const
        {
            return m_history != nullptr;
        }

        void Record(const Rtti::TypeID op, const RecordWriter& payload, const RecordFlags flags = RecordFlags::kNone) const
        {
            if (m_history)
                m_history->Record(op, flags, payload, m_allowMerge);
        }
    };
} // namespace FE::Commands
