#include <AssetBuilder/AssetFile.h>
#include <AssetBuilder/AssetPipeline.h>
#include <Core/IO/Artifact.h>
#include <Core/IO/AssetManager.h>
#include <Core/IO/MemoryStream.h>
#include <Core/Serialization/BinarySerialization.h>
#include <Core/Threading/Thread.h>
#include <Editor/CameraMovementSystem.h>
#include <Editor/Controls.h>
#include <Editor/Gizmos.h>
#include <Framework/Entities/EntityWorldAsset.h>
#include <Framework/Entities/WorldTimeService.h>
#include <GameFramework/Components/CameraComponent.h>
#include <GameFramework/Components/CameraMovementComponent.h>
#include <GameFramework/Components/LightComponents.h>
#include <GameFramework/Components/MeshComponent.h>
#include <GameFramework/Components/PostProcessComponent.h>
#include <GameFramework/Components/TransformComponents.h>
#include <GameFramework/Services/WorldGraphicsSceneService.h>
#include <GameFramework/Systems/CameraMovementSystem.h>
#include <GameFramework/Systems/CameraSystem.h>
#include <GameFramework/Systems/MeshSystem.h>
#include <GameFramework/Systems/PostProcessSystem.h>
#include <GameFramework/Systems/TransformationSystem.h>
#include <Graphics/Features/PostProcess/Exposure.h>
#include <gtest/gtest.h>
#include <imgui.h>

using namespace FE;
using namespace FE::Framework;
using namespace FE::GameFramework;

namespace
{
    template<class T>
    IO::Link<T> BuildCameraInputAsset(const IO::Path& directory, const char* name, const T& value)
    {
        const IO::Path path = directory / name;
        EXPECT_TRUE(AssetBuilder::ImportAsset({ {}, path, Rtti::GetTypeID<T>() }));
        AssetBuilder::AssetFile file;
        EXPECT_TRUE(AssetBuilder::LoadAssetFile(path, file));
        file.m_artifacts.front().m_buildSettings.Emplace<T>(value);
        const auto id = file.m_artifacts.front().m_assetId;
        EXPECT_TRUE(AssetBuilder::SaveAssetFile(path, file));
        EXPECT_TRUE(AssetBuilder::ImportAsset({ {}, path, Rtti::GetTypeID<T>() }));
        EXPECT_TRUE(AssetBuilder::BuildAsset({ path, {}, directory }));
        return IO::Link<T>(id);
    }


    struct CameraInputBackend final : Input::Core::Backend
    {
        Input::Core::KeyboardState m_keyboard;
        Input::Core::MouseState m_mouse;
        uint32_t m_updates = 0;
        festd::span<const Input::Core::DeviceKind> EnumerateDevices() const override
        {
            return {};
        }
        void Update() override
        {
            ++m_updates;
        }
        const Input::Core::KeyboardState& GetKeyboardState() const override
        {
            return m_keyboard;
        }
        const Input::Core::MouseState& GetMouseState() const override
        {
            return m_mouse;
        }
    };


    struct TestView final : Graphics::View
    {
        explicit TestView(Graphics::Scene* scene = nullptr)
            : View(scene)
        {
        }


        void Update(Graphics::Core::FrameGraphBlackboard&) override {}


        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }
    };


    struct TestMeshes final : MeshSceneBridge
    {
        uint32_t m_created = 0, m_destroyed = 0;
        std::atomic<uint32_t> m_updates = 0;
        Matrix3x4 m_matrices[1024];
        Matrix3x4 m_matrix = Matrix3x4::kIdentity;
        uint32_t m_mobilityUpdates = 0;
        LifecycleResult Create(MeshComponent& component) override
        {
            component.m_handles.push_back({ ++m_created, 1 });
            return LifecycleResult::kSucceeded;
        }


        void Destroy(MeshComponent& component) override
        {
            m_destroyed += component.m_handles.size();
            component.m_handles.clear();
        }


        void UpdateModel(MeshComponent&) override
        {
            EXPECT_TRUE(Threading::IsMainThread());
        }


        void UpdateMobility(MeshComponent& component, const Graphics::MeshMobility mobility) override
        {
            EXPECT_TRUE(Threading::IsMainThread());
            ++m_mobilityUpdates;
            component.m_mobility = mobility;
        }


        void UpdateTransform(const MeshComponent& component, const Matrix3x4& matrix) override
        {
            ++m_updates;
            const uint32_t handle = component.m_handles.front().m_value;
            m_matrices[handle] = matrix;
            if (handle == 1)
                m_matrix = matrix;
        }
    };


    struct TestScene final : Graphics::Scene
    {
        TestScene()
            : Scene(nullptr)
        {
        }


        Graphics::View* CreateView() override
        {
            m_views.push_back(Memory::DefaultNew<TestView>(this));
            return m_views.back().Get();
        }


        Rc<Graphics::View> CreateChildView() override
        {
            return Rc<Graphics::View>(Memory::DefaultNew<TestView>(this));
        }


        void DestroyView(Graphics::View* view) override
        {
            const auto found = festd::find_if(m_views.begin(), m_views.end(), [view](const Rc<Graphics::View>& candidate) {
                return candidate.Get() == view;
            });
            FE_Assert(found != m_views.end());
            m_views.erase(found);
        }


        uint32_t GetViewCount() const override
        {
            return m_views.size();
        }


        Graphics::View* GetView(uint32_t index) const override
        {
            return m_views[index].Get();
        }

    private:
        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }

        festd::vector<Rc<Graphics::View>> m_views;
    };


    struct TestSceneService final : WorldGraphicsSceneService
    {
    protected:
        Graphics::Scene* CreateScene() override
        {
            return Memory::DefaultNew<TestScene>();
        }


        MeshSceneBridge* CreateMeshBridge(Graphics::Scene&) override
        {
            return Memory::DefaultNew<TestMeshes>();
        }
    };


    struct GraphicsFixture : testing::Test
    {
        TestSceneService m_scene;
        EntityWorld m_world;
        TransformationSystem m_transforms;
        CameraSystem m_camera;
        MeshSystem m_mesh;
        Uuid m_meshUuid = Uuid::Random(), m_cameraUuid = Uuid::Random();

        TestMeshes& Meshes()
        {
            return static_cast<TestMeshes&>(m_scene.GetMeshes());
        }


        Graphics::View& CameraView()
        {
            return *m_world.Find(m_cameraUuid)->FindComponent<const CameraComponent>()->m_view;
        }


        void SetUp() override
        {
            m_world.AddService(m_scene);
            m_world.AddSystem(m_transforms);
            m_world.AddSystem(m_camera);
            m_world.AddSystem(m_mesh);
            auto& registry = m_world.CreateRegistry();
            EntityCommandList commands(m_world);
            const auto mesh = commands.CreateEntity(registry, {}, m_meshUuid);
            commands.AddComponent(mesh, TransformComponent{ Transform::Translation(Vector3(1, 2, 3)) });
            commands.AddComponent<MeshComponent>(mesh);
            const auto camera = commands.CreateEntity(registry, {}, m_cameraUuid);
            commands.AddComponent(camera, TransformComponent{ Transform::Translation(Vector3(0, 3, -8)) });
            commands.AddComponent<CameraComponent>(camera);
            m_world.Submit(std::move(commands));
            ASSERT_TRUE(m_world.CommitBootstrap());
        }


        void TearDown() override
        {
            m_world.Clear();
            m_world.RemoveSystem(m_mesh);
            m_world.RemoveSystem(m_camera);
            m_world.RemoveSystem(m_transforms);
            m_world.RemoveService(m_scene);
        }


        void Tick()
        {
            m_world.BeginUpdate();
            m_world.SchedulePhase(GameFramework::Phases::Transformation);
            m_world.SchedulePhase(GameFramework::Phases::GraphicsExtraction);
            ASSERT_TRUE(m_world.ExecuteSchedule());
            ASSERT_TRUE(m_world.EndUpdate());
        }
    };
} // namespace


