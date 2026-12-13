#pragma once
#include <Core/RTTI/EditorAttributes.h>
#include <Core/Utils/Icons.h>
#include <Framework/Entities/EntityWorld.h>
#include <GameFramework/Graphics/MeshSceneBridge.h>
#include <Graphics/Features/Lighting/GlobalLightingSceneModule.h>
#include <Graphics/Features/Shadows/Shadows.h>
#include <Graphics/Scene/Culling.h>

namespace FE::GameFramework
{
    //! @brief Rendering options of every camera view of a world, e.g. graphics options of a game or development tools.
    struct CameraViewSettings final
    {
        FE_RTTI_Reflect("867BF477-E0A7-4E6B-9C55-CB8C90E8C96F");

        //! Debug mode published by a module of the views, e.g. lod; none renders lit output.
        Env::Name m_debugMode;
        Graphics::Culling::Settings m_culling;
        Graphics::Shadows::Settings m_shadows;
    };


    //! @brief Own the world's graphics scene and mesh integration until all entity membership is removed.
    struct FE_META(Editor::Icon(FE_ICON_MD_VIDEO_3D)) WorldGraphicsSceneService : Framework::WorldService
    {
        FE_RTTI("09F03B91-8406-485F-A7D1-A2063CA48020");

        using Configuration = Graphics::GlobalLightingParameters;
        bool Configure(const Configuration& settings);
        bool ApplyConfiguration(const Configuration& settings);
        [[nodiscard]] Configuration CaptureConfiguration() const;

        void Init(Framework::EntityWorld& world) override;
        void Shutdown(Framework::EntityWorld& world) override;

        [[nodiscard]] Graphics::Scene& GetScene() const;
        [[nodiscard]] MeshSceneBridge& GetMeshes() const;

        //! @brief Create a disabled camera View with the deferred scene pipeline, its diagnostics and tonemapping; development
        //! builds add the debug drawer. The view uses the current camera view settings.
        [[nodiscard]] Graphics::View* CreateCameraView();

        //! @brief Apply settings to every view of the scene and to the camera views created later; the settings of the world
        //! session, which the world asset does not store.
        //!
        //! @return False, changing nothing, if the shadow settings are invalid or no view publishes the debug mode.
        bool SetCameraViewSettings(const CameraViewSettings& settings);

        [[nodiscard]] const CameraViewSettings& GetCameraViewSettings() const
        {
            return m_cameraViewSettings;
        }

    protected:
        //! @brief Create the scene and mesh module; integrations may override this to supply a different scene implementation.
        virtual Graphics::Scene* CreateScene();
        //! @brief Create scene integration using registered engine streamers.
        virtual MeshSceneBridge* CreateMeshBridge(Graphics::Scene& scene);

    private:
        void ApplyCameraViewSettings(Graphics::View& view) const;

        Configuration m_configuration;
        CameraViewSettings m_cameraViewSettings;
        Rc<Graphics::Scene> m_scene;
        festd::unique_ptr<MeshSceneBridge> m_meshes;
    };
} // namespace FE::GameFramework
