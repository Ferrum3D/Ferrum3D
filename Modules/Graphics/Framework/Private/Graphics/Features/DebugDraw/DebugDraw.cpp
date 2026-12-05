#include <Core/Math/Colors.h>
#include <Graphics/Assets/Assets.h>
#include <Graphics/Core/FrameGraph/Blackboard.h>
#include <Graphics/Core/FrameGraph/FrameGraphContext.h>
#include <Graphics/Core/PipelineVariantSet.h>
#include <Graphics/Core/RingUploader.h>
#include <Graphics/Features/DebugDraw/DebugDraw.h>
#include <Graphics/Scene/RenderViewData.h>
#include <Shaders/Passes/DebugDraw/DebugDraw.h>
#include <mutex>

namespace FE::Graphics::DebugDraw
{
    namespace
    {
        constexpr Core::Format kDepthFormat = Core::Format::kD32_SFLOAT;

        static_assert(kMaxMeshletVertexCount == Core::Limits::Mesh::kMaxMeshletVertexCount);
        static_assert(kMaxMeshletPrimitiveCount == Core::Limits::Mesh::kMaxMeshletPrimitiveCount);


        Core::TargetColorBlending GetAlphaBlending()
        {
            Core::TargetColorBlending blending = Core::TargetColorBlending::kDisabled;
            blending.m_blendEnabled = true;
            blending.m_sourceFactor = Core::BlendFactor::kSrcAlpha;
            blending.m_destinationFactor = Core::BlendFactor::kOneMinusSrcAlpha;
            blending.m_sourceAlphaFactor = Core::BlendFactor::kOne;
            blending.m_destinationAlphaFactor = Core::BlendFactor::kOneMinusSrcAlpha;
            return blending;
        }


        //! Targets are UNORM in the sRGB nonlinear presentation color space.
        struct MeshPipeline final : public Core::GraphicsPipelineVariantSet
        {
            FE_SHADER_SPEC(ColorTargetFormat, Core::Format::kR8G8B8A8_UNORM, Core::Format::kB8G8R8A8_UNORM);
            using Specializer = Core::ShaderSpecializer<ColorTargetFormat>;

            FE_DECLARE_PIPELINE_SET(MeshPipeline, Specializer);

        private:
            void SetupRequest(const uint32_t variantIndex, Core::GraphicsPipelineRequest& request) override
            {
                const Specializer specializer(variantIndex);

                request.m_desc.SetMeshShader("Shaders/Passes/DebugDraw/Mesh.ms.hlsl")
                    .SetPixelShader("Shaders/Passes/DebugDraw/Mesh.ps.hlsl")
                    .SetRasterization(Core::RasterizationState::kFillNoCull)
                    .SetDepthStencil(Core::DepthStencilState::kWriteIfGreater)
                    .SetColorBlend(GetAlphaBlending())
                    .SetRTVFormat(specializer.Get<ColorTargetFormat>())
                    .SetDSVFormat(kDepthFormat);
            }
        };
        FE_IMPLEMENT_PIPELINE_SET(MeshPipeline);


        struct LinePipeline final : public Core::GraphicsPipelineVariantSet
        {
            FE_SHADER_SPEC(ColorTargetFormat, Core::Format::kR8G8B8A8_UNORM, Core::Format::kB8G8R8A8_UNORM);
            using Specializer = Core::ShaderSpecializer<ColorTargetFormat>;

            FE_DECLARE_PIPELINE_SET(LinePipeline, Specializer);

        private:
            void SetupRequest(const uint32_t variantIndex, Core::GraphicsPipelineRequest& request) override
            {
                const Specializer specializer(variantIndex);

                // Lines are hidden by debug meshes but never write depth, so crossing lines blend with each other.
                const Core::DepthStencilState depthTest = { Core::CompareOp::kGreaterEqual, true, false, false };
                request.m_desc.SetTopology(Core::PrimitiveTopology::kTriangleList)
                    .SetVertexShader("Shaders/Passes/DebugDraw/Lines.vs.hlsl")
                    .SetPixelShader("Shaders/Passes/DebugDraw/Lines.ps.hlsl")
                    .SetRasterization(Core::RasterizationState::kFillNoCull)
                    .SetDepthStencil(depthTest)
                    .SetColorBlend(GetAlphaBlending())
                    .SetRTVFormat(specializer.Get<ColorTargetFormat>())
                    .SetDSVFormat(kDepthFormat);
            }
        };
        FE_IMPLEMENT_PIPELINE_SET(LinePipeline);


