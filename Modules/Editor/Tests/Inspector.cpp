#include <AssetBuilder/Reflection.gen.h>
#include <Core/IO/AssetFile.h>
#include <Core/RTTI/ReflectionContext.h>
#include <Editor/Controls.h>
#include <Framework/Entities/EntityWorldAsset.h>
#include <GameFramework/Components/CameraComponent.h>
#include <GameFramework/Components/LightComponents.h>
#include <GameFramework/Components/TransformComponents.h>
#include <GameFramework/Reflection.gen.h>
#include <Graphics/Reflection.gen.h>
#include <filesystem>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

using namespace FE;

namespace
{
    using Values = festd::vector<festd::variant<int32_t, festd::string>>;


    Editor::InspectorEdit MakeEdit(const Editor::InspectorEdit::Kind kind, const std::initializer_list<Rtti::PathStep> path,
                                   const uint32_t index = 0)
    {
        Editor::InspectorEdit edit;
        edit.m_kind = kind;
        edit.m_path.assign(path.begin(), path.end());
        edit.m_index = index;
        return edit;
    }


    const Rtti::FieldInfo& FindField(const Rtti::Type& type, const festd::ascii_view name)
    {
        for (const Rtti::FieldInfo& field : type.m_fields)
        {
            if (field.m_name == name)
                return field;
        }

        FE_DebugBreak();
        return type.m_fields[0];
    }
} // namespace


TEST(EditorInspector, EditsApplyThroughValuePaths)
{
    const Rtti::Type& type = Rtti::ResolveType<Values>();
    Values values;

    ASSERT_TRUE(MakeEdit(Editor::InspectorEdit::Kind::kInsertElement, {}, 0).Apply(type, &values));
    ASSERT_EQ(values.size(), 1u);
    EXPECT_EQ(values[0].index(), 0u);

    const Rtti::PathStep element{ Rtti::PathStep::Kind::kElement, 0 };
    ASSERT_TRUE(MakeEdit(Editor::InspectorEdit::Kind::kSetAlternative, { element }, 1).Apply(type, &values));
    ASSERT_EQ(values[0].index(), 1u);

    Editor::InspectorEdit text =
        MakeEdit(Editor::InspectorEdit::Kind::kSetString, { element, { Rtti::PathStep::Kind::kAlternative, 1 } });
    text.m_text = "hello";
    ASSERT_TRUE(text.Apply(type, &values));
    EXPECT_EQ(festd::get<festd::string>(values[0]), "hello");

    // An edit recorded for the previous alternative no longer resolves.
    Editor::InspectorEdit stale =
        MakeEdit(Editor::InspectorEdit::Kind::kAssign, { element, { Rtti::PathStep::Kind::kAlternative, 0 } });
    stale.m_size = sizeof(int32_t);
    EXPECT_FALSE(stale.Apply(type, &values));

    ASSERT_TRUE(MakeEdit(Editor::InspectorEdit::Kind::kEraseElement, {}, 0).Apply(type, &values));
    EXPECT_TRUE(values.empty());
    EXPECT_FALSE(MakeEdit(Editor::InspectorEdit::Kind::kEraseElement, {}, 0).Apply(type, &values));
}


TEST(EditorInspector, DynamicValuesChangeTypeAndEditTheirFields)
{
    const Rtti::Type& componentType = Rtti::GetType<GameFramework::TransformComponent>();
    Rtti::Any value;

    Editor::InspectorEdit setType = MakeEdit(Editor::InspectorEdit::Kind::kSetDynamicType, {});
    setType.m_dynamicType = &componentType;
    ASSERT_TRUE(setType.Apply(Rtti::GetType<Rtti::Any>(), &value));
    ASSERT_NE(value.TryGet<GameFramework::TransformComponent>(), nullptr);

    const Rtti::FieldInfo& local = FindField(componentType, "m_local");
    const uint32_t fieldIndex = static_cast<uint32_t>(&local - componentType.m_fields.data());
    Editor::InspectorEdit assign =
        MakeEdit(Editor::InspectorEdit::Kind::kAssign,
                 { { Rtti::PathStep::Kind::kDynamic, 0 }, { Rtti::PathStep::Kind::kField, fieldIndex } });
    const Transform transform = Transform::Translation(Vector3(1, 2, 3));
    assign.m_size = sizeof(Transform);
    memcpy(assign.m_value, &transform, sizeof(Transform));
    ASSERT_TRUE(assign.Apply(Rtti::GetType<Rtti::Any>(), &value));
    EXPECT_EQ(value.TryGet<GameFramework::TransformComponent>()->m_local, transform);

    Editor::InspectorEdit clear = MakeEdit(Editor::InspectorEdit::Kind::kSetDynamicType, {});
    ASSERT_TRUE(clear.Apply(Rtti::GetType<Rtti::Any>(), &value));
    EXPECT_FALSE(value.HasValue());
}


