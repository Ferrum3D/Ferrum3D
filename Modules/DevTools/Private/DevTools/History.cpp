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

        // A saved state among the dropped undone transactions can no longer be reached.
        if (m_saved != kInvalidLogPosition && m_saved > m_cursor)
            m_saved = kInvalidLogPosition;

        m_log.Truncate(m_cursor);

        RecordWriter payload;
        payload.Write(source);
        payload.WriteName(label);
        m_openTransaction = m_log.Append(Ops::kTransaction, RecordFlags::kTransaction, m_nextTransaction++, payload.GetBytes());
        m_lastOp = kInvalidLogPosition;
        m_cursor = m_log.GetEnd();
    }


    void History::EndTransaction()
    {
        if (!IsTransactionOpen())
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


    void History::RollBack(const LogPosition position)
    {
        FE_Assert(IsTransactionOpen() && position > m_openTransaction);

        m_log.Truncate(position);
        const LogPosition last = m_log.GetPrevious(m_log.GetEnd());
        m_lastOp = last != kInvalidLogPosition && last > m_openTransaction ? last : kInvalidLogPosition;
        m_cursor = m_log.GetEnd();
    }


    bool History::CanUndo() const
    {
        if (IsTransactionOpen())
            return m_lastOp != kInvalidLogPosition || m_openTransaction > m_log.GetBegin();

        return m_cursor > m_log.GetBegin();
    }


    bool History::CanRedo() const
    {
        return !IsTransactionOpen() && m_cursor < m_log.GetEnd();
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

        m_cursor = transaction;

        for (uint32_t index = ops.size(); index > 0; --index)
        {
            const LogPosition position = ops[index - 1];
            const OpDecoder* decoder = m_ops->Find(m_log.GetHeader(position).m_op);
            RecordReader record(m_log.GetPayload(position));
            if (!decoder || !decoder->m_undo || !decoder->m_undo(context, record))
                return false;
        }

        return true;
    }


    bool History::Redo(OpContext& context)
    {
        if (!CanRedo())
            return false;

        const LogPosition transaction = m_cursor;
        const LogPosition end = FindTransactionEnd(transaction);
        m_cursor = end;

        for (LogPosition position = m_log.GetNext(transaction); position < end; position = m_log.GetNext(position))
        {
            const OpDecoder* decoder = m_ops->Find(m_log.GetHeader(position).m_op);
            RecordReader record(m_log.GetPayload(position));
            if (!decoder || !decoder->m_redo || !decoder->m_redo(context, record))
                return false;
        }

        return true;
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