        //! Primitives copied from the module while the game thread waits for the scene setup of the frame.
        struct CapturedPrimitives final
        {
            explicit CapturedPrimitives(std::pmr::memory_resource* allocator)
                : m_meshBuffers(allocator)
            {
            }

            Core::StructuredBuffer<Line> m_lines;
            uint32_t m_lineCount = 0;
            //! Keeps the geometry of m_meshDraws alive until the graph executes.
            festd::pmr::vector<Rc<Core::Buffer>> m_meshBuffers;
            ConstantsPtr<MeshDraw> m_meshDraws;
            uint32_t m_meshletCount = 0;
            Rc<Core::Texture> m_depthTarget;
        };


        uint32_t PackWidthAndOpacity(const Style& style)
        {
            const uint32_t width = static_cast<uint32_t>(Math::Clamp(style.m_lineWidth, 0.0f, 4095.0f) * 16.0f + 0.5f);
            const uint32_t opacity = static_cast<uint32_t>(Math::Clamp(style.m_occludedOpacity, 0.0f, 1.0f) * 65535.0f + 0.5f);
            return width | (opacity << 16);
        }


        //! Any unit vector perpendicular to direction.
        Vector3 GetPerpendicular(const Vector3 direction)
        {
            const Vector3 axis = Math::Abs(direction.x) < 0.9f ? Vector3::AxisX() : Vector3::AxisY();
            return Math::Normalize(Math::Cross(direction, axis));
        }


        Vector3 TransformPoint(const Matrix4x4& matrix, const Vector3 point)
        {
            return Vector3{ (Vector4(point, 1.0f) * matrix).m_simdVector };
        }


        uint32_t CalculateSubmeshPayloadSize(const MeshAsset& mesh, const MeshLodAssetInfo& lod)
        {
            uint32_t size = lod.m_vertexCount * mesh.m_vertexStride;
            size += lod.m_indexCount * sizeof(uint32_t);
            size += lod.m_meshletCount * sizeof(Core::MeshletHeader);
            size += lod.m_primitiveCount * sizeof(Core::PackedTriangle);
            size += lod.m_meshletCount * sizeof(PackedVector4F);
            return size;
        }


        //! The scene depth is tested in the pixel shaders when the view rendered its scene this frame.
        Core::TextureView FindSceneDepth(const RendererViewData& view)
        {
            if (view.m_mainDepthTarget == nullptr)
                return Core::TextureView::kInvalid;

            return Core::TextureView::Create(view.m_mainDepthTarget);
        }
    } // namespace


    ViewModule::ViewModule(View* view)
        : ViewModuleBase(view)
    {
    }


    ViewModule::~ViewModule() = default;


    void ViewModule::DoRelease()
    {
        Memory::DefaultDelete(this);
    }


    void ViewModule::Update(Core::FrameGraphBlackboard& blackboard)
    {
        blackboard.Add<ViewModule*>(this);
    }


    void ViewModule::DrawLine(const Vector3 start, const Vector3 end, const Style& style)
    {
        PendingLine line;
        line.m_start = PackedVector3F(start);
        line.m_end = PackedVector3F(end);
        line.m_color = style.m_color.ToBytes();
        line.m_widthAndOccludedOpacity = PackWidthAndOpacity(style);

        std::lock_guard lock{ m_lock };
        m_lines.push_back(line);
    }


    void ViewModule::DrawCircle(const Vector3 center, const Vector3 normal, const float radius, const Style& style,
                                const uint32_t segmentCount)
    {
        const Vector3 axis = Math::Normalize(normal);
        DrawArc(center, axis, GetPerpendicular(axis), radius, 2.0f * Constants::kPI, style, segmentCount);
    }