TEST_F(GraphicsFixture, DerivesMeshMobilityFromDynamicTags)
{
    const auto mobility = [this] {
        return m_world.Find(m_meshUuid)->FindComponent<const MeshComponent>()->m_mobility;
    };

    Tick();
    EXPECT_EQ(mobility(), Graphics::MeshMobility::kStatic);
    EXPECT_EQ(Meshes().m_mobilityUpdates, 0);

    EntityCommandList tag(m_world);
    tag.AddComponent<DynamicTagComponent>(m_world.Find(m_meshUuid)->GetID());
    m_world.Submit(std::move(tag));
    Tick();
    EXPECT_EQ(mobility(), Graphics::MeshMobility::kDynamic);
    EXPECT_EQ(Meshes().m_mobilityUpdates, 1);

    EntityCommandList untag(m_world);
    untag.RemoveComponent<DynamicTagComponent>(m_world.Find(m_meshUuid)->GetID());
    m_world.Submit(std::move(untag));
    Tick();
    EXPECT_EQ(mobility(), Graphics::MeshMobility::kStatic);
    EXPECT_EQ(Meshes().m_mobilityUpdates, 2);
}


TEST_F(GraphicsFixture, ExtractsChangedMatricesAndSkipsUnchangedChunks)
{
    Tick();
    EXPECT_EQ(Meshes().m_created, 1);
    EXPECT_FLOAT_EQ(Meshes().m_matrix.GetTranslation().x, 1);
    EXPECT_FLOAT_EQ(CameraView().GetViewMatrix().m_32, 8);
    const auto updates = Meshes().m_updates.load();
    Tick();
    EXPECT_EQ(Meshes().m_updates.load(), updates);
    EXPECT_EQ(m_world.GetScheduleDiagnostics().m_callbacks, 0);
    EntityCommandList commands(m_world);
    commands.ReplaceComponent(m_world.Find(m_meshUuid)->GetID(), TransformComponent{ Transform::Translation(Vector3(9, 0, 0)) });
    CameraComponent camera;
    camera.m_fovY = 0.5f;
    commands.ReplaceComponent(m_world.Find(m_cameraUuid)->GetID(), camera);
    commands.ReplaceComponent(m_world.Find(m_cameraUuid)->GetID(),
                              TransformComponent{ Transform::Translation(Vector3(0, 4, -12)) });
    m_world.Submit(std::move(commands));
    Tick();
    EXPECT_FLOAT_EQ(Meshes().m_matrix.GetTranslation().x, 9);
    EXPECT_FLOAT_EQ(CameraView().GetViewMatrix().m_31, -4);
    EXPECT_FLOAT_EQ(CameraView().GetViewMatrix().m_32, 12);
    const auto projection = Matrix4x4::Projection(0.5f, 16.0f / 9.0f, 0.01f, 1000);
    EXPECT_FLOAT_EQ(CameraView().GetProjectionMatrix().m_11, projection.m_11);
}


