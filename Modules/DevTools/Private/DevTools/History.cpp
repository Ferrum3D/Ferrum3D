#include <Core/Logging/Logger.h>
#include <DevTools/History.h>
#include <DevTools/Ops.h>

namespace FE::Commands
{
    namespace
    {
        bool IsTransactionHeader(const RecordHeader& header)
        {
            return festd::to_underlying(header.m_flags & RecordFlags::kTransaction) != 0;
        }


        bool IsSoft(const RecordHeader& header)
        {
            return festd::to_underlying(header.m_flags & RecordFlags::kSoft) != 0;
        }
    } // namespace


    void OpRegistry::Register(const OpDecoder& decoder)
    {
        FE_Assert(Find(decoder.m_op) == nullptr, "Ops are registered once");
        m_decoders.push_back(decoder);
    }


    const OpDecoder* OpRegistry::Find(const Rtti::TypeID op) const
    {
        for (const OpDecoder& decoder : m_decoders)
        {
            if (decoder.m_op == op)
                return &decoder;
        }

        return nullptr;
    }


    void History::BeginTransaction(const Source source, const Env::Name label)
    {
        FE_Assert(!IsTransactionOpen());

        m_transactionSource = source;
        m_transactionLabel = label;
        m_isTransactionPending = true;
        m_lastOp = kInvalidLogPosition;
    }


    void History::WriteTransactionHeader()
    {
        // A saved state among the dropped undone transactions can no longer be reached.
        if (m_saved != kInvalidLogPosition && m_saved > m_cursor)
            m_saved = kInvalidLogPosition;

        m_log.Truncate(m_cursor);

        RecordWriter payload;
        payload.Write(m_transactionSource);
        payload.WriteName(m_transactionLabel);
        m_openTransaction = m_log.Append(Ops::kTransaction, RecordFlags::kTransaction, m_nextTransaction++, payload.GetBytes());
        m_isTransactionPending = false;
        m_lastOp = kInvalidLogPosition;
        m_cursor = m_log.GetEnd();
    }


    void History::EndTransaction()
    {
        m_isTransactionPending = false;
        if (m_openTransaction == kInvalidLogPosition)
            return;

        if (m_log.GetNext(m_openTransaction) == m_log.GetEnd())
            m_log.Truncate(m_openTransaction);

        m_openTransaction = kInvalidLogPosition;
        m_lastOp = kInvalidLogPosition;
        m_cursor = m_log.GetEnd();
        EnforceBudget();
    }


    void History::Record(const Rtti::TypeID op, const RecordFlags flags, const RecordWriter& payload, const bool allowMerge)
    {
        FE_Assert(IsTransactionOpen(), "Ops are recorded in transactions");
        if (m_isTransactionPending)
            WriteTransactionHeader();

        const uint32_t transaction = m_log.GetHeader(m_openTransaction).m_transaction;
        const OpDecoder* decoder = allowMerge && m_lastOp != kInvalidLogPosition ? m_ops->Find(op) : nullptr;
        if (decoder && decoder->m_merge && m_log.GetHeader(m_lastOp).m_op == op)
        {
            RecordReader tail(m_log.GetPayload(m_lastOp));
            RecordReader newer(payload.GetBytes());
            RecordWriter merged;
            if (decoder->m_merge(tail, newer, merged))
            {
                m_log.Truncate(m_lastOp);
                m_lastOp = m_log.Append(op, flags, transaction, merged.GetBytes());
                m_cursor = m_log.GetEnd();
                return;
            }
        }

        m_lastOp = m_log.Append(op, flags, transaction, payload.GetBytes());
        m_cursor = m_log.GetEnd();
    }


    void History::RollBack(const LogPosition position, OpContext& context)
    {
        FE_Assert(IsTransactionOpen());
        if (m_openTransaction == kInvalidLogPosition)
            return;

        // The documents already hold the effects of these ops, so they are undone before their records go.
        festd::vector<LogPosition> ops;
        const LogPosition first = Math::Max(position, m_log.GetNext(m_openTransaction));
        for (LogPosition op = first; op < m_log.GetEnd(); op = m_log.GetNext(op))
            ops.push_back(op);

        for (uint32_t index = ops.size(); index > 0; --index)
        {
            if (!ApplyOp(context, ops[index - 1], true))
                Logger::LogError("A failed command could not revert all of its changes");
        }

        // A header written by the failed command goes too; the transaction waits for an op again.
        if (position <= m_openTransaction)
        {
            m_log.Truncate(m_openTransaction);
            m_openTransaction = kInvalidLogPosition;
            m_isTransactionPending = true;
            m_lastOp = kInvalidLogPosition;
            m_cursor = m_log.GetEnd();
            return;
        }

        m_log.Truncate(first);
        const LogPosition last = m_log.GetPrevious(m_log.GetEnd());
        m_lastOp = last != kInvalidLogPosition && last > m_openTransaction ? last : kInvalidLogPosition;
        m_cursor = m_log.GetEnd();
    }


    bool History::CanUndo() const
    {
        if (m_openTransaction != kInvalidLogPosition)
            return m_lastOp != kInvalidLogPosition || m_openTransaction > m_log.GetBegin();

        return m_cursor > m_log.GetBegin();
    }


