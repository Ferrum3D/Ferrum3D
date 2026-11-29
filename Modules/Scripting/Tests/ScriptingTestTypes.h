#pragma once
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/RTTI/Any.h>
#include <Core/RTTI/RTTI.h>
#include <festd/string.h>
#include <festd/variant.h>
#include <festd/vector.h>

namespace FE::Scripting::Tests
{
    enum class BlendMode : uint32_t
    {
        kAdd,
        kMultiply FE_ENUMNAME("Times"),
        kReplace,
    };


    struct ScriptLeaf final
    {
        int32_t m_count = 0;
        festd::string m_label;

        FE_RTTI_Reflect("EDD0135A-7ECB-4405-B835-EECC08A3210B");
    };


    struct ScriptOther final
    {
        float m_weight = 0.0f;

        FE_RTTI_Reflect("E23D3D66-8C62-4A95-8D01-1F0BEED28D77");
    };


    struct ScriptRoot final
    {
        bool m_enabled = false;
        int32_t m_signed = 0;
        uint8_t m_small = 0;
        float m_scale = 0.0f;
        double m_precise = 0.0;
        BlendMode m_blend = BlendMode::kAdd;
        festd::string m_name;
        Env::Name m_tag;
        Uuid m_id = Uuid::kNull;
        Vector3 m_offset = Vector3(0.0f);
        Quaternion m_rotation = Quaternion::kIdentity;
        Transform m_transform = Transform::Identity();
        int32_t m_fixed[3] = {};
        festd::vector<int32_t> m_numbers;
        festd::vector<ScriptLeaf> m_leaves;
        festd::variant<ScriptLeaf, ScriptOther> m_choice;
        Rtti::Any m_any;
        ScriptLeaf m_leaf;
        FE_SKIP_SERIALIZING int32_t m_runtimeValue = 0;

        FE_RTTI_Reflect("99492F06-4C16-4D62-8A06-4E6A3A787CE9");
    };
} // namespace FE::Scripting::Tests

FE_RTTI_Reflect(FE::Scripting::Tests::BlendMode, "38CBB883-F1F9-45B6-A786-90D56FA91100");
