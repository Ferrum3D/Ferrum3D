#pragma once
#include <DevTools/Command.h>
#include <DevTools/RecordLog.h>

namespace FE::Commands
{
    struct SelectionDocument;
    struct WorldDocument;


    //! @brief Documents that undo and redo write to; ops never record while they are applied.
    struct OpContext final
    {
        WorldDocument* m_world = nullptr;
        SelectionDocument* m_selection = nullptr;
    };


    //! @brief Decodes and applies one type of record; registered per op TypeID.
    struct OpDecoder final
    {
        Rtti::TypeID m_op;
        festd::ascii_view m_name;
        bool (*m_undo)(OpContext& context, RecordReader& record) = nullptr;
        bool (*m_redo)(OpContext& context, RecordReader& record) = nullptr;
        //! Write the payload of a tail record combined with a newer record of the same op, keeping the tail's previous state.
        //! False when they do not merge, e.g. because they edit different targets. Null when the op never merges.
        bool (*m_merge)(RecordReader& tail, RecordReader& newer, RecordWriter& merged) = nullptr;
    };


    struct OpRegistry final
    {
        void Register(const OpDecoder& decoder);

        [[nodiscard]] const OpDecoder* Find(Rtti::TypeID op) const;

    private:
        festd::vector<OpDecoder> m_decoders;
    };


    struct TransactionInfo final
    {
        LogPosition m_position = kInvalidLogPosition;
        uint32_t m_id = 0;
        Source m_source = Source::kUi;
        Env::Name m_label;
        //! Undone transactions can be redone until a new transaction starts.
        bool m_isUndone = false;
    };


    //! @brief Linear undo history stored in a record log.
    //!
    //! A transaction is a header record followed by op records. Undo applies the ops of the transaction before the cursor in
    //! reverse order, redo applies the ops of the transaction at the cursor in order. Starting a transaction drops the
    //! undone transactions.
    struct History final
    {
        explicit History(const OpRegistry& ops)
            : m_ops(&ops)
        {
        }

        void BeginTransaction(Source source, Env::Name label);
        //! @brief Close the open transaction; a transaction without ops is removed.
        void EndTransaction();

        [[nodiscard]] bool IsTransactionOpen() const
        {
            return m_openTransaction != kInvalidLogPosition;
        }

        //! @brief Append an op to the open transaction, merging it into the last op when allowed and possible.
        void Record(Rtti::TypeID op, RecordFlags flags, const RecordWriter& payload, bool allowMerge);

        //! @brief Remove the records of the open transaction appended at or after a position, e.g. by a failed command.
        void RollBack(LogPosition position);

        [[nodiscard]] LogPosition GetEnd() const
        {
            return m_log.GetEnd();
        }

        [[nodiscard]] bool CanUndo() const;
        [[nodiscard]] bool CanRedo() const;

        //! @brief Undo the last applied transaction; stops at the first op that fails.
        bool Undo(OpContext& context);
        bool Redo(OpContext& context);

        //! @brief Visit transactions from the oldest; the callback returns false to stop.
        template<class TCallback>
        void VisitTransactions(TCallback&& callback) const
        {
            for (LogPosition position = m_log.GetBegin(); position < m_log.GetEnd(); position = m_log.GetNext(position))
            {
                const RecordHeader header = m_log.GetHeader(position);
                if (!festd::to_underlying(header.m_flags & RecordFlags::kTransaction))
                    continue;

                if (!callback(DescribeTransaction(position)))
                    return;
            }
        }

        [[nodiscard]] TransactionInfo DescribeTransaction(LogPosition position) const;

        //! @brief Remember the current state as saved; IsDirty compares later states with it.
        void MarkSaved();
        //! @brief Whether a transaction that changes documents separates the current state from the saved one.
        [[nodiscard]] bool IsDirty() const;

        //! @brief Evict the oldest transactions while the log is larger than this.
        void SetByteBudget(uint64_t byteBudget);

        [[nodiscard]] uint64_t GetByteSize() const
        {
            return m_log.GetByteSize();
        }

        [[nodiscard]] const RecordLog& GetLog() const
        {
            return m_log;
        }

        void Clear();

    private:
        //! @brief Header of the transaction that contains a record, or kInvalidLogPosition.
        LogPosition FindTransaction(LogPosition position) const;
        //! @brief First record after the ops of the transaction starting at a position.
        LogPosition FindTransactionEnd(LogPosition transaction) const;
        bool HasDocumentChanges(LogPosition begin, LogPosition end) const;
        void EnforceBudget();

        const OpRegistry* m_ops = nullptr;
        RecordLog m_log;
        //! End of the applied records; records after it belong to undone transactions.
        LogPosition m_cursor = 0;
        LogPosition m_openTransaction = kInvalidLogPosition;
        LogPosition m_lastOp = kInvalidLogPosition;
        LogPosition m_saved = 0;
        uint64_t m_byteBudget = 64 * 1024 * 1024;
        uint32_t m_nextTransaction = 1;
    };
} // namespace FE::Commands
