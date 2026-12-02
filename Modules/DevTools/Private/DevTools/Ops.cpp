#include <DevTools/CommandHost.h>
#include <DevTools/Ops.h>

namespace FE::Commands
{
    namespace
    {
        //! Keep the payload up to the end of the tail's previous state and take the newer record's new state.
        void MergeTail(const RecordReader& tail, const RecordReader& newer, RecordWriter& merged)
        {
            const festd::span<const std::byte> newerPayload = newer.GetPayload();
            merged.WriteBytes(tail.GetPayload().data(), tail.GetOffset());
            merged.WriteBytes(newerPayload.data() + newer.GetOffset(),
                              static_cast<uint32_t>(newerPayload.size()) - newer.GetOffset());
        }


        bool SkipString(RecordReader& record)
        {
            festd::string_view value;
            return record.ReadString(value);
        }


        bool ApplyComponent(OpContext& context, RecordReader& record, const bool redo)
        {
            const Uuid entity = record.Read<Uuid>();
            const Rtti::TypeID type = record.Read<Rtti::TypeID>();
            if (redo)
                record.SkipValue();

            Rtti::Any value;
            if (!record.ReadValue(value))
                return false;

            return context.m_world->WriteComponent(entity, type, value);
        }


        bool MergeComponent(RecordReader& tail, RecordReader& newer, RecordWriter& merged)
        {
            const bool sameEntity = tail.Read<Uuid>() == newer.Read<Uuid>();
            const bool sameComponent = tail.Read<Rtti::TypeID>() == newer.Read<Rtti::TypeID>();
            if (!sameEntity || !sameComponent || !tail.SkipValue() || !newer.SkipValue())
                return false;

            MergeTail(tail, newer, merged);
            return true;
        }


        bool ApplyComponentValue(OpContext& context, RecordReader& record, const bool redo)
        {
            const Uuid entity = record.Read<Uuid>();
            const Rtti::TypeID component = record.Read<Rtti::TypeID>();
            festd::string_view path;
            if (!record.ReadString(path))
                return false;

            if (redo)
                record.SkipValue();

            Rtti::Any value;
            if (!record.ReadValue(value))
                return false;

            return context.m_world->WriteComponentValue(entity, component, path, value);
        }


        bool MergeComponentValue(RecordReader& tail, RecordReader& newer, RecordWriter& merged)
        {
            const bool sameEntity = tail.Read<Uuid>() == newer.Read<Uuid>();
            const bool sameComponent = tail.Read<Rtti::TypeID>() == newer.Read<Rtti::TypeID>();
            festd::string_view tailPath;
            festd::string_view newerPath;
            if (!sameEntity || !sameComponent || !tail.ReadString(tailPath) || !newer.ReadString(newerPath))
                return false;

            if (tailPath != newerPath || !tail.SkipValue() || !newer.SkipValue())
                return false;

            MergeTail(tail, newer, merged);
            return true;
        }


        bool ApplyEntities(OpContext& context, RecordReader& record, const bool redo)
        {
            const auto kind = record.Read<Ops::EntitiesKind>();
            const Uuid registry = record.Read<Uuid>();
            const Uuid root = record.Read<Uuid>();

            const bool create = (kind == Ops::EntitiesKind::kCreated) == redo;
            if (!create)
                return context.m_world->EraseEntity(root);

            Rtti::Any value;
            if (!record.ReadValue(value))
                return false;

            const auto* entities = value.TryGet<Framework::EntityCollection>();
            return entities && context.m_world->WriteEntities(registry, *entities);
        }


        bool ApplyRename(OpContext& context, RecordReader& record, const bool redo)
        {
            const Uuid entity = record.Read<Uuid>();
            if (redo)
                SkipString(record);

            Env::Name name;
            if (!record.ReadName(name))
                return false;

            return context.m_world->WriteName(entity, name);
        }