TEST_F(GraphicsFixture, AuthoredInputMovesEveryCameraBeforeTransformAndGraphicsExtraction)
{
    const IO::Path directory = IO::Path(FE_GAME_ASSET_TEST_OUTPUT) / Fmt::Format("CameraInput-{}", Uuid::Random());
    Input::Action move;
    move.m_type = Input::ActionType::kVector2;
    move.m_processor = Memory::DefaultNew<Input::ContinuousActionProcessor>();
    const auto moveLink = BuildCameraInputAsset(directory, "move.asset", move);
    Input::Action elevate;
    elevate.m_type = Input::ActionType::kScalar;
    elevate.m_processor = Memory::DefaultNew<Input::ContinuousActionProcessor>();
    const auto elevateLink = BuildCameraInputAsset(directory, "elevate.asset", elevate);
    Input::MappingTable table;
    Input::ActionMapping mapping;
    mapping.m_action = moveLink;
    mapping.m_bindings = { Input::Binding::WASD() };
    table.m_mappings.push_back(mapping);
    mapping.m_action = elevateLink;
    Input::Binding elevateBinding;
    elevateBinding.m_source =
        Input::Axis1DBinding{ Input::Control::Key(Input::Core::Key::kQ), Input::Control::Key(Input::Core::Key::kE) };
    mapping.m_bindings = { elevateBinding };
    table.m_mappings.push_back(mapping);
    const auto tableLink = BuildCameraInputAsset(directory, "table.asset", table);
    IO::ArtifactStore::SetCatalogSource(directory);
    IO::AssetManager::Init();
    Framework::WorldTimeService time;
    Input::WorldInputService input;
    CameraMovementSystem movementSystem;
    auto* backend = Memory::DefaultNew<CameraInputBackend>();
    backend->m_keyboard.m_keyDownMap.set(87).set(69);
    input.SetBackend(festd::unique_ptr<Input::Core::Backend>(backend));
    m_world.AddService(time);
    m_world.AddService(input);
    m_world.AddSystem(movementSystem);
    auto cleanup = festd::defer([&] {
        m_world.Clear();
        m_world.RemoveSystem(movementSystem);
        m_world.RemoveService(input);
        m_world.RemoveService(time);
        IO::AssetManager::Shutdown();
    });

    const IO::Asset<Input::MappingTable> tableAsset = IO::AssetManager::Load(tableLink);
    for (uint32_t iteration = 0; iteration < 5000 && tableAsset.GetState() == IO::AssetState::kLoading; ++iteration)
    {
        IO::AssetManager::Tick();
        Threading::Sleep(1);
    }

    ASSERT_TRUE(tableAsset);
    CameraMovementComponent movement;
    (void)input.Activate(tableLink);
    movement.m_moveAction = moveLink;
    movement.m_elevateAction = elevateLink;
    EntityCommandList commands(m_world);
    commands.AddComponent(m_world.Find(m_cameraUuid)->GetID(), movement);
    const Uuid secondUuid = Uuid::Random();
    const auto second = commands.CreateEntity(m_world.Find(m_cameraUuid)->GetRegistry(), {}, secondUuid);
    commands.AddComponent<TransformComponent>(second);
    commands.AddComponent<CameraComponent>(second);
    commands.AddComponent(second, movement);
    m_world.Submit(std::move(commands));
    for (uint32_t iteration = 0; iteration < 5000; ++iteration)
    {
        IO::AssetManager::Tick();
        ASSERT_TRUE(m_world.CommitBootstrap());
        const auto* firstEntity = m_world.Find(m_cameraUuid);
        if (firstEntity && firstEntity->FindComponent<const CameraMovementComponent>() && m_world.Find(secondUuid))
            break;

        Threading::Sleep(1);
    }

    ASSERT_NE(m_world.Find(m_cameraUuid), nullptr);
    ASSERT_NE(m_world.Find(secondUuid), nullptr);
    m_world.BeginUpdate();
    ASSERT_TRUE(m_world.SchedulePhase(GameFramework::Phases::Input));
    ASSERT_TRUE(m_world.SchedulePhase(GameFramework::Phases::Transformation));
    ASSERT_TRUE(m_world.SchedulePhase(GameFramework::Phases::GraphicsExtraction));
    ASSERT_TRUE(m_world.ExecuteSchedule());
    ASSERT_TRUE(m_world.EndUpdate());
    EXPECT_EQ(backend->m_updates, 1);
    const float distance = movement.m_moveSpeed * time.GetDeltaSeconds();
    const auto* firstTransform = m_world.Find(m_cameraUuid)->FindComponent<const TransformComponent>();
    const auto* secondTransform = m_world.Find(secondUuid)->FindComponent<const TransformComponent>();
    ASSERT_NE(firstTransform, nullptr);
    ASSERT_NE(secondTransform, nullptr);
    EXPECT_FLOAT_EQ(firstTransform->m_local.Translation().z, -8 + distance);
    EXPECT_FLOAT_EQ(firstTransform->m_local.Translation().y, 3 + distance);
    EXPECT_FLOAT_EQ(secondTransform->m_local.Translation().z, distance);
    EXPECT_FLOAT_EQ(secondTransform->m_local.Translation().y, distance);
    EXPECT_FLOAT_EQ(CameraView().GetViewMatrix().m_32, 8 - distance);
    EXPECT_FLOAT_EQ(CameraView().GetViewMatrix().m_31, -3 - distance);
    backend->m_keyboard.m_keyDownMap.reset();
    const Matrix4x4 view = CameraView().GetViewMatrix();
    m_world.BeginUpdate();
    ASSERT_TRUE(m_world.SchedulePhase(GameFramework::Phases::Input));
    ASSERT_TRUE(m_world.SchedulePhase(GameFramework::Phases::Transformation));
    ASSERT_TRUE(m_world.SchedulePhase(GameFramework::Phases::GraphicsExtraction));
    ASSERT_TRUE(m_world.ExecuteSchedule());
    ASSERT_TRUE(m_world.EndUpdate());
    EXPECT_EQ(backend->m_updates, 2);
    EXPECT_EQ(m_world.GetScheduleDiagnostics().m_callbacks, 2);
    EXPECT_TRUE(Math::CmpEqual(CameraView().GetViewMatrix(), view));

    backend->m_keyboard.m_keyDownMap.set(87);
    time.SetPaused(true);
    m_world.BeginUpdate();
    ASSERT_TRUE(m_world.SchedulePhase(GameFramework::Phases::Input));
    ASSERT_TRUE(m_world.SchedulePhase(GameFramework::Phases::Transformation));
    ASSERT_TRUE(m_world.SchedulePhase(GameFramework::Phases::GraphicsExtraction));
    ASSERT_TRUE(m_world.ExecuteSchedule());
    ASSERT_TRUE(m_world.EndUpdate());
    EXPECT_FLOAT_EQ(time.GetDeltaSeconds(), 0);
    EXPECT_GT(input.GetFrame().Read(movement.m_moveAction).y, 0);
    EXPECT_TRUE(Math::CmpEqual(CameraView().GetViewMatrix(), view));
}


