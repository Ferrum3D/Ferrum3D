#pragma once
#include <Core/RTTI/EditorAttributes.h>
#include <Core/Utils/Icons.h>
#include <Framework/Entities/EntityWorld.h>
#include <GameFramework/Graphics/MeshSceneBridge.h>
#include <Graphics/Features/Lighting/GlobalLightingSceneModule.h>

namespace FE::GameFramework
{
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
        //! builds add the debug drawer.
        [[nodiscard]] Graphics::View* CreateCameraView();

    protected:
        //! @brief Create the scene and mesh module; integrations may override this to supply a different scene implementation.
        virtual Graphics::Scene* CreateScene();
        //! @brief Create scene integration using registered engine streamers.
        virtual MeshSceneBridge* CreateMeshBridge(Graphics::Scene& scene);

    private:
        Configuration m_configuration;
        Rc<Graphics::Scene> m_scene;
        festd::unique_ptr<MeshSceneBridge> m_meshes;
    };
} // namespace FE::GameFramework
