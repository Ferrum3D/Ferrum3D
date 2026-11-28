#include <DevTools/CommandContext.h>
#include <DevTools/Ops.h>
#include <DevTools/SelectionDocument.h>

namespace FE::Commands
{
    namespace
    {
        void WriteEntities(RecordWriter& writer, const festd::span<const Uuid> entities)
        {
            writer.Write(static_cast<uint32_t>(entities.size()));
            writer.WriteBytes(entities.data(), static_cast<uint32_t>(entities.size_bytes()));
        }
    } // namespace


    bool SelectionDocument::IsSelected(const Uuid entity) const
    {
        return festd::find(m_entities, entity) != m_entities.end();
    }


    void SelectionDocument::Set(Context& context, const festd::span<const Uuid> entities)
    {
        RecordWriter record;
        WriteEntities(record, GetSelection());
        WriteEntities(record, entities);

        Write(entities);
        context.Record(Ops::kSelection, record, RecordFlags::kSoft);
    }


    void SelectionDocument::Write(const festd::span<const Uuid> entities)
    {
        m_entities.assign(entities.begin(), entities.end());
    }
} // namespace FE::Commands