TEST_F(GraphicsFixture, EditorCameraUsesMappedInputWhilePausedAndPublishesAfterIdle)
{
    const IO::Path directory = IO::Path(FE_GAME_ASSET_TEST_OUTPUT) / Fmt::Format("EditorInput-{}", Uuid::Random());
    Input::Action move;
    move.m_type = Input::ActionType::kVector2;
    move.m_processor = Memory::DefaultNew<Input::ContinuousActionProcessor>();
    const auto moveLink = BuildCameraInputAsset(directory, "move.asset", move);
    Input::Action boost;
    boost.m_type = Input::ActionType::kBoolean;
    boost.m_processor = Memory::DefaultNew<Input::ContinuousActionProcessor>();
    const auto boostLink = BuildCameraInputAsset(directory, "boost.asset", boost);
    Input::MappingTable table;
    Input::ActionMapping mapping;
    mapping.m_action = moveLink;
    mapping.m_bindings = { Input::Binding::WASD() };
    mapping.m_bindings.front().m_conditions = { Input::Control::MouseButton(1) };
    table.m_mappings.push_back(mapping);
    mapping.m_action = boostLink;
    Input::Binding binding;
    binding.m_source = Input::ButtonBinding{ Input::Control::Key(Input::Core::Key::kLeftShift) };
    mapping.m_bindings = { binding };
    table.m_mappings.push_back(mapping);
    const auto tableLink = BuildCameraInputAsset(directory, "mappings.asset", table);
    IO::ArtifactStore::SetCatalogSource(directory);
    IO::AssetManager::Init();
    WorldTimeService time;
    Input::WorldInputService input;
    Editor::CameraMovementSystem movementSystem;
    auto* backend = Memory::DefaultNew<CameraInputBackend>();
    input.SetBackend(festd::unique_ptr<Input::Core::Backend>(backend));
    m_world.AddService(time);
    m_world.AddService(input);
    m_world.AddSystem(movementSystem);
    const auto cleanup = festd::defer([&] {
        m_world.Clear();
        m_world.RemoveSystem(movementSystem);
        m_world.RemoveService(input);
        m_world.RemoveService(time);
        IO::AssetManager::Shutdown();
    });
    (void)input.Activate(tableLink);
    const IO::Asset<Input::MappingTable> tableAsset = IO::AssetManager::Load(tableLink);
    for (uint32_t iteration = 0; iteration < 5000 && tableAsset.GetState() == IO::AssetState::kLoading; ++iteration)
    {
        IO::AssetManager::Tick();
        Threading::Sleep(1);
    }

    ASSERT_TRUE(tableAsset);
    Editor::CameraMovementComponent movement;
    movement.m_movement.m_moveAction = moveLink;
    movement.m_speedUpAction = boostLink;
    EntityCommandList commands(m_world);
    commands.AddComponent(m_world.Find(m_cameraUuid)->GetID(), movement);
    m_world.Submit(std::move(commands));
    time.SetPaused(true);
    movementSystem.m_inputEnabled = true;
    movementSystem.m_viewportSize = Vector2UInt(800, 600);
    const auto update = [&] {
        IO::AssetManager::Tick();
        m_world.BeginUpdate();
        m_world.SchedulePhase(GameFramework::Phases::Input);
        m_world.SchedulePhase(GameFramework::Phases::Transformation);
        m_world.SchedulePhase(GameFramework::Phases::GraphicsExtraction);
        EXPECT_TRUE(m_world.ExecuteSchedule());
        EXPECT_TRUE(m_world.EndUpdate());
        EXPECT_FLOAT_EQ(time.GetDeltaSeconds(), 0);
    };
    for (uint32_t iteration = 0; iteration < 5000; ++iteration)
    {
        update();
        if (m_world.Find(m_cameraUuid)->FindComponent<const CameraComponent>()->m_aspectRatio == 800.0f / 600.0f)
            break;

        Threading::Sleep(1);
    }

    ASSERT_NE(m_world.Find(m_cameraUuid)->FindComponent<const Editor::CameraMovementComponent>(), nullptr);
    ASSERT_FLOAT_EQ(m_world.Find(m_cameraUuid)->FindComponent<const CameraComponent>()->m_aspectRatio, 800.0f / 600.0f);
    update();
    const Transform before = CameraView().GetCameraTransform();
    backend->m_keyboard.m_keyDownMap.set(festd::to_underlying(Input::Core::Key::kW));
    update();
    EXPECT_EQ(CameraView().GetCameraTransform(), before);
    backend->m_mouse.m_buttonDownMap.set(1);
    Threading::Sleep(5);
    update();
    EXPECT_GT(CameraView().GetCameraTransform().Translation().z, before.Translation().z);
    const float distance = input.GetDeltaSeconds() * movement.m_movement.m_moveSpeed;
    EXPECT_NEAR(CameraView().GetCameraTransform().Translation().z, before.Translation().z + distance, 0.00001f);
    const Transform moved = CameraView().GetCameraTransform();
    backend->m_keyboard.m_keyDownMap.set(festd::to_underlying(Input::Core::Key::kLeftShift));
    Threading::Sleep(5);
    update();
    EXPECT_NEAR(CameraView().GetCameraTransform().Translation().z,
                moved.Translation().z + input.GetDeltaSeconds() * movement.m_movement.m_moveSpeed * movement.m_speedUpFactor,
                0.00001f);
    const Transform boosted = CameraView().GetCameraTransform();
    const Matrix4x4 projection = CameraView().GetProjectionMatrix();
    movementSystem.m_inputEnabled = false;
    movementSystem.m_viewportSize = Vector2UInt(1600, 600);
    update();
    EXPECT_EQ(CameraView().GetCameraTransform(), boosted);
    EXPECT_FALSE(Math::CmpEqual(CameraView().GetProjectionMatrix(), projection));
}