TEST(EditorInspector, HandlesAndAssetReferencesAreEditable)
{
    const Rtti::Type& type = Rtti::ResolveType<IO::Link<Framework::EntityWorldAsset>>();
    ASSERT_NE(type.TryGetAttribute<IO::AssetReference>(), nullptr);

    IO::Link<Framework::EntityWorldAsset> link;
    Editor::InspectorEdit edit = MakeEdit(Editor::InspectorEdit::Kind::kSetHandle, {});
    edit.m_handle = Uuid::Random();
    ASSERT_TRUE(edit.Apply(type, &link));
    EXPECT_EQ(link.GetAssetID(), edit.m_handle);
}


TEST(EditorInspector, DrawsAuthoredWorldDefinitionWithoutEditing)
{
    CallLinkerAnchor_GameFramework();
    CallLinkerAnchor_Graphics();
    CallLinkerAnchor_AssetBuilder();

    const std::filesystem::path path =
        std::filesystem::path(__FILE__).parent_path() / "../../../Samples/GameSample/Assets/World.asset";
    IO::AssetFile file;
    ASSERT_TRUE(IO::LoadAssetDefinition(IO::Path(path.generic_string().c_str()), file));
    ASSERT_FALSE(file.m_artifacts.empty());
    const Rtti::Any& definition = file.m_artifacts.front().m_buildSettings;
    ASSERT_TRUE(definition.Is<Framework::EntityWorldAsset>());

    ImGui::SetAllocatorFunctions(
        [](const size_t size, void*) {
            return Memory::DefaultAllocate(size);
        },
        [](void* pointer, void*) {
            Memory::DefaultFree(pointer);
        });
    ImGuiContext* context = ImGui::CreateContext();
    const auto destroy = festd::defer([context] {
        ImGui::DestroyContext(context);
    });

    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(800, 600);
    io.DeltaTime = 1.0f / 60.0f;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    for (uint32_t frame = 0; frame < 2; ++frame)
    {
        ImGui::NewFrame();
        ImGui::Begin("Inspector");

        // Every nested value is drawn, which covers all shapes used by the world definition.
        Editor::InspectorContext inspector;
        inspector.m_expandAll = true;
        Editor::InspectorEdit edit;
        EXPECT_FALSE(Editor::DrawReflectedValue(*definition.GetType(), definition.GetValue(), edit, inspector));
        EXPECT_EQ(edit.m_kind, Editor::InspectorEdit::Kind::kNone);

        ImGui::End();
        ImGui::EndFrame();
    }
}


TEST(EditorInspector, ResetRestoresTheFieldDefault)
{
    CallLinkerAnchor_GameFramework();

    const Rtti::Type& type = Rtti::GetType<GameFramework::CameraComponent>();
    GameFramework::CameraComponent camera;
    const float defaultFov = camera.m_fovY;
    camera.m_fovY = 0.5f;
    camera.m_nearPlane = 2.0f;

    const Rtti::FieldInfo& fov = FindField(type, "m_fovY");
    const uint32_t fieldIndex = static_cast<uint32_t>(&fov - type.m_fields.data());
    ASSERT_TRUE(MakeEdit(Editor::InspectorEdit::Kind::kResetToDefault, { { Rtti::PathStep::Kind::kField, fieldIndex } })
                    .Apply(type, &camera));
    EXPECT_EQ(camera.m_fovY, defaultFov);
    EXPECT_EQ(camera.m_nearPlane, 2.0f);

    // An edit of the whole value resets every field.
    ASSERT_TRUE(MakeEdit(Editor::InspectorEdit::Kind::kResetToDefault, {}).Apply(type, &camera));
    EXPECT_EQ(camera.m_nearPlane, GameFramework::CameraComponent{}.m_nearPlane);
}