    void ViewModule::DrawArc(const Vector3 center, const Vector3 normal, const Vector3 start, const float radius,
                             const float angle, const Style& style, const uint32_t segmentCount)
    {
        if (segmentCount == 0 || radius <= 0.0f)
            return;

        const Vector3 axis = Math::Normalize(normal);
        const Vector3 tangentX = Math::Normalize(start - axis * Math::Dot(start, axis));
        const Vector3 tangentY = Math::Cross(axis, tangentX);

        const uint32_t color = style.m_color.ToBytes();
        const uint32_t widthAndOpacity = PackWidthAndOpacity(style);
        const float step = angle / static_cast<float>(segmentCount);

        std::lock_guard lock{ m_lock };
        Vector3 previous = center + tangentX * radius;
        for (uint32_t segment = 1; segment <= segmentCount; ++segment)
        {
            const float segmentAngle = step * static_cast<float>(segment);
            const Vector3 current = center + (tangentX * Math::Cos(segmentAngle) + tangentY * Math::Sin(segmentAngle)) * radius;
            m_lines.push_back({ PackedVector3F(previous), color, PackedVector3F(current), widthAndOpacity });
            previous = current;
        }
    }


    void ViewModule::DrawSphere(const Vector3 center, const float radius, const Style& style)
    {
        DrawCircle(center, Vector3::AxisX(), radius, style);
        DrawCircle(center, Vector3::AxisY(), radius, style);
        DrawCircle(center, Vector3::AxisZ(), radius, style);

        // The outline is the circle where the view rays touch the sphere.
        const Vector3 toCamera = m_view->GetCameraTransform().Translation() - center;
        const float distanceSquared = Math::LengthSquared(toCamera);
        if (distanceSquared <= radius * radius)
            return;

        const float distance = Math::Sqrt(distanceSquared);
        const Vector3 direction = toCamera / distance;
        const float outlineRadius = radius * Math::Sqrt(distanceSquared - radius * radius) / distance;
        DrawCircle(center + direction * (radius * radius / distance), direction, outlineRadius, style, 64);
    }


    void ViewModule::DrawBox(const Matrix4x4& transform, const Vector3 halfExtents, const Style& style)
    {
        Vector3 corners[8];
        for (uint32_t cornerIndex = 0; cornerIndex < 8; ++cornerIndex)
        {
            const Vector3 signs((cornerIndex & 1) ? 1.0f : -1.0f,
                                (cornerIndex & 2) ? 1.0f : -1.0f,
                                (cornerIndex & 4) ? 1.0f : -1.0f);
            corners[cornerIndex] = TransformPoint(transform, signs * halfExtents);
        }

        // Each edge connects corners that differ in one bit.
        for (uint32_t cornerIndex = 0; cornerIndex < 8; ++cornerIndex)
        {
            for (uint32_t bit = 1; bit < 8; bit <<= 1)
            {
                if ((cornerIndex & bit) == 0)
                    DrawLine(corners[cornerIndex], corners[cornerIndex | bit], style);
            }
        }
    }


    void ViewModule::DrawCone(const Vector3 apex, const Vector3 direction, const float length, const float halfAngle,
                              const Style& style)
    {
        if (length <= 0.0f)
            return;

        const Vector3 axis = Math::Normalize(direction);
        const Vector3 sideX = GetPerpendicular(axis);
        const Vector3 sideY = Math::Cross(axis, sideX);
        const float angle = Math::Clamp(halfAngle, 0.0f, 0.5f * Constants::kPI);
        const float capRadius = length * Math::Sin(angle);
        const Vector3 capCenter = apex + axis * (length * Math::Cos(angle));

        DrawCircle(capCenter, axis, capRadius, style);
        const Vector3 sides[4] = { sideX, sideY, -sideX, -sideY };
        for (const Vector3 side : sides)
        {
            DrawLine(apex, capCenter + side * capRadius, style);

            // The spherical cap at the range of the cone, from the rim through the axis.
            const Vector3 rimDirection = Math::Normalize(capCenter + side * capRadius - apex);
            DrawArc(apex, Math::Cross(side, axis), rimDirection, length, angle, style, 12);
        }
    }