TEST_F(GraphicsFixture, EditorGizmoDragsPublishTransformEdits)
{
    Tick();
    ImGui::SetAllocatorFunctions(
        [](size_t size, void*) {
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
    auto* entity = m_world.Find(m_meshUuid);
    const auto local = [entity] {
        return entity->FindComponent<const TransformComponent>()->m_local;
    };

    const Transform before = local();
    Vector2 origin(0, 0);
    const Vector2 size(640, 480);
    Editor::TransformGizmo gizmo;
    const auto update = [&] {
        EntityCommandList commands(m_world);
        if (gizmo.RecordPendingEdit(m_world, commands))
            m_world.Submit(std::move(commands));

        Tick();
    };

    bool tickBeforeFrame = true;
    const auto frame = [&] {
        if (tickBeforeFrame)
            update();

        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(800, 600));
        ImGui::Begin("Gizmo test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        const ImVec2 cursor = ImGui::GetCursorScreenPos();
        origin = Vector2(cursor.x, cursor.y);
        ImGui::Dummy(ImVec2(size.x, size.y));
        const bool active = gizmo.Draw(*entity, CameraView(), origin, size);
        ImGui::End();
        ImGui::EndFrame();
        return active;
    };

    const auto project = [&](const Vector3 point) {
        const Vector4 clip = Vector4(point, 1) * CameraView().GetViewProjectionMatrix();
        return origin + Vector2(clip.x / clip.w * 0.5f + 0.5f, 0.5f - clip.y / clip.w * 0.5f) * size;
    };

    const auto moveMouse = [&io](const Vector2 position) {
        io.AddMousePosEvent(position.x, position.y);
    };

    EXPECT_FALSE(frame());
    const Vector3 position = before.Translation();
    const float length = Editor::TransformGizmo::GetHandleLength(CameraView(), position);
    const Vector2 endpoint = project(position + Vector3(length * 0.9f, 0, 0));
    moveMouse(endpoint);
    EXPECT_FALSE(frame());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    EXPECT_TRUE(frame());
    moveMouse(endpoint + Vector2(20, 0));
    EXPECT_TRUE(frame());
    update();
    const float moved20 = local().Translation().x;
    EXPECT_GT(moved20, position.x);

    // Without world updates between frames, the drag keeps its total offset and records only the latest result.
    tickBeforeFrame = false;
    moveMouse(endpoint + Vector2(30, 0));
    EXPECT_TRUE(frame());
    moveMouse(endpoint + Vector2(40, 0));
    EXPECT_TRUE(frame());
    tickBeforeFrame = true;
    update();
    const float moved40 = local().Translation().x;
    EXPECT_GT(moved40, moved20);

    // Results depend on the mouse position only, not on the edits that committed in between.
    moveMouse(endpoint + Vector2(20, 0));
    EXPECT_TRUE(frame());
    update();
    EXPECT_NEAR(local().Translation().x, moved20, 1e-4f);
    moveMouse(endpoint + Vector2(40, 0));
    EXPECT_TRUE(frame());
    update();
    EXPECT_NEAR(local().Translation().x, moved40, 1e-4f);
    EXPECT_NEAR(local().Translation().y, position.y, 1e-4f);
    EXPECT_NEAR(local().Translation().z, position.z, 1e-4f);

    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    EXPECT_FALSE(frame());

    // A rotation ring turns the entity about its world axis.
    gizmo.SetMode(Editor::GizmoMode::kRotate);
    const Transform beforeRotation = local();
    const Vector3 center = beforeRotation.Translation();
    const float ringRadius = Editor::TransformGizmo::GetHandleLength(CameraView(), center);
    const Vector2 ringPoint = project(center + Math::Normalize(Vector3(0, 1, 1)) * ringRadius);
    moveMouse(ringPoint);
    EXPECT_FALSE(frame());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    EXPECT_TRUE(frame());
    moveMouse(ringPoint + Vector2(0, 25));
    EXPECT_TRUE(frame());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    EXPECT_FALSE(frame());
    update();

    const Quaternion delta = local().Rotation() * Math::Invert(beforeRotation.Rotation());
    EXPECT_GT(Math::Abs(delta.x), 1e-3f);
    EXPECT_NEAR(delta.y, 0.0f, 1e-4f);
    EXPECT_NEAR(delta.z, 0.0f, 1e-4f);
    EXPECT_NEAR(local().Translation().x, center.x, 1e-4f);

    // The center scale handle scales uniformly with the mouse motion to the right.
    gizmo.SetMode(Editor::GizmoMode::kScale);
    const float scaleBefore = local().Scale();
    const Vector2 centerPoint = project(center);
    moveMouse(centerPoint);
    EXPECT_FALSE(frame());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    EXPECT_TRUE(frame());
    moveMouse(centerPoint + Vector2(50, 0));
    EXPECT_TRUE(frame());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    EXPECT_FALSE(frame());
    update();
    EXPECT_NEAR(local().Scale(), scaleBefore * 1.5f, 1e-3f);

    // Without a non-uniform scale, the scale handles follow the world axes like the move handles, even when the entity is
    // turned around, and dragging one outwards scales up.
    {
        EntityCommandList commands(m_world);
        const Transform current = local();
        const Quaternion turned = Quaternion::AxisAngle(Vector3(0, 1, 0), Constants::kPI);
        commands.ReplaceComponent(entity->GetID(),
                                  TransformComponent{ Transform::Create(current.Translation(), turned, current.Scale()) });
        m_world.Submit(std::move(commands));
        Tick();
    }

    const float scaleBeforeAxis = local().Scale();
    const float handleLength = Editor::TransformGizmo::GetHandleLength(CameraView(), center);
    const Vector2 axisStart = project(center);
    const Vector2 axisPoint = project(center + Vector3(handleLength * 0.9f, 0, 0));
    moveMouse(axisPoint);
    EXPECT_FALSE(frame());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    EXPECT_TRUE(frame());
    moveMouse(axisPoint + Math::Normalize(axisPoint - axisStart) * 30.0f);
    EXPECT_TRUE(frame());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    EXPECT_FALSE(frame());
    update();
    EXPECT_GT(local().Scale(), scaleBeforeAxis * 1.05f);
}


TEST_F(GraphicsFixture, MembershipSurvivesMigrationAndIsExcludedFromSnapshots)
{
    Tick();
    const auto handle = m_world.Find(m_meshUuid)->FindComponent<const MeshComponent>()->m_handles[0];
    EntityCommandList commands(m_world);
    commands.AddComponent(m_world.Find(m_meshUuid)->GetID(), NonUniformScaleComponent{ Vector3(2, 3, 4) });
    m_world.Submit(std::move(commands));
    Tick();
    EXPECT_EQ(m_world.Find(m_meshUuid)->FindComponent<const MeshComponent>()->m_handles[0], handle);
    EXPECT_EQ(Meshes().m_destroyed, 0);
    EntityWorldSnapshotAsset snapshot;
    ASSERT_TRUE(m_world.CaptureSnapshot(snapshot));
    for (const auto& entity : snapshot.m_registries[0].m_entities.m_entities)
    {
        for (const auto& component : entity.m_components)
        {
            EXPECT_NE(component.GetType()->m_id, Rtti::GetTypeID<WorldTransformComponent>());
        }
    }
}


TEST_F(GraphicsFixture, CamerasCreateDistinctViewsAndRetainThemWhileInactive)
{
    Tick();
    ASSERT_EQ(m_scene.GetScene().GetViewCount(), 1);
    Rc<Graphics::View> original = &CameraView();
    const auto uuid = Uuid::Random();
    EntityCommandList commands(m_world);
    const auto entity = commands.CreateEntity(m_world.Find(m_cameraUuid)->GetRegistry(), {}, uuid);
    commands.AddComponent<TransformComponent>(entity);
    commands.AddComponent<CameraComponent>(entity);
    m_world.Submit(std::move(commands));
    Tick();
    ASSERT_EQ(m_scene.GetScene().GetViewCount(), 2);
    auto* other = m_world.Find(uuid)->FindComponent<CameraComponent>();
    EXPECT_NE(other->m_view.Get(), original.Get());
    EXPECT_TRUE(other->m_view->IsEnabled());

    EntityCommandList deactivate(m_world);
    deactivate.SetActive(m_world.Find(m_cameraUuid)->GetID(), false);
    m_world.Submit(std::move(deactivate));
    Tick();
    EXPECT_FALSE(original->IsEnabled());
    EXPECT_EQ(m_scene.GetScene().GetViewCount(), 2);

    EntityCommandList activate(m_world);
    activate.SetActive(m_world.Find(m_cameraUuid, false)->GetID(), true);
    m_world.Submit(std::move(activate));
    Tick();
    EXPECT_EQ(&CameraView(), original.Get());
    EXPECT_TRUE(original->IsEnabled());
    EXPECT_EQ(m_scene.GetScene().GetViewCount(), 2);
}


TEST_F(GraphicsFixture, ComponentRemovalAndWorldUnloadReleaseMembership)
{
    Tick();
    const auto updates = Meshes().m_updates.load();
    EntityCommandList commands(m_world);
    commands.RemoveComponent<MeshComponent>(m_world.Find(m_meshUuid)->GetID());
    commands.RemoveComponent<CameraComponent>(m_world.Find(m_cameraUuid)->GetID());
    m_world.Submit(std::move(commands));
    Tick();
    EXPECT_EQ(Meshes().m_destroyed, 1);
    EXPECT_EQ(m_scene.GetScene().GetViewCount(), 0);
    EXPECT_EQ(Meshes().m_updates.load(), updates);

    m_world.Clear();
    EXPECT_EQ(Meshes().m_destroyed, Meshes().m_created);
    EXPECT_EQ(m_world.GetEntityCount(), 0);
}


TEST_F(GraphicsFixture, CopiesAndSerializationExcludeRuntimeOwnership)
{
    Tick();
    const auto& mesh = *m_world.Find(m_meshUuid)->FindComponent<const MeshComponent>();
    const auto& camera = *m_world.Find(m_cameraUuid)->FindComponent<const CameraComponent>();
    MeshComponent meshCopy(mesh);
    CameraComponent cameraCopy(camera);
    EXPECT_EQ(meshCopy.m_batch, nullptr);
    EXPECT_TRUE(meshCopy.m_handles.empty());
    EXPECT_EQ(cameraCopy.m_scene, nullptr);
    EXPECT_FALSE(cameraCopy.m_view);

    IO::WriteOnlyMemoryStream stream;
    Serialization::TaggedBinaryFormat format;
    Serialization::SerializationContext writer(&stream, format);
    ASSERT_EQ(writer.Store(mesh), Serialization::ResultCode::kSuccess);
    ASSERT_EQ(writer.Store(camera), Serialization::ResultCode::kSuccess);
    festd::pmr::vector<std::byte> bytes;
    stream.DumpAll(bytes);

    IO::ReadOnlyMemoryStream input(bytes);
    Serialization::DeserializationContext reader(&input, format);
    MeshComponent restoredMesh;
    CameraComponent restoredCamera;
    ASSERT_EQ(reader.Load(restoredMesh), Serialization::ResultCode::kSuccess);
    ASSERT_EQ(reader.Load(restoredCamera), Serialization::ResultCode::kSuccess);
    EXPECT_EQ(restoredMesh.m_model.GetAssetID(), mesh.m_model.GetAssetID());
    EXPECT_EQ(restoredMesh.m_material.GetAssetID(), mesh.m_material.GetAssetID());
    EXPECT_EQ(restoredMesh.m_batch, nullptr);
    EXPECT_TRUE(restoredMesh.m_handles.empty());
    EXPECT_EQ(restoredCamera.m_scene, nullptr);
    EXPECT_FALSE(restoredCamera.m_view);
    EXPECT_EQ(restoredCamera.m_fovY, camera.m_fovY);
}


TEST(GlobalLighting, RejectsInvalidPhysicalParameters)
{
    Graphics::GlobalLightingParameters parameters;
    ASSERT_TRUE(parameters.Validate());
    parameters.m_atmosphere.m_turbidity = 0;
    EXPECT_FALSE(parameters.Validate());
    parameters = {};
    parameters.m_atmosphere.m_turbidity = 11;
    EXPECT_FALSE(parameters.Validate());
    parameters = {};
    parameters.m_atmosphere.m_groundAlbedo.x = -1;
    EXPECT_FALSE(parameters.Validate());
    parameters = {};
    parameters.m_directionalLight.m_orientation = Quaternion::kZero;
    EXPECT_FALSE(parameters.Validate());
    parameters = {};
    parameters.m_directionalLight.m_illuminanceLux = -1;
    EXPECT_FALSE(parameters.Validate());
}


TEST(GlobalLighting, PacksOrientationAndPhysicalUnitsForGpu)
{
    Graphics::GlobalLightingParameters parameters;
    parameters.m_directionalLight.m_orientation = Quaternion::RotationY(1.57079632679f) * 2.0f;
    parameters.m_directionalLight.m_color = PackedVector3F(0.25f, 0.5f, 1);
    parameters.m_directionalLight.m_illuminanceLux = 32000;
    parameters.m_atmosphere.m_turbidity = 7;
    const auto data = parameters.BuildRenderData();
    EXPECT_NEAR(data.m_directionIlluminance.x, 1, 0.00001f);
    EXPECT_NEAR(data.m_directionIlluminance.y, 0, 0.00001f);
    EXPECT_NEAR(data.m_directionIlluminance.z, 0, 0.00001f);
    EXPECT_FLOAT_EQ(data.m_directionIlluminance.w, 32000);
    EXPECT_FLOAT_EQ(data.m_colorAngularRadius.x, 0.25f);
    EXPECT_GT(data.m_skyRadiance.x, 0);
    EXPECT_GT(data.m_directionalIlluminance.x, 0);
}


TEST(GlobalLighting, ServiceConfigurationRoundTripsAndAppliesAtRuntime)
{
    Graphics::GlobalLightingParameters parameters;
    parameters.m_directionalLight.m_illuminanceLux = 25000;
    parameters.m_directionalLight.m_color = PackedVector3F(1, 0.8f, 0.5f);
    parameters.m_atmosphere.m_turbidity = 7.0f;
    const auto descriptor = WorldServiceDescriptor::Create<WorldGraphicsSceneService>(parameters);
    IO::WriteOnlyMemoryStream stream;
    Serialization::TaggedBinaryFormat format;
    Serialization::SerializationContext writer(&stream, format);
    ASSERT_EQ(writer.Store(descriptor), Serialization::ResultCode::kSuccess);

    festd::pmr::vector<std::byte> bytes;
    stream.DumpAll(bytes);
    IO::ReadOnlyMemoryStream input(bytes);
    Serialization::DeserializationContext reader(&input, format);
    WorldServiceDescriptor restored;
    ASSERT_EQ(reader.Load(restored), Serialization::ResultCode::kSuccess);
    EXPECT_EQ(restored.m_type, Rtti::GetTypeID<WorldGraphicsSceneService>());

    TestSceneService service;
    const Rtti::Type& type = Rtti::GetType<WorldGraphicsSceneService>();
    ASSERT_TRUE(type.m_configure);
    ASSERT_TRUE(type.m_captureConfiguration);
    ASSERT_TRUE(type.m_applyConfiguration);
    ASSERT_TRUE(type.m_configure(&service, restored.m_configuration));
    EntityWorld world;
    world.AddService(service);
    ASSERT_EQ(world.GetServices().size(), 1);
    EXPECT_EQ(world.GetServices().front(), &service);
    EXPECT_FLOAT_EQ(service.CaptureConfiguration().m_directionalLight.m_illuminanceLux, 25000);

    parameters.m_directionalLight.m_illuminanceLux = 9000;
    Rtti::Any changed;
    changed.Emplace<Graphics::GlobalLightingParameters>(parameters);
    EXPECT_TRUE(type.m_applyConfiguration(&service, changed));
    const auto captured = type.m_captureConfiguration(&service);
    ASSERT_TRUE(captured.Is<Graphics::GlobalLightingParameters>());
    EXPECT_FLOAT_EQ(captured.TryGet<Graphics::GlobalLightingParameters>()->m_directionalLight.m_illuminanceLux, 9000);

    parameters.m_atmosphere.m_turbidity = -1;
    changed.Emplace<Graphics::GlobalLightingParameters>(parameters);
    EXPECT_FALSE(type.m_applyConfiguration(&service, changed));
    EXPECT_FLOAT_EQ(service.CaptureConfiguration().m_atmosphere.m_turbidity, 7);
    Rtti::Any wrongType;
    wrongType.Emplace<CameraComponent>();
    EXPECT_FALSE(type.m_applyConfiguration(&service, wrongType));
    world.RemoveService(service);
    EXPECT_TRUE(world.GetServices().empty());
}


TEST_F(GraphicsFixture, SnapshotRestoreRecreatesGraphicsOwnership)
{
    Tick();
    Rc<Graphics::View> previous = &CameraView();
    EntityWorldSnapshotAsset snapshot;
    ASSERT_TRUE(m_world.CaptureSnapshot(snapshot));
    m_world.Clear();
    EXPECT_EQ(m_scene.GetScene().GetViewCount(), 0);
    EXPECT_EQ(Meshes().m_destroyed, 1);

    ASSERT_TRUE(m_world.RestoreSnapshot(snapshot));
    // Bootstrap is closed after the first tick, so restoration advances at the next normal safe point.
    Tick();
    EXPECT_EQ(m_scene.GetScene().GetViewCount(), 1);
    EXPECT_NE(&CameraView(), previous.Get());
    EXPECT_EQ(Meshes().m_created, 2);
    EXPECT_TRUE(CameraView().IsEnabled());
}


TEST_F(GraphicsFixture, MeshReplacementReleasesPreviousMembership)
{
    Tick();
    Entity& entity = *m_world.Find(m_meshUuid);
    const auto& mesh = *entity.FindComponent<const MeshComponent>();
    const auto previous = mesh.m_handles.front();
    MeshComponent replacement(mesh);
    EntityCommandList commands(m_world);
    commands.ReplaceComponent(entity.GetID(), std::move(replacement));
    m_world.Submit(std::move(commands));
    Tick();
    EXPECT_EQ(Meshes().m_created, 2);
    EXPECT_EQ(Meshes().m_destroyed, 1);
    EXPECT_NE(entity.FindComponent<const MeshComponent>()->m_handles.front(), previous);
}


TEST_F(GraphicsFixture, ExtractsHundredsOfTransformsAfterMainThreadMembership)
{
    auto& registry = m_world.CreateRegistry();
    EntityCommandList commands(m_world);
    for (uint32_t i = 0; i < 500; ++i)
    {
        const auto entity = commands.CreateEntity(registry);
        commands.AddComponent(entity, TransformComponent{ Transform::Translation(Vector3(float(i), 7.0f, 13.0f)) });
        commands.AddComponent<MeshComponent>(entity);
    }

    m_world.Submit(std::move(commands));
    for (uint32_t frame = 0; frame < 20 && Meshes().m_created < 501; ++frame)
    {
        const uint32_t previousCount = Meshes().m_created;
        Tick();
        EXPECT_LE(Meshes().m_created - previousCount, 32);
    }

    ASSERT_EQ(Meshes().m_created, 501);
    EXPECT_GT(m_world.GetScheduleDiagnostics().m_jobs, 4);
    for (uint32_t i = 0; i < 500; ++i)
    {
        EXPECT_FLOAT_EQ(Meshes().m_matrices[i + 2].GetTranslation().x, float(i));
        EXPECT_FLOAT_EQ(Meshes().m_matrices[i + 2].GetTranslation().y, 7.0f);
        EXPECT_FLOAT_EQ(Meshes().m_matrices[i + 2].GetTranslation().z, 13.0f);
    }

    const uint32_t updates = Meshes().m_updates.load();
    Tick();
    EXPECT_EQ(Meshes().m_updates.load(), updates);
}


TEST(LocalLights, ComponentCopiesDoNotShareSceneSlots)
{
    PointLightComponent point;
    point.m_parameters.m_intensity = 1234;
    point.m_light = { 7, 9 };
    const PointLightComponent pointCopy(point);
    EXPECT_EQ(pointCopy.m_parameters.m_intensity, 1234);
    EXPECT_FALSE(pointCopy.m_light.IsValid());

    SpotLightComponent spot;
    spot.m_parameters.m_intensity = 4321;
    spot.m_innerAngle = 0.2f;
    spot.m_outerAngle = 0.4f;
    spot.m_light = { 8, 10 };
    const SpotLightComponent spotCopy(spot);
    EXPECT_EQ(spotCopy.m_parameters.m_intensity, 4321);
    EXPECT_EQ(spotCopy.m_innerAngle, 0.2f);
    EXPECT_EQ(spotCopy.m_outerAngle, 0.4f);
    EXPECT_FALSE(spotCopy.m_light.IsValid());
}


TEST_F(GraphicsFixture, ExtractsCameraProfilesAndOwnsSceneVolumeLifecycle)
{
    PostProcessSystem postProcess;
    m_world.AddSystem(postProcess);
    auto& registry = m_world.CreateRegistry();
    const Uuid uuid = Uuid::Random();
    PostProcessComponent camera;
    camera.m_profile.m_modules.clear();
    camera.m_profile.Add<Graphics::Exposure::Settings>().m_compensation = { true, 1 };
    PostProcessVolumeComponent box;
    box.m_priority = 20;
    box.m_profile.Add<Graphics::Exposure::Settings>().m_compensation = { true, 3 };
    EntityCommandList create(m_world);
    const auto token = create.CreateEntity(registry, {}, uuid);
    create.AddComponent(token, TransformComponent{ Transform::Translation(Vector3(0, 3, -8)) });
    create.AddComponent(token, box);
    create.AddComponent(m_world.Find(m_cameraUuid)->GetID(), camera);
    m_world.Submit(std::move(create));
    ASSERT_TRUE(m_world.CommitBootstrap());
    Tick();

    const auto* component = m_world.Find(uuid)->FindComponent<const PostProcessVolumeComponent>();
    const auto handle = component->m_volume;
    auto& volumes = m_scene.GetScene().GetModules().Find<Graphics::PostProcessVolumesSceneModule>();
    ASSERT_NE(volumes.FindVolume(handle), nullptr);
    EXPECT_FLOAT_EQ(volumes.FindVolume(handle)->m_world.GetTranslation().z, -8);
    auto& stack = CameraView().GetModules().Find<Graphics::PostProcessViewModule>();
    stack.ResolveSettings();
    EXPECT_FLOAT_EQ(stack.Find<Graphics::Exposure::PostProcessModule>().GetSettings().m_compensation.m_value, 3);

    EntityCommandList deactivate(m_world);
    deactivate.SetActive(m_world.Find(uuid)->GetID(), false);
    m_world.Submit(std::move(deactivate));
    Tick();
    EXPECT_EQ(volumes.FindVolume(handle), nullptr);
    stack.ResolveSettings();
    EXPECT_FLOAT_EQ(stack.Find<Graphics::Exposure::PostProcessModule>().GetSettings().m_compensation.m_value, 1);

    EntityCommandList activate(m_world);
    activate.SetActive(m_world.Find(uuid, false)->GetID(), true);
    m_world.Submit(std::move(activate));
    Tick();
    const auto secondHandle = m_world.Find(uuid)->FindComponent<const PostProcessVolumeComponent>()->m_volume;
    EXPECT_NE(secondHandle.m_generation, handle.m_generation);
    EXPECT_NE(volumes.FindVolume(secondHandle), nullptr);

    EntityCommandList remove(m_world);
    remove.Destroy(m_world.Find(uuid)->GetID());
    remove.RemoveComponent<PostProcessComponent>(m_world.Find(m_cameraUuid)->GetID());
    m_world.Submit(std::move(remove));
    Tick();
    EXPECT_EQ(volumes.FindVolume(secondHandle), nullptr);
    EXPECT_EQ(stack.GetGlobalVolume().m_modules.size(), 2);
    m_world.RemoveSystem(postProcess);
}