    bool History::CanRedo() const
    {
        return m_openTransaction == kInvalidLogPosition && m_cursor < m_log.GetEnd();
    }


    bool History::Undo(OpContext& context)
    {
        EndTransaction();
        if (!CanUndo())
            return false;

        const LogPosition transaction = FindTransaction(m_log.GetPrevious(m_cursor));
        if (transaction == kInvalidLogPosition)
            return false;

        festd::vector<LogPosition> ops;
        for (LogPosition position = m_log.GetNext(transaction); position < m_cursor; position = m_log.GetNext(position))
            ops.push_back(position);

        if (!ApplyOps(context, ops, true))
            return false;

        m_cursor = transaction;
        return true;
    }


    bool History::Redo(OpContext& context)
    {
        EndTransaction();
        if (!CanRedo())
            return false;

        const LogPosition transaction = m_cursor;
        const LogPosition end = FindTransactionEnd(transaction);

        festd::vector<LogPosition> ops;
        for (LogPosition position = m_log.GetNext(transaction); position < end; position = m_log.GetNext(position))
            ops.push_back(position);

        if (!ApplyOps(context, ops, false))
            return false;

        m_cursor = end;
        return true;
    }


    bool History::ApplyOp(OpContext& context, const LogPosition position, const bool isUndo) const
    {
        const OpDecoder* decoder = m_ops->Find(m_log.GetHeader(position).m_op);
        if (decoder == nullptr)
            return false;

        RecordReader record(m_log.GetPayload(position));
        const auto apply = isUndo ? decoder->m_undo : decoder->m_redo;
        return apply && apply(context, record);
    }


    bool History::ApplyOps(OpContext& context, const festd::span<const LogPosition> ops, const bool isUndo) const
    {
        const uint32_t count = static_cast<uint32_t>(ops.size());
        uint32_t applied = 0;
        for (; applied < count; ++applied)
        {
            const LogPosition position = isUndo ? ops[count - 1 - applied] : ops[applied];
            if (!ApplyOp(context, position, isUndo))
                break;
        }

        if (applied == count)
            return true;

        // Revert newest first, so the documents return to the state before this undo or redo.
        for (uint32_t index = applied; index > 0; --index)
        {
            const LogPosition position = isUndo ? ops[count - index] : ops[index - 1];
            if (!ApplyOp(context, position, !isUndo))
                Logger::LogError("A failed {} could not revert all of its changes", isUndo ? "undo" : "redo");
        }

        return false;
    }


    TransactionInfo History::DescribeTransaction(const LogPosition position) const
    {
        const RecordHeader header = m_log.GetHeader(position);
        FE_AssertDebug(IsTransactionHeader(header));

        TransactionInfo info;
        info.m_position = position;
        info.m_id = header.m_transaction;
        info.m_isUndone = position >= m_cursor;

        RecordReader payload(m_log.GetPayload(position));
        info.m_source = payload.Read<Source>();
        payload.ReadName(info.m_label);
        return info;
    }


    void History::MarkSaved()
    {
        m_saved = m_cursor;
    }


    bool History::IsDirty() const
    {
        if (m_saved == kInvalidLogPosition || m_saved < m_log.GetBegin())
            return true;

        return HasDocumentChanges(Math::Min(m_saved, m_cursor), Math::Max(m_saved, m_cursor));
    }


    void History::SetByteBudget(const uint64_t byteBudget)
    {
        m_byteBudget = byteBudget;
        EnforceBudget();
    }


    void History::Clear()
    {
        m_log.Clear();
        m_cursor = m_log.GetEnd();
        m_saved = m_cursor;
        m_openTransaction = kInvalidLogPosition;
        m_lastOp = kInvalidLogPosition;
    }


    LogPosition History::FindTransaction(LogPosition position) const
    {
        while (position != kInvalidLogPosition && !IsTransactionHeader(m_log.GetHeader(position)))
            position = m_log.GetPrevious(position);

        return position;
    }


    LogPosition History::FindTransactionEnd(const LogPosition transaction) const
    {
        LogPosition position = m_log.GetNext(transaction);
        while (position < m_log.GetEnd() && !IsTransactionHeader(m_log.GetHeader(position)))
            position = m_log.GetNext(position);

        return position;
    }


    bool History::HasDocumentChanges(const LogPosition begin, const LogPosition end) const
    {
        for (LogPosition position = begin; position < end; position = m_log.GetNext(position))
        {
            const RecordHeader header = m_log.GetHeader(position);
            if (!IsTransactionHeader(header) && !IsSoft(header))
                return true;
        }

        return false;
    }


    void History::EnforceBudget()
    {
        // Only applied transactions are evicted, so undone transactions remain redoable.
        while (m_log.GetByteSize() > m_byteBudget)
        {
            const LogPosition next = FindTransactionEnd(m_log.GetBegin());
            if (next >= m_cursor || next >= m_log.GetEnd())
                return;

            m_log.EvictBefore(next);
        }
    }
} // namespace FE::Commands