TEST(EditorInspector, DrawersResolveByAttributeAndType)
{
    CallLinkerAnchor_Graphics();

    const Rtti::Type& quaternion = Rtti::GetType<Quaternion>();
    const Editor::PropertyDrawer* euler = Editor::FindPropertyDrawer(quaternion);
    ASSERT_NE(euler, nullptr);
    EXPECT_FALSE(euler->m_isMultiRow);

    const Editor::PropertyDrawer* transform = Editor::FindPropertyDrawer(Rtti::GetType<Transform>());
    ASSERT_NE(transform, nullptr);
    EXPECT_TRUE(transform->m_isMultiRow);

    // An attribute of the field selects a drawer for a type that has none.
    const Rtti::Type& light = Rtti::GetType<Graphics::LocalLightParameters>();
    const Rtti::Type& floatType = Rtti::GetType<float>();
    EXPECT_EQ(Editor::FindPropertyDrawer(floatType), nullptr);
    const Editor::PropertyDrawer* temperature = Editor::FindPropertyDrawer(floatType, &FindField(light, "m_temperature"));
    ASSERT_NE(temperature, nullptr);
    EXPECT_EQ(temperature->m_attribute, TypeNameHash<Editor::Temperature>);
    EXPECT_EQ(Editor::FindPropertyDrawer(floatType, &FindField(light, "m_intensity")), nullptr);

    // Games replace drawers by type; later registrations win.
    static bool s_drawn = false;
    Editor::PropertyDrawer custom;
    custom.m_type = quaternion.m_id;
    custom.m_draw = [](const Editor::PropertyContext&) {
        s_drawn = true;
    };
    const Editor::PropertyDrawer original = *euler;
    Editor::RegisterPropertyDrawer(custom);
    EXPECT_EQ(Editor::FindPropertyDrawer(quaternion)->m_draw, custom.m_draw);
    Editor::RegisterPropertyDrawer(original);
    EXPECT_EQ(Editor::FindPropertyDrawer(quaternion)->m_draw, original.m_draw);
    EXPECT_FALSE(s_drawn);
}


TEST(EditorInspector, EveryEngineComponentHasControls)
{
    CallLinkerAnchor_GameFramework();
    CallLinkerAnchor_Graphics();

    uint32_t components = 0;
    for (const Rtti::Type& type : Rtti::TypeRegistry::GetTypes())
    {
        const bool isGameFramework = type.m_qualifiedName.starts_with("FE::GameFramework::");
        if (!isGameFramework || !type.m_name.ends_with("Component"))
            continue;

        ++components;
        const Rtti::Type* missing = Editor::FindMissingPropertyControl(type);
        const std::string_view missingName = missing ? missing->m_qualifiedName : std::string_view{};
        EXPECT_EQ(missing, nullptr) << std::string(type.m_qualifiedName) << " shows " << std::string(missingName);
    }

    EXPECT_GE(components, 8u);
}


TEST(EditorInspector, DrawsInlinedTransformsAndAttributeControlsWithoutEditing)
{
    CallLinkerAnchor_GameFramework();

    ImGui::SetAllocatorFunctions(
        [](const size_t size, void*) {
            return Memory::DefaultAllocate(size);
        },
        [](void* pointer, void*) {
            Memory::DefaultFree(pointer);
        });
    ImGuiContext* context = ImGui::CreateContext();
    const auto destroy = festd::defer([context] {
        ImGui::DestroyContext(context);
    });

    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(800, 600);
    io.DeltaTime = 1.0f / 60.0f;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;

    const GameFramework::TransformComponent transform{ Transform::Create(Vector3(1, 2, 3), Quaternion::RotationY(0.5f), 2.0f) };
    const GameFramework::CameraComponent camera;
    for (uint32_t frame = 0; frame < 2; ++frame)
    {
        ImGui::NewFrame();
        ImGui::Begin("Inspector");

        Editor::InspectorContext inspector;
        inspector.m_expandAll = true;
        Editor::InspectorEdit edit;
        EXPECT_FALSE(Editor::DrawReflectedValue(Rtti::GetType<GameFramework::TransformComponent>(), &transform, edit, inspector));
        EXPECT_FALSE(Editor::DrawReflectedValue(Rtti::GetType<GameFramework::CameraComponent>(), &camera, edit, inspector));

        ImGui::End();
        ImGui::EndFrame();
    }
}