    void ViewModule::DrawMesh(const MeshAsset& mesh, const Matrix4x4& world, const Style& style)
    {
        if (mesh.m_buffer == nullptr || mesh.m_residentLod == kInvalidIndex)
            return;

        // Payloads of the asset LODs up to the resident one are concatenated, least detailed first.
        uint32_t lodOffset = 0;
        for (uint32_t assetLodIndex = 0; assetLodIndex < mesh.m_residentLod; ++assetLodIndex)
        {
            for (const MeshSubmeshAssetInfo& submesh : mesh.m_submeshes)
                lodOffset += CalculateSubmeshPayloadSize(mesh, submesh.m_lods[assetLodIndex]);
        }

        const uint32_t color = style.m_color.ToBytes();
        std::lock_guard lock{ m_lock };
        uint32_t submeshOffset = lodOffset;
        for (const MeshSubmeshAssetInfo& submesh : mesh.m_submeshes)
        {
            const MeshLodAssetInfo& lod = submesh.m_lods[mesh.m_residentLod];

            PendingMesh& pending = m_meshes.emplace_back();
            pending.m_world = world;
            pending.m_buffer = mesh.m_buffer;
            pending.m_geometryOffset = submeshOffset;
            pending.m_vertexCount = lod.m_vertexCount;
            pending.m_indexCount = lod.m_indexCount;
            pending.m_meshletCount = lod.m_meshletCount;
            pending.m_color = color;
            pending.m_occludedOpacity = style.m_occludedOpacity;

            submeshOffset += CalculateSubmeshPayloadSize(mesh, lod);
        }
    }