        bool MergeRename(RecordReader& tail, RecordReader& newer, RecordWriter& merged)
        {
            if (tail.Read<Uuid>() != newer.Read<Uuid>() || !SkipString(tail) || !SkipString(newer))
                return false;

            MergeTail(tail, newer, merged);
            return true;
        }


        bool ApplyParent(OpContext& context, RecordReader& record, const bool redo)
        {
            const Uuid entity = record.Read<Uuid>();
            const Uuid before = record.Read<Uuid>();
            const Uuid after = record.Read<Uuid>();
            return record.IsValid() && context.m_world->WriteParent(entity, redo ? after : before);
        }


        bool ApplyActive(OpContext& context, RecordReader& record, const bool redo)
        {
            const Uuid entity = record.Read<Uuid>();
            const uint8_t before = record.Read<uint8_t>();
            const uint8_t after = record.Read<uint8_t>();
            return record.IsValid() && context.m_world->WriteActive(entity, (redo ? after : before) != 0);
        }


        bool ApplyService(OpContext& context, RecordReader& record, const bool redo)
        {
            const Rtti::TypeID service = record.Read<Rtti::TypeID>();
            if (redo)
                record.SkipValue();

            Rtti::Any configuration;
            if (!record.ReadValue(configuration))
                return false;

            return context.m_world->WriteServiceConfiguration(service, configuration);
        }


        bool MergeService(RecordReader& tail, RecordReader& newer, RecordWriter& merged)
        {
            if (tail.Read<Rtti::TypeID>() != newer.Read<Rtti::TypeID>() || !tail.SkipValue() || !newer.SkipValue())
                return false;

            MergeTail(tail, newer, merged);
            return true;
        }


        bool ReadEntities(RecordReader& record, festd::vector<Uuid>& entities)
        {
            const uint32_t count = record.Read<uint32_t>();
            if (!record.IsValid() || count > record.GetPayload().size() / sizeof(Uuid))
                return false;

            entities.resize(count);
            return record.ReadBytes(entities.data(), count * static_cast<uint32_t>(sizeof(Uuid)));
        }


        bool ApplySelection(OpContext& context, RecordReader& record, const bool redo)
        {
            festd::vector<Uuid> before;
            festd::vector<Uuid> after;
            if (!ReadEntities(record, before) || !ReadEntities(record, after))
                return false;

            context.m_selection->Write(redo ? after : before);
            return true;
        }


        template<bool (*TApply)(OpContext&, RecordReader&, bool)>
        OpDecoder MakeDecoder(const Rtti::TypeID op, const festd::ascii_view name,
                              bool (*merge)(RecordReader&, RecordReader&, RecordWriter&) = nullptr)
        {
            OpDecoder decoder;
            decoder.m_op = op;
            decoder.m_name = name;
            decoder.m_undo = [](OpContext& context, RecordReader& record) {
                return TApply(context, record, false);
            };
            decoder.m_redo = [](OpContext& context, RecordReader& record) {
                return TApply(context, record, true);
            };
            decoder.m_merge = merge;
            return decoder;
        }
    } // namespace


    void RegisterBuiltinOps(OpRegistry& registry)
    {
        registry.Register(MakeDecoder<ApplyComponent>(Ops::kComponent, "Component", MergeComponent));
        registry.Register(MakeDecoder<ApplyComponentValue>(Ops::kComponentValue, "Component value", MergeComponentValue));
        registry.Register(MakeDecoder<ApplyEntities>(Ops::kEntities, "Entities"));
        registry.Register(MakeDecoder<ApplyRename>(Ops::kRename, "Rename", MergeRename));
        registry.Register(MakeDecoder<ApplyParent>(Ops::kParent, "Parent"));
        registry.Register(MakeDecoder<ApplyActive>(Ops::kActive, "Active"));
        registry.Register(MakeDecoder<ApplyService>(Ops::kService, "Service", MergeService));
        registry.Register(MakeDecoder<ApplySelection>(Ops::kSelection, "Selection"));
    }
} // namespace FE::Commands