TEST(EditorInspector, RejectedFloatEditsClampToTheValidationLimit)
{
    CallLinkerAnchor_GameFramework();

    const Rtti::Type& type = Rtti::GetType<GameFramework::SpotLightComponent>();
    ASSERT_NE(type.m_validate, nullptr);

    GameFramework::SpotLightComponent light;
    light.m_innerAngle = 0.2f;
    light.m_outerAngle = 0.5f;
    ASSERT_TRUE(light.Validate());

    // The inner angle cannot exceed the outer one, a limit that depends on another field.
    const Rtti::FieldInfo& inner = FindField(type, "m_innerAngle");
    const uint32_t fieldIndex = static_cast<uint32_t>(&inner - type.m_fields.data());
    Editor::InspectorEdit edit = MakeEdit(Editor::InspectorEdit::Kind::kAssign, { { Rtti::PathStep::Kind::kField, fieldIndex } });
    const float requested = 1.0f;
    edit.m_size = sizeof(float);
    memcpy(edit.m_value, &requested, sizeof(float));

    ASSERT_TRUE(edit.ApplyValid(type, &light));
    EXPECT_TRUE(light.Validate());
    EXPECT_NEAR(light.m_innerAngle, light.m_outerAngle, 1e-5f);

    // At the limit, a further drag changes nothing.
    EXPECT_FALSE(edit.ApplyValid(type, &light));
    EXPECT_NEAR(light.m_innerAngle, light.m_outerAngle, 1e-5f);

    const float allowed = 0.3f;
    memcpy(edit.m_value, &allowed, sizeof(float));
    ASSERT_TRUE(edit.ApplyValid(type, &light));
    EXPECT_EQ(light.m_innerAngle, allowed);
}


TEST(EditorInspector, NamesAreSplitIntoWords)
{
    CallLinkerAnchor_Graphics();

    EXPECT_EQ(Editor::GetDisplayName(Rtti::GetType<Graphics::LocalLightParameters>()), "Local Light Parameters");
    EXPECT_EQ(Editor::GetDisplayName(Rtti::GetType<GameFramework::TransformComponent>()), "Transform Component");

    const Rtti::Type& unit = Rtti::ResolveType<Graphics::LightUnit>();
    EXPECT_EQ(Editor::GetEnumLabel(unit, static_cast<int64_t>(Graphics::LightUnit::kLumen)), "Lumen");
    EXPECT_EQ(Editor::GetEnumLabel(unit, static_cast<int64_t>(Graphics::LightUnit::kCandela)), "Candela");

    const Rtti::Type& colorMode = Rtti::ResolveType<Graphics::LightColorMode>();
    EXPECT_EQ(Editor::GetEnumLabel(colorMode, static_cast<int64_t>(Graphics::LightColorMode::kRGB)), "RGB");
    EXPECT_EQ(Editor::GetEnumLabel(unit, 12345), "12345");
}


TEST(EditorInspector, TypedNumbersAreAlwaysFinite)
{
    // Every ImGui number field parses typed text here; non-finite results keep the previous value.
    float value = 1.0f;
    EXPECT_FALSE(ImGui::DataTypeApplyFromText("inf", ImGuiDataType_Float, &value, "%f", nullptr));
    EXPECT_FALSE(ImGui::DataTypeApplyFromText("nan", ImGuiDataType_Float, &value, "%f", nullptr));
    EXPECT_FALSE(ImGui::DataTypeApplyFromText("1e39", ImGuiDataType_Float, &value, "%f", nullptr));
    EXPECT_EQ(value, 1.0f);

    double precise = 1.0;
    EXPECT_FALSE(ImGui::DataTypeApplyFromText("-inf", ImGuiDataType_Double, &precise, "%f", nullptr));
    EXPECT_FALSE(ImGui::DataTypeApplyFromText("1e400", ImGuiDataType_Double, &precise, "%f", nullptr));
    EXPECT_EQ(precise, 1.0);

    EXPECT_TRUE(ImGui::DataTypeApplyFromText("2.5", ImGuiDataType_Float, &value, "%f", nullptr));
    EXPECT_EQ(value, 2.5f);
}