    void AddPasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard)
    {
        ViewModule* const* viewModule = blackboard.TryGet<ViewModule*>();
        if (viewModule == nullptr)
            return;

        ViewModule& module = **viewModule;
        const RendererViewData& view = blackboard.Get<RendererViewData>();
        CapturedPrimitives captured{ graph.GetAllocator() };

        {
            std::lock_guard lock{ module.m_lock };
            if (module.m_lines.empty() && module.m_meshes.empty())
                return;

            FE_FG_SCOPE(graph, "DebugDrawUpload");

            static_assert(sizeof(ViewModule::PendingLine) == sizeof(Line));
            if (!module.m_lines.empty())
            {
                captured.m_lineCount = module.m_lines.size();
                captured.m_lines =
                    Core::Buffer::CreateStructured<Line>(graph.GetDevice(), "DebugDrawLines", captured.m_lineCount);
                const uint32_t byteSize = captured.m_lineCount * sizeof(Line);
                if (!view.m_renderQueueUploader->UploadBytes(graph, captured.m_lines.Get(), module.m_lines.data(), byteSize))
                    captured.m_lineCount = 0;
            }

            for (const ViewModule::PendingMesh& pending : module.m_meshes)
            {
                if (pending.m_meshletCount == 0)
                    continue;

                MeshDraw& draw = module.m_meshDraws.emplace_back();
                draw.m_world = pending.m_world;
                draw.m_geometry = BufferPointer{ pending.m_buffer->GetDeviceAddress() + pending.m_geometryOffset };
                draw.m_remapOffset = pending.m_vertexCount * kVertexStride;
                draw.m_headerOffset = draw.m_remapOffset + pending.m_indexCount * sizeof(uint32_t);
                draw.m_triangleOffset = draw.m_headerOffset + pending.m_meshletCount * sizeof(Core::MeshletHeader);
                draw.m_color = pending.m_color;
                draw.m_occludedOpacity = pending.m_occludedOpacity;
                draw.m_firstMeshlet = captured.m_meshletCount;
                captured.m_meshletCount += pending.m_meshletCount;
                captured.m_meshBuffers.push_back(pending.m_buffer);
            }

            if (!module.m_meshDraws.empty())
                captured.m_meshDraws = graph.CreateConstantsArray(festd::span<const MeshDraw>(module.m_meshDraws));

            module.m_lines.clear();
            module.m_meshes.clear();
            module.m_meshDraws.clear();
        }

        blackboard.Add<CapturedPrimitives>(std::move(captured));
    }


    void AddOutputPasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard)
    {
        CapturedPrimitives* captured = blackboard.TryGet<CapturedPrimitives>();
        if (captured == nullptr || (captured->m_lineCount == 0 && captured->m_meshletCount == 0))
            return;

        FE_FG_SCOPE(graph, "DebugDraw");

        ViewOutput& output = blackboard.Get<ViewOutput>();
        const RendererViewData& view = blackboard.Get<RendererViewData>();
        const Vector2UInt outputSize = output.m_target.GetBaseDesc().GetSize2D();
        const Core::TextureView sceneDepth = FindSceneDepth(view);

        PassData passData;
        passData.m_viewProjection = view.m_view->GetViewProjectionMatrix();
        passData.m_cameraPosition = PackedVector4F(Vector4(view.m_view->GetCameraTransform().Translation(), 1.0f));
        passData.m_outputSize = Vector2(outputSize);
        passData.m_sceneDepthScale = Vector2::kZero;
        if (sceneDepth.IsValid())
            passData.m_sceneDepthScale = Vector2(sceneDepth.GetBaseDesc().GetSize2D()) / passData.m_outputSize;

        DrawConstants constants;
        constants.m_pass = graph.CreateConstants(passData);
        constants.m_meshDraws = captured->m_meshDraws;
        constants.m_meshDrawCount = captured->m_meshBuffers.size();
        constants.m_meshletCount = captured->m_meshletCount;
        if (sceneDepth.IsValid())
            constants.m_sceneDepth = graph.GetSRV(sceneDepth);

        const Core::Format targetFormat = output.m_target.GetBaseDesc().m_imageFormat;
        captured->m_depthTarget = Core::Texture::Create(graph.GetDevice(), "DebugDrawDepth", kDepthFormat, outputSize);
        const Core::TextureView depthTarget = Core::TextureView::Create(captured->m_depthTarget.Get());

        // Meshes are drawn first, so their depth hides the lines behind them.
        bool isDepthCleared = false;
        const uint32_t meshletCount = captured->m_meshletCount;
        if (meshletCount > 0)
        {
            MeshPipeline::Specializer specializer;
            specializer.Set<MeshPipeline::ColorTargetFormat>(targetFormat);

            auto* passDesc = graph.AllocatePassData<DrawPassDesc>();
            passDesc->m_colorTarget = output.m_target;
            passDesc->m_depthTarget = depthTarget;
            passDesc->m_pipeline = MeshPipeline::GetPipeline(specializer);
            passDesc->m_constants = constants;

            // One work group per meshlet of all meshes, in rows that stay within the dispatch limits.
            const Vector2UInt workGroupCount{ Math::Min(meshletCount, kMeshletDispatchWidth),
                                              Math::CeilDivide(meshletCount, kMeshletDispatchWidth) };
            const bool clearTarget = !output.m_isInitialized;
            graph.AddPass("DebugDrawMeshes", passDesc, [=](Core::FrameGraphContext& context) {
                if (clearTarget)
                    context.ClearColorTarget(0, Colors::kBlack);

                context.ClearDepthStencilTarget(0.0f, 0);
                context.BeginRenderPass();
                context.DispatchMesh(workGroupCount);
                context.EndRenderPass();
            });

            output.m_isInitialized = true;
            isDepthCleared = true;
        }

        const uint32_t lineCount = captured->m_lineCount;
        if (lineCount > 0)
        {
            LinePipeline::Specializer specializer;
            specializer.Set<LinePipeline::ColorTargetFormat>(targetFormat);

            auto* passDesc = graph.AllocatePassData<DrawPassDesc>();
            passDesc->m_colorTarget = output.m_target;
            passDesc->m_depthTarget = depthTarget;
            passDesc->m_pipeline = LinePipeline::GetPipeline(specializer);
            passDesc->m_constants = constants;
            passDesc->m_constants.m_lines = graph.GetSRV(captured->m_lines.Get());

            const bool clearTarget = !output.m_isInitialized;
            graph.AddPass("DebugDrawLines", passDesc, [=](Core::FrameGraphContext& context) {
                if (clearTarget)
                    context.ClearColorTarget(0, Colors::kBlack);

                if (!isDepthCleared)
                    context.ClearDepthStencilTarget(0.0f, 0);

                context.BeginRenderPass();
                context.Draw(lineCount * kLineVertexCount, 1, 0, 0);
                context.EndRenderPass();
            });

            output.m_isInitialized = true;
        }
    }
} // namespace FE::Graphics::DebugDraw
