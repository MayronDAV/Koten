#include "ktnpch.h"
#include "Renderer.h"
#include "Koten/Graphics/Pipeline.h"
#include "Koten/Graphics/Shader.h"
#include "Koten/Graphics/DescriptorSet.h"
#include "Koten/Graphics/RendererCommand.h"
#include "Koten/Core/TaskManager.h"
#include "Koten/Asset/AssetManager.h"
#include "Koten/Core/ShaderModuleLibrary.h"
#include "Koten/Math/Frustum.h"
#include "Koten/Core/JobGroup.h"
#include "Koten/Core/ThreadManager.h"
#include "Koten/Core/Execute.h"

#include "Koten/Math/BVH/Tree.h"
#include "Koten/Math/BVH/TreeletBuilder.h"
#include "Koten/Math/BVH/TreeOptimizer.h"
#include "Koten/Math/BVH/Builders/SweepSAHBuilder.h"

// lib
#include <glm/gtx/norm.hpp>

// std
#include <typeindex>
#include <map>
#include <chrono>



namespace KTN
{
    namespace
    {
        struct DrawElementsIndirectCommand
        {
            uint32_t Count;
            uint32_t InstanceCount;
            uint32_t FirstIndex;
            uint32_t BaseVertex;
            uint32_t BaseInstance;
        };

        struct DrawIndirectCommand 
        {
            uint32_t VertexCount;
            uint32_t InstanceCount;
            uint32_t FirstVertex;
            uint32_t BaseInstance;
        };

        struct EntityBufferData
        {
            int Count = 0;
            std::vector<int> EntityIDS;
        };

        struct RendererResources
        {
            Ref<Texture2D> WhiteTexture        = nullptr;

            Ref<Shader> FinalShader            = nullptr;
            Ref<DescriptorSet> FinalSet        = nullptr;

            Ref<Shader> FinalPickingShader     = nullptr;
            Ref<DescriptorSet> FinalPickingSet = nullptr;
        };

        struct RenderTargets
        {
            Ref<Texture2D> Color;
            Ref<Texture2D> Depth;
            Ref<Texture2D> Resolve;
            Ref<Texture2D> Picking;
            Ref<Texture2D> PickingDepth;

            bool ClearedThisFrame = false;
        };

        // maybe move to a header file if needed elsewhere
        template <typename TBatch>
        class BatchList
        {
            public:
                TBatch& NewBatch()
                {
                    KTN_PROFILE_FUNCTION();

                    if (m_Count >= m_Batches.size())
                        m_Batches.emplace_back();

                    return m_Batches[m_Count++];
                }

                template<typename... Args>
                TBatch& NewBatch(Args&&... p_Args)
                {
                    KTN_PROFILE_FUNCTION();

                    if (m_Count >= m_Batches.size())
                        m_Batches.emplace_back(std::forward<Args>(p_Args)...);

                    return m_Batches[m_Count++];
                }

                void Clear()
                {
                    m_Count = 0;
                }

                bool Empty() const { return m_Count == 0 || m_Batches.empty(); }
                void Reserve(size_t p_Size) { m_Batches.reserve(p_Size); }
                uint32_t GetCount() const { return m_Count; }

                TBatch& GetOrCreateBatch()
                {
                    if (Empty())
                        return NewBatch();

                    return back();
                }

                TBatch& operator[](size_t p_Index) { return m_Batches[p_Index]; }
                const TBatch& operator[](size_t p_Index) const { return m_Batches[p_Index]; }

                TBatch& back() { return m_Batches.back(); }

                std::vector<TBatch>::iterator begin() { return m_Batches.begin(); }
                std::vector<TBatch>::iterator end() { return m_Batches.end(); }
                std::vector<TBatch>::reverse_iterator rbegin() { return m_Batches.rbegin(); }
                std::vector<TBatch>::reverse_iterator rend() { return m_Batches.rend(); }

                std::vector<TBatch>::const_iterator begin()          const { return m_Batches.begin(); }
                std::vector<TBatch>::const_iterator end()            const { return m_Batches.end(); }
                std::vector<TBatch>::const_reverse_iterator rbegin() const { return m_Batches.rbegin(); }
                std::vector<TBatch>::const_reverse_iterator rend()   const { return m_Batches.rend(); }

            private:
                std::vector<TBatch> m_Batches;
                uint32_t m_Count = 0;
        };

        struct IRenderPassData
        {
            virtual ~IRenderPassData() = default;
        };

        struct BVHUserData
        {
            uint64_t ID;
            uint32_t ListIndex;
            uint32_t CmdIndex;
        };

        struct TreeObject
        {
            size_t PrimID = UINT64_MAX;
            Math::BoundingBox Bounds;
            RenderCommand     Command;
        };

        struct CachedCullingTree
        {
            std::vector<std::pair<uint64_t, uint64_t>> Signature;
            Math::BVH::Tree TopLevelTree;
            std::vector<TreeObject> Objects;
            uint64_t LastUsedFrame = 0;
        };

        struct ListTreeCacheEntry
        {
            uint64_t Revision = UINT64_MAX;
            Ref<Math::BVH::Tree> Tree;
            uint64_t LastUsedFrame = 0;
        };

        struct RenderPass
        {
            RenderPass() = default;
            ~RenderPass() = default;

            RenderPass(const RenderPass&)                = delete;
            RenderPass& operator=(const RenderPass&)     = delete;
            RenderPass(RenderPass&&) noexcept            = default;
            RenderPass& operator=(RenderPass&&) noexcept = default;

            Ref<RenderTargets> Targets                   = nullptr;

            RenderPassInfo Info;
            Math::Frustum Frustum;
            std::vector<const RenderList*> Lists;
            Ref<RenderList> FilteredList;

            std::vector<std::pair<uint64_t, uint64_t>> TreeSignature;
            std::vector<Ref<Math::BVH::Tree>> Treelets;
            Ref<JobGroup> TreeletGroup;
            Ref<CachedCullingTree> CullingData;

            template<typename T, typename... Args>
            T& GetData(Args&&... p_Args)
            {
                auto key     = std::type_index(typeid(T));

                auto it      = m_Data.find(key);
                if (it == m_Data.end())
                {
                    auto ptr = std::make_unique<T>(std::forward<Args>(p_Args)...);
                    T* raw   = ptr.get();
                    m_Data.emplace(key, std::move(ptr));

                    return *raw;
                }

                return *static_cast<T*>(it->second.get());
            }

            private:
                std::unordered_map<std::type_index, std::unique_ptr<IRenderPassData>> m_Data;
        };

        struct FrameData
        {
            std::vector<RenderPass> Passes;
            RenderPass* CurrentPass = nullptr;
        };

        struct TargetsCacheEntry
        {
            Ref<RenderTargets> Targets;
            double TimeSinceLastAccessed = 0.0f;
        };

        struct RendererState
        {
            RendererResources Resources;
            std::unordered_map<uint64_t, TargetsCacheEntry> TargetsCache;
            std::unordered_map<uint64_t, ListTreeCacheEntry> ListTrees;
            std::unordered_map<uint64_t, std::vector<Ref<CachedCullingTree>>> CullingTrees;
            inline static constexpr double CacheLifeTime = 0.1;
            uint64_t FrameNumber = 0;

            Math::BVH::Tree BVHTree;
            FrameData Frame;
        };

        class SpriteRenderer
        {
            public:
                SpriteRenderer() { Init(); }
                ~SpriteRenderer() = default;
                void Init();
                void Begin();
                void Render(RenderPass& p_Pass);


            private:
                struct Resources
                {
                    Ref<Shader> MainShader;
                    Ref<DescriptorSet> MainSet;
                    Ref<Shader> PickingShader;
                    Ref<DescriptorSet> PickingSet;
                    Ref<VertexArray> VAO;
                    Ref<IndirectBuffer> IndirectBuffer;
                };

                struct InstanceData
                {
                    glm::mat4 Transform;
                    glm::vec4 Color;
                    glm::vec4 UV;
                    glm::vec4 Others; // Type, TexIndex, Thickness, Fade
                };

                struct Batch
                {
                    std::vector<InstanceData> Instances;
                    std::vector<PickingID> PickingIDs;
                    uint32_t TextureSlot = 1;
                    std::array<Ref<Texture2D>, MAX_TEXTURE_SLOTS> Textures;

                    void Reset(const Ref<Texture2D>& p_WhiteTexture)
                    {
                        Instances.clear();
                        PickingIDs.clear();
                        TextureSlot = 1;
                        Textures.fill(nullptr);
                        Textures[0] = p_WhiteTexture;
                    }
                };

                struct SpritePassData : IRenderPassData
                {
                    BatchList<Batch> Batches;
                };

            private:
                void Build(RenderPass& p_Pass);
                void Draw(RenderPass& p_Pass);

            private:
                Resources m_Resources;
        };

        class LineRenderer
        {
            public:
                LineRenderer() { Init(); }
                ~LineRenderer() = default;
                void Init();
                void Begin();
                void Render(RenderPass& p_Pass);

            private:
                struct Resources
                {
                    Ref<Shader> PrimitiveShader;
                    Ref<DescriptorSet> PrimitiveSet;
                    Ref<Shader> NonPrimitiveShader;
                    Ref<DescriptorSet> NonPrimitiveSet;
                    Ref<IndirectBuffer> IndirectBuffer;
                };

                struct InstanceData
                {
                    glm::mat4 Transform;
                    glm::vec4 Start;
                    glm::vec4 End;
                    glm::vec4 Color;
                    alignas(16) float Width;
                };

                struct Batch
                {
                    std::vector<InstanceData> Instances;
                };

                struct LinePassData : IRenderPassData
                {
                    std::unordered_map<float, BatchList<Batch>> PrimitiveBatches;
                    BatchList<Batch> NonPrimitiveBatches;
                };

            private:
                void Build(RenderPass& p_Pass);
                void Draw(RenderPass& p_Pass);

            private:
                Resources m_Resources;
        };

        class TextRenderer
        {
            public:
                TextRenderer() { Init(); }
                ~TextRenderer() = default;
                void Init();
                void Begin();
                void Render(RenderPass& p_Pass);

            private:
                struct Resources
                {
                    Ref<Shader> MainShader;
                    Ref<DescriptorSet> MainSet;
                    Ref<Shader> PickingShader;
                    Ref<DescriptorSet> PickingSet;
                    Ref<IndirectBuffer> IndirectBuffer;
                };

                struct InstanceData
                {
                    glm::mat4 Transform;
                    glm::vec4 Positions;
                    glm::vec4 Color;
                    glm::vec4 BgColor;
                    glm::vec4 UV;
                    alignas(16) float TexIndex;
                };

                struct Batch
                {
                    std::vector<InstanceData> Instances;
                    std::vector<PickingID> PickingIDs;
                    uint32_t TextureSlot = 1;
                    std::array<Ref<Texture2D>, MAX_TEXTURE_SLOTS> FontAtlasTextures;

                    void Reset(const Ref<Texture2D>& p_WhiteTexture)
                    {
                        Instances.clear();
                        PickingIDs.clear();
                        TextureSlot = 1;
                        FontAtlasTextures.fill(p_WhiteTexture);
                    }
                };

                struct TextPassData : IRenderPassData
                {
                    BatchList<Batch> Batches;
                };

            private:
                void Build(RenderPass& p_Pass);
                void Draw(RenderPass& p_Pass);

            private:
                Resources m_Resources;
        };

        class RenderCulling
        {
            public:
                void Filter(RenderPass& p_Pass);
        };

        static void Clear(RenderPass& p_Pass)
        {
            KTN_PROFILE_FUNCTION();

            if (p_Pass.Targets->Color)
                RendererCommand::ClearRenderTarget(p_Pass.Targets->Color, p_Pass.Info.ClearColor);
            if (p_Pass.Targets->Picking)
                RendererCommand::ClearRenderTarget(p_Pass.Targets->Picking, INVALID_PICKING_ID);
            if (p_Pass.Targets->Resolve)
                RendererCommand::ClearRenderTarget(p_Pass.Targets->Resolve, p_Pass.Info.ClearColor);
            if (p_Pass.Targets->Depth)
                RendererCommand::ClearRenderTarget(p_Pass.Targets->Depth, -1);
            if (p_Pass.Targets->PickingDepth)
            RendererCommand::ClearRenderTarget(p_Pass.Targets->PickingDepth, -1);
        }

        static Ref<Shader> GetShader(const std::string& p_Path)
        {
            return AssetManager::Get()->GetAsset<Shader>(AssetManager::Get()->GetHandleByPath(p_Path));
        }

        static Math::BoundingBox CalculateCommandBounds(const RenderCommand& p_Command)
        {
            KTN_PROFILE_FUNCTION_LOW();

            if (auto* box = std::get_if<Math::BoundingBox>(&p_Command.Bounds))
                return *box;

            if (auto* sphere = std::get_if<Math::BoundingSphere>(&p_Command.Bounds))
                return *sphere;

            Math::BoundingBox box = {};
            box.Set(glm::vec3(0.0f), glm::vec3(0.0f));

            if (auto* value = std::get_if<LineCommand>(&p_Command.Command))
            {
                box.Set(value->Start, value->End);
                box.Merge({ 0.0f, value->Width, 0.0f });
                box.Transform(p_Command.Transform);
            }
            else if (auto* value = std::get_if<TextCommand>(&p_Command.Command))
            {
                auto utf32String = Utils::UTF8ToUTF32(value->Text);
                auto positions = value->Font->CalculatePositions(utf32String, value->LineSpacing, value->Kerning);
                for (auto& [quad, uvs] : positions)
                {
                    glm::vec2 quadMin = { quad.x, quad.y };
                    glm::vec2 quadMax = { quad.z, quad.w };

                    box.Merge({ quadMin, 0.0f });
                    box.Merge({ quadMax, 0.0f });
                }
                box.Transform(p_Command.Transform);
            }
            else
                return Math::BoundingBox(p_Command.Transform);

            return box;
        }

        template<typename TBatch>
        static void AppendBatches(BatchList<TBatch>& p_Destination, std::vector<TBatch>& p_Source)
        {
            KTN_PROFILE_FUNCTION_LOW();

            for (auto& sourceBatch : p_Source)
            {
                if (sourceBatch.Instances.empty())
                    continue;

                if (!p_Destination.Empty() && p_Destination.back().Instances.size() + sourceBatch.Instances.size() <= MAX_INSTANCES)
                {
                    auto& destinationBatch = p_Destination.back();
                    destinationBatch.Instances.insert(destinationBatch.Instances.end(), sourceBatch.Instances.begin(), sourceBatch.Instances.end());
                }
                else
                {
                    p_Destination.NewBatch() = std::move(sourceBatch);
                }
            }
        }

        static size_t GetBuildPartitionCount(size_t p_ItemCount)
        {
            KTN_PROFILE_FUNCTION_LOW();

            if (p_ItemCount == 0)
                return 0;
            if (p_ItemCount < 1024)
                return 1;

            return std::min(p_ItemCount, std::max((size_t)1, (size_t)ThreadManager::Get().GetNumThreads()));
        }

        template<typename Fn>
        static void ForEachBuildPartition(size_t p_ItemCount, size_t p_PartitionCount, const Fn& p_Fn)
        {
            KTN_PROFILE_FUNCTION_LOW();

            if (p_PartitionCount == 0)
                return;

            auto runPartition = [&](size_t p_Partition)
            {
                const size_t baseSize   = p_ItemCount / p_PartitionCount;
                const size_t extraItems = p_ItemCount % p_PartitionCount;
                const size_t begin      = p_Partition * baseSize + std::min(p_Partition, extraItems);
                const size_t end        = begin + baseSize + (p_Partition < extraItems ? 1 : 0);
                p_Fn(p_Partition, begin, end);
            };

            if (p_PartitionCount == 1)
            {
                runPartition(0);
                return;
            }

            Execute::ForEach(0, p_PartitionCount, [&](size_t p_Begin, size_t p_End)
            {
                for (size_t partition = p_Begin; partition < p_End; ++partition)
                    runPartition(partition);
            }, 1);
        }

        static std::vector<const RenderCommand*> CollectCommandsForBuild(const std::vector<const RenderList*>& p_Lists)
        {
            KTN_PROFILE_FUNCTION_LOW();

            size_t commandCount = 0;
            for (const auto* list : p_Lists)
            {
                if (list)
                    commandCount += list->Size();
            }

            std::vector<const RenderCommand*> commands;
            commands.reserve(commandCount);

            for (const auto* list : p_Lists)
            {
                if (!list)
                    continue;

                for (const auto& command : list->GetCommands())
                    commands.push_back(&command);
            }
            return commands;
        }

} // namespace

    static RendererState* s_Renderer = nullptr;
    static SpriteRenderer* s_Sprite  = nullptr;
    static LineRenderer* s_Line      = nullptr;
    static TextRenderer* s_Text      = nullptr;
    static RenderCulling* s_Culling  = nullptr;

    void Renderer::Init()
    {
        KTN_PROFILE_FUNCTION();

        ShaderModuleLibrary::Get()->CompileStages();

        s_Renderer                               = new RendererState();

        uint32_t whiteTextureData                = 0xffffffff;
        s_Renderer->Resources.WhiteTexture       = Texture2D::Create({}, (uint8_t*)&whiteTextureData, sizeof(uint32_t));

        s_Renderer->Resources.FinalShader        = GetShader("Assets/Shaders/FinalPass.ktshader");
        s_Renderer->Resources.FinalSet           = DescriptorSet::Create({ 0, s_Renderer->Resources.FinalShader });

        s_Renderer->Resources.FinalPickingShader = GetShader("Assets/Shaders/FinalPickingPass.ktshader");
        s_Renderer->Resources.FinalPickingSet    = DescriptorSet::Create({ 0, s_Renderer->Resources.FinalPickingShader });

        s_Sprite                                 = new SpriteRenderer();
        s_Line                                   = new LineRenderer();
        s_Text                                   = new TextRenderer();
        s_Culling                                = new RenderCulling();
    }

    void Renderer::Shutdown()
    {
        KTN_PROFILE_FUNCTION();

        delete s_Renderer;
        delete s_Sprite;
        delete s_Line;
        delete s_Text;
    }

    void Renderer::BeginFrame()
    {
        KTN_PROFILE_FUNCTION();

        RendererCommand::Begin();
        ++s_Renderer->FrameNumber;

        s_Renderer->Frame.CurrentPass = nullptr;
        s_Renderer->Frame.Passes.clear();

        if (s_Sprite) s_Sprite->Begin();
        if (s_Line) s_Line->Begin();
        if (s_Text) s_Text->Begin();

        for (auto& [key, entry] : s_Renderer->TargetsCache)
            entry.Targets->ClearedThisFrame = false;
    }

    void Renderer::EndFrame()
    {
        KTN_PROFILE_FUNCTION();

        TaskManager::Get().WaitForSyncPoint(TaskManager::SyncPoint::FrameRender);

        std::unordered_map<uint64_t, std::pair<RenderPassInfo, Ref<RenderTargets>>> mapTargets;
        std::unordered_map<uint64_t, std::pair<RenderPassInfo, Ref<RenderTargets>>> pickingTargets;

        for (auto& pass : s_Renderer->Frame.Passes)
        {
            if (!pass.Info.Culling.FrustumCulling && pass.Info.Culling.MaxDistance < 0.0f)
                continue;

            pass.TreeletGroup->Wait();
            uint64_t signatureHash = 1469598103934665603ull;
            for (const auto& entry : pass.TreeSignature)
            {
                signatureHash     ^= entry.first;
                signatureHash     *= 1099511628211ull;
            }

            auto& cacheEntries = s_Renderer->CullingTrees[signatureHash];
            auto cached        = std::find_if(cacheEntries.begin(), cacheEntries.end(), [&](const Ref<CachedCullingTree>& p_Entry)
            {
                if (p_Entry->Signature.size() != pass.TreeSignature.size())
                    return false;

                for (size_t i = 0; i < pass.TreeSignature.size(); ++i)
                {
                    if (p_Entry->Signature[i].first != pass.TreeSignature[i].first)
                        return false;
                }
                return true;
            });

            if (cached != cacheEntries.end() && (*cached)->Signature == pass.TreeSignature)
            {
                pass.CullingData                = *cached;
                pass.CullingData->LastUsedFrame = s_Renderer->FrameNumber;
            }
            else if (!pass.Treelets.empty())
            {
                std::vector<Math::BVH::Tree> treelets;
                treelets.reserve(pass.Treelets.size());

                for (const auto& treelet : pass.Treelets)
                {
                    if (treelet && !treelet->Empty())
                        treelets.push_back(*treelet);
                }

                if (!treelets.empty())
                {
                    auto data           = CreateRef<CachedCullingTree>();
                    data->Signature     = pass.TreeSignature;
                    data->TopLevelTree  = Math::BVH::TreeletBuilder::Build(treelets);
                    Math::BVH::TreeOptimizer::Optimize(data->TopLevelTree);
                    data->LastUsedFrame = s_Renderer->FrameNumber;

                    size_t commandOrder = 0;
                    for (const auto* list : pass.Lists)
                    {
                        for (const auto& command : list->GetCommands())
                        {
                            if (command.WorldBodyID == UINT64_MAX)
                            {
                                const size_t primID = data->Objects.size();
                                data->Objects.push_back({ commandOrder, CalculateCommandBounds(command), command });
                            }
                            ++commandOrder;
                        }
                    }

                    if (cached == cacheEntries.end())
                        cacheEntries.push_back(data);
                    else
                        *cached = data;
                    pass.CullingData = std::move(data);
                }
            }

            s_Culling->Filter(pass);
        }

        for (auto& pass : s_Renderer->Frame.Passes)
        {
            if (pass.Info.Clear && !pass.Targets->ClearedThisFrame)
            {
                Clear(pass);
                pass.Targets->ClearedThisFrame = true;
            }

            if (s_Sprite) s_Sprite->Render(pass);
            if (s_Line) s_Line->Render(pass);
            if (s_Text) s_Text->Render(pass);

            mapTargets[pass.Info.RenderTarget ? pass.Info.RenderTarget->Handle : (AssetHandle)0] = { pass.Info, pass.Targets };

            if (pass.Info.PickingTarget)
                pickingTargets[pass.Info.PickingTarget->Handle] = { pass.Info, pass.Targets };
        }

        auto commandBuffer              = RendererCommand::GetCurrentCommandBuffer();

        for (auto& [key, targets] : mapTargets )
        {
            PipelineSpecification pspec = {};
            pspec.pShader               = s_Renderer->Resources.FinalShader;
            pspec.ClearTargets          = true;
            pspec.DepthTest             = false;
            pspec.DepthWrite            = false;
            pspec.ClearColor            = targets.first.ClearColor;
            pspec.ColorTargets[0]       = targets.first.RenderTarget;
            pspec.SwapchainTarget       = targets.first.RenderTarget == nullptr;
            pspec.DebugName             = "FinalPassPipeline - " + (targets.first.RenderTarget ? std::to_string(targets.first.RenderTarget->Handle) : "Swapchain Target");

            auto pipeline               = Pipeline::Get(pspec);

            pipeline->Begin(commandBuffer);

            commandBuffer->SetViewport(0.0f, 0.0f, targets.first.Width, targets.first.Height);

            s_Renderer->Resources.FinalSet->SetTexture("u_Texture", targets.second->Color);
            s_Renderer->Resources.FinalSet->Upload(commandBuffer);

            commandBuffer->BindSets(&s_Renderer->Resources.FinalSet);
            RendererCommand::Draw(DrawType::TRIANGLES, nullptr, 6);

            pipeline->End(commandBuffer);
        }

        for (auto& [key, targets] : pickingTargets)
        {
            PipelineSpecification pspec = {};
            pspec.pShader               = s_Renderer->Resources.FinalPickingShader;
            pspec.ClearTargets          = true;
            pspec.DepthTest             = false;
            pspec.DepthWrite            = false;
            pspec.ClearColor            = targets.first.ClearColor;
            pspec.ColorTargets[0]       = targets.first.PickingTarget;
            pspec.SwapchainTarget       = false;
            pspec.DebugName             = "FinalPassPipeline - Picking - " + std::to_string(targets.first.PickingTarget->Handle);

            auto pipeline               = Pipeline::Get(pspec);

            pipeline->Begin(commandBuffer);

            commandBuffer->SetViewport(0.0f, 0.0f, targets.first.Width, targets.first.Height);

            s_Renderer->Resources.FinalPickingSet->SetTexture("u_Texture", targets.second->Picking);
            s_Renderer->Resources.FinalPickingSet->Upload(commandBuffer);

            commandBuffer->BindSets(&s_Renderer->Resources.FinalPickingSet);
            RendererCommand::Draw(DrawType::TRIANGLES, nullptr, 6);

            pipeline->End(commandBuffer);
        }

        RendererCommand::End();

        for (auto it = s_Renderer->ListTrees.begin(); it != s_Renderer->ListTrees.end();)
        {
            if (s_Renderer->FrameNumber - it->second.LastUsedFrame > 120)
                it = s_Renderer->ListTrees.erase(it);
            else
                ++it;
        }

        for (auto cacheIt = s_Renderer->CullingTrees.begin(); cacheIt != s_Renderer->CullingTrees.end();)
        {
            auto& entries = cacheIt->second;
            entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const Ref<CachedCullingTree>& p_Entry)
            {
                return s_Renderer->FrameNumber - p_Entry->LastUsedFrame > 120;
            }), entries.end());

            if (entries.empty())
                cacheIt = s_Renderer->CullingTrees.erase(cacheIt);
            else
                ++cacheIt;
        }

        {
            static std::size_t keysToDelete[256];
            std::size_t keysToDeleteCount = 0;

            for (auto&& [key, value] : s_Renderer->TargetsCache)
            {
                if (value.Targets && (Time::GetTime() - value.TimeSinceLastAccessed) > RendererState::CacheLifeTime)
                {
                    keysToDelete[keysToDeleteCount] = key;
                    keysToDeleteCount++;
                }

                if (keysToDeleteCount >= 256)
                    break;
            }

            for (std::size_t i = 0; i < keysToDeleteCount; i++)
            {
                s_Renderer->TargetsCache[keysToDelete[i]].Targets = nullptr;
                s_Renderer->TargetsCache.erase(keysToDelete[i]);
            }
        }
    }

    void Renderer::BeginPass(const RenderPassInfo& p_PassInfo)
    {
        KTN_PROFILE_FUNCTION();

        TaskManager::Get().ExecutePhase(TaskManager::Phase::RenderPass);
        
        uint64_t hash                 = p_PassInfo.RenderTarget ? (uint64_t)p_PassInfo.RenderTarget->Handle : 0ul;
        HashCombine(hash, p_PassInfo.Width, p_PassInfo.Height, p_PassInfo.Samples);

        auto& pass                    = s_Renderer->Frame.Passes.emplace_back();
        pass.Info                     = p_PassInfo;
        pass.Frustum                  = Math::Frustum(p_PassInfo.Projection, p_PassInfo.View);
        s_Renderer->Frame.CurrentPass = &pass;
        pass.TreeSignature.clear();
        pass.Treelets.clear();
        pass.CullingData = nullptr;
        pass.FilteredList = nullptr;
        pass.TreeletGroup = CreateRef<JobGroup>();

        auto getOrCreateTargets = [&](Ref<RenderTargets>& p_Targets)
        {
            std::string text            = std::to_string(hash);

            TextureSpecification tspec  = {};
            tspec.Usage                 = TextureUsage::TEXTURE_COLOR_ATTACHMENT;
            tspec.Width                 = p_PassInfo.Width;
            tspec.Height                = p_PassInfo.Height;
            tspec.GenerateMips          = false;
            tspec.AnisotropyEnable      = false;

            if (!p_Targets->Color)
            {
                tspec.Samples           = p_PassInfo.Samples;
                tspec.Format            = TextureFormat::RGBA32_FLOAT;
                tspec.DebugName         = "Pass - ColorTarget " + text;

                p_Targets->Color        = Texture2D::Get(tspec);
            }

            tspec.Samples               = 1;
            if (p_PassInfo.Picking && !p_Targets->Picking)
            {
                tspec.Format            = TextureFormat::R32_UINT;
                tspec.DebugName         = "Pass - PickingTarget " + text;

                p_Targets->Picking      = Texture2D::Get(tspec);
            }


            if (p_PassInfo.Samples > 1 && !p_Targets->Resolve)
            {
                tspec.Format            = TextureFormat::RGBA32_FLOAT;
                tspec.DebugName         = "Pass - ResolveTarget " + text;

                p_Targets->Resolve      = Texture2D::Get(tspec);
            }

            if (!p_Targets->Depth)
            {
                tspec.Format            = TextureFormat::D32_FLOAT;
                tspec.Usage             = TextureUsage::TEXTURE_DEPTH_STENCIL_ATTACHMENT;
                tspec.DebugName         = "Pass - DepthTarget " + text;

                p_Targets->Depth        = Texture2D::Get(tspec);
            }

            if (p_PassInfo.Picking && !p_Targets->PickingDepth)
            {
                tspec.Usage             = TextureUsage::TEXTURE_DEPTH_STENCIL_ATTACHMENT;
                tspec.Format            = TextureFormat::D32_FLOAT;
                tspec.DebugName         = "Pass - PickingDepthTarget " + text;

                p_Targets->PickingDepth = Texture2D::Get(tspec);
            }
        };

        auto it = s_Renderer->TargetsCache.find(hash);
        if (it != s_Renderer->TargetsCache.end())
        {
            pass.Targets                     = it->second.Targets;
            it->second.TimeSinceLastAccessed = Time::GetTime();
            getOrCreateTargets(pass.Targets);
            return;
        }

        auto targets                   = CreateRef<RenderTargets>();
        s_Renderer->TargetsCache[hash] = { targets, Time::GetTime() };
        getOrCreateTargets(targets);

        pass.Targets                   = targets;
    }

    void Renderer::EndPass()
    {
        KTN_PROFILE_FUNCTION();

        s_Renderer->Frame.CurrentPass = nullptr;
    }

    void Renderer::Submit(const RenderList& p_RenderList)
    {
        KTN_PROFILE_FUNCTION();

        if (p_RenderList.Empty())
            return;

        auto* currPass          = s_Renderer->Frame.CurrentPass;
        if (!currPass)
            return;

        currPass->Lists.push_back(&p_RenderList);
        const uint64_t listID   = p_RenderList.GetID();
        const uint64_t revision = p_RenderList.GetRevision();
        if (!currPass->Info.Culling.FrustumCulling && currPass->Info.Culling.MaxDistance < 0.0f)
            return;

        currPass->TreeSignature.emplace_back(listID, revision);

        auto& cachedTree         = s_Renderer->ListTrees[listID];
        cachedTree.LastUsedFrame = s_Renderer->FrameNumber;
        if (cachedTree.Revision != revision || !cachedTree.Tree)
        {
            struct StaticBounds
            {
                size_t CommandIndex;
                Math::BoundingBox Bounds;
                glm::vec3 Center;
            };

            cachedTree.Revision = revision;
            cachedTree.Tree     = CreateRef<Math::BVH::Tree>();
            auto staticBounds   = Execute::Reduce(0, p_RenderList.Size(), std::vector<StaticBounds>{},
            [&](std::vector<StaticBounds>& p_Result, size_t p_Begin, size_t p_End)
            {
                for (size_t i = p_Begin; i < p_End; ++i)
                {
                    const auto& command = p_RenderList.GetCommands()[i];
                    if (command.WorldBodyID != UINT64_MAX)
                        continue;
                    auto bounds = CalculateCommandBounds(command);
                    p_Result.push_back({ i, bounds, bounds.GetCenter() });
                }
            },
            [](std::vector<StaticBounds>& p_Result, std::vector<StaticBounds>&& p_Other)
            {
                p_Result.insert(p_Result.end(), std::make_move_iterator(p_Other.begin()), std::make_move_iterator(p_Other.end()));
            }, 128);

            std::sort(staticBounds.begin(), staticBounds.end(), [](const StaticBounds& p_Left, const StaticBounds& p_Right)
            {
                return p_Left.CommandIndex < p_Right.CommandIndex;
            });

            std::vector<Math::BoundingBox> boxes(staticBounds.size());
            std::vector<glm::vec3>         centers(staticBounds.size());

            Execute::ForEach(0, staticBounds.size(), [&](size_t p_Begin, size_t p_End)
            {
                for (size_t i = p_Begin; i < p_End; ++i)
                {
                    boxes[i] = staticBounds[i].Bounds;
                    centers[i] = staticBounds[i].Center;
                }
            }, 128);

            auto treelet = cachedTree.Tree;
            if (!boxes.empty())
            {
                currPass->Treelets.push_back(treelet);
                ThreadManager::Get().ScheduleJob(currPass->TreeletGroup, [treelet, boxes = std::move(boxes), centers = std::move(centers)]() mutable
                {
                    *treelet = Math::BVH::SweepSAHBuilder::BuildTree(boxes, centers, {});
                });
            }
        }
        else
            currPass->Treelets.push_back(cachedTree.Tree);
    }

    namespace
    {
        #pragma region SpriteRenderer

        void SpriteRenderer::Init()
        {
            KTN_PROFILE_FUNCTION();

            m_Resources.MainShader        = GetShader("Assets/Shaders/Sprite.ktshader");
            m_Resources.MainSet           = DescriptorSet::Create({ 0, m_Resources.MainShader });

            if (Engine::Get().GetSettings().MousePicking)
            {
                m_Resources.PickingShader = GetShader("Assets/Shaders/SpritePicking.ktshader");
                m_Resources.PickingSet    = DescriptorSet::Create({ 0, m_Resources.PickingShader });
            }

            m_Resources.VAO = VertexArray::Create();

            float vertices[] = {
                // positions
                -0.5f, -0.5f, 0.0f,
                 0.5f, -0.5f, 0.0f,
                 0.5f,  0.5f, 0.0f,
                -0.5f,  0.5f, 0.0f
            };

            auto vbo = VertexBuffer::Create(vertices, sizeof(vertices));
            vbo->SetLayout({
                { DataType::Float3 , "a_Position"    }
            });
            m_Resources.VAO->SetVertexBuffer(vbo);

            uint32_t indices[] = {
                0, 1, 3, // first triangle
                1, 2, 3  // second triangle
            };
            auto ebo = IndexBuffer::Create(indices, sizeof(indices) / sizeof(uint32_t));
            m_Resources.VAO->SetIndexBuffer(ebo);

            m_Resources.IndirectBuffer = IndirectBuffer::Create(sizeof(DrawElementsIndirectCommand));
        }

        void SpriteRenderer::Begin()
        {
            KTN_PROFILE_FUNCTION();

        }

        void SpriteRenderer::Render(RenderPass& p_Pass)
        {
            KTN_PROFILE_FUNCTION();

            Build(p_Pass);

            Draw(p_Pass);
        }

        void SpriteRenderer::Build(RenderPass& p_Pass)
        {
            KTN_PROFILE_FUNCTION();

            auto& spriteData            = p_Pass.GetData<SpritePassData>();
            spriteData.Batches.Clear();
            const auto whiteTexture     = s_Renderer->Resources.WhiteTexture;
            const auto commands         = CollectCommandsForBuild(p_Pass.Lists);
            const size_t partitionCount = GetBuildPartitionCount(commands.size());
            std::vector<std::vector<Batch>> partitionBatches(partitionCount);

            ForEachBuildPartition(commands.size(), partitionCount, [&](size_t p_Partition, size_t p_Begin, size_t p_End)
            {
                auto& batches       = partitionBatches[p_Partition];
                Batch* currentBatch = nullptr;
                auto newBatch = [&]() -> Batch&
                {
                    batches.emplace_back();
                    batches.back().Reset(whiteTexture);
                    return batches.back();
                };

                for (size_t index = p_Begin; index < p_End; ++index)
                {
                    const auto& renderCommand = *commands[index];
                    if (!std::holds_alternative<SpriteCommand>(renderCommand.Command))
                        continue;

                    const auto& command = std::get<SpriteCommand>(renderCommand.Command);
                    if (!currentBatch || currentBatch->Instances.size() >= (size_t)MAX_INSTANCES)
                        currentBatch    = &newBatch();

                    float textureIndex = 0.0f;
                    if (command.Texture)
                    {
                        for (uint32_t slot = 1; slot < currentBatch->TextureSlot; ++slot)
                        {
                            if (currentBatch->Textures[slot]->Handle == command.Texture->Handle)
                            {
                                textureIndex = (float)slot;
                                break;
                            }
                        }

                        if (textureIndex == 0.0f)
                        {
                            if (currentBatch->TextureSlot >= MAX_TEXTURE_SLOTS)
                                currentBatch = &newBatch();

                            textureIndex     = (float)currentBatch->TextureSlot;
                            currentBatch->Textures[currentBatch->TextureSlot] = command.Texture;
                            ++currentBatch->TextureSlot;
                        }
                    }

                    InstanceData data = {};
                    data.Transform    = renderCommand.Transform;
                    data.Color        = command.Color;
                    data.UV           = { 0.0f, 0.0f, 1.0f, 1.0f };
                    data.Others.x     = command.Type == RenderType2D::Quad ? 0.0f : 1.0f;
                    data.Others.y     = textureIndex;
                    data.Others.z     = command.Thickness;
                    data.Others.w     = command.Fade;

                    if (command.Texture)
                    {
                        if (command.UseDirectUVs)
                            data.UV                         = command.UV;
                        else
                        {
                            const auto texSize              = glm::vec2(command.Texture->GetWidth(), command.Texture->GetHeight());
                            if (texSize.x > 0.0f && texSize.y > 0.0f)
                            {
                                const glm::vec2 spriteSize  = command.Size == glm::vec2(0) ? texSize : command.Size;
                                const glm::vec2 tile        = { command.Scale.x == 0 ? 1.0f : command.Scale.x, command.Scale.y == 0 ? 1.0f : command.Scale.y };
                                const glm::vec2 pixelOffset = command.BySize ? command.Offset * spriteSize : command.Offset;
                                const glm::vec2 pixelSize   = tile * spriteSize;
                                const glm::vec2 min         = pixelOffset / texSize;
                                const glm::vec2 max         = (pixelOffset + pixelSize) / texSize;
                                data.UV                     = glm::vec4(min, max);
                            }
                        }
                    }

                    currentBatch->Instances.push_back(data);

                    if (p_Pass.Info.Picking)
                        currentBatch->PickingIDs.push_back(renderCommand.ID);
                }
            });

            for (auto& batches : partitionBatches)
            {
                for (auto& batch : batches)
                    spriteData.Batches.NewBatch() = std::move(batch);
            }
        }

        void SpriteRenderer::Draw(RenderPass& p_Pass)
        {
            KTN_PROFILE_FUNCTION();

            auto& spriteData            = p_Pass.GetData<SpritePassData>();
            if (spriteData.Batches.Empty())
                return;

            if (spriteData.Batches.GetCount() == 1 && spriteData.Batches[0].Instances.empty())
                return;

            PipelineSpecification pspec = {};
            pspec.pShader               = m_Resources.MainShader;
            pspec.TransparencyEnabled   = false;
            pspec.ColorTargets[0]       = p_Pass.Targets->Color;
            pspec.DepthTarget           = p_Pass.Targets->Depth;
            pspec.ResolveTexture        = p_Pass.Targets->Resolve;
            pspec.Samples               = p_Pass.Info.Samples;
            pspec.ClearTargets          = false;
            pspec.ClearColor            = p_Pass.Info.ClearColor;
            pspec.DebugName             = "SpriteMainPipeline";

            auto pipeline               = Pipeline::Get(pspec);

            auto commandBuffer          = RendererCommand::GetCurrentCommandBuffer();
            auto vp                     = p_Pass.Info.Projection * p_Pass.Info.View;

            pipeline->Begin(commandBuffer);

            RendererCommand::SetViewport(0.0f, 0.0f, p_Pass.Info.Width, p_Pass.Info.Height);

            for (auto& batch : spriteData.Batches)
            {
                m_Resources.MainSet->SetUniform("Camera", "u_ViewProjection", &vp);
                m_Resources.MainSet->Upload(commandBuffer);

                m_Resources.MainSet->SetUniform("u_Instances", "Instances", batch.Instances.data(), batch.Instances.size() * sizeof(InstanceData));
                m_Resources.MainSet->Upload(commandBuffer);

                m_Resources.MainSet->SetTexture("u_Textures", batch.Textures.data(), batch.TextureSlot);
                m_Resources.MainSet->Upload(commandBuffer);

                DrawElementsIndirectCommand command      = { 6, (uint32_t)batch.Instances.size(), 0, 0, 0 };
                m_Resources.IndirectBuffer->SetData(&command, sizeof(command));

                commandBuffer->BindSets(&m_Resources.MainSet);
                RendererCommand::DrawIndexedIndirect(DrawType::TRIANGLES, m_Resources.VAO, m_Resources.IndirectBuffer);

                Engine::Get().GetStats().DrawCalls      += 1;
                Engine::Get().GetStats().TrianglesCount += (uint32_t)batch.Instances.size() * 2;
            }

            pipeline->End(commandBuffer);


            if (p_Pass.Info.Picking)
            {
                PipelineSpecification pspec = {};
                pspec.pShader               = m_Resources.PickingShader;
                pspec.TransparencyEnabled   = false;
                pspec.ColorTargets[0]       = p_Pass.Targets->Picking;
                pspec.DepthTarget           = p_Pass.Targets->PickingDepth;
                pspec.DepthWrite            = false;
                pspec.Samples               = 1;
                pspec.ClearTargets          = false;
                pspec.ClearColor            = p_Pass.Info.ClearColor;
                pspec.DebugName             = "SpritePickingPipeline";

                auto pickingPipeline        = Pipeline::Get(pspec);

                pickingPipeline->Begin(commandBuffer);

                RendererCommand::SetViewport(0.0f, 0.0f, p_Pass.Info.Width, p_Pass.Info.Height);

                for (auto& batch : spriteData.Batches)
                {
                    m_Resources.PickingSet->SetUniform("Camera", "u_ViewProjection", &vp);
                    m_Resources.PickingSet->Upload(commandBuffer);

                    m_Resources.PickingSet->SetUniform("u_Instances", "Instances", batch.Instances.data(), batch.Instances.size() * sizeof(InstanceData));
                    m_Resources.PickingSet->Upload(commandBuffer);

                    PickingID count         = static_cast<PickingID>(batch.PickingIDs.size());
                    size_t bufferSize       = sizeof(PickingID) + sizeof(PickingID) * batch.PickingIDs.size();
                    m_Resources.PickingSet->PrepareStorageBuffer("PickingBuffer", bufferSize);
                    m_Resources.PickingSet->SetStorage("PickingBuffer", "Count", &count, sizeof(PickingID));
                    m_Resources.PickingSet->SetStorage("PickingBuffer", "PickingIDs", batch.PickingIDs.data(), sizeof(PickingID) * batch.PickingIDs.size());
                    m_Resources.PickingSet->Upload(commandBuffer);

                    commandBuffer->BindSets(&m_Resources.PickingSet);
                    RendererCommand::DrawIndexedIndirect(DrawType::TRIANGLES, m_Resources.VAO, m_Resources.IndirectBuffer);

                    Engine::Get().GetStats().DrawCalls += 1;
                }
                pickingPipeline->End(commandBuffer);
            }
        }

        #pragma endregion

        #pragma region LineRenderer

        void LineRenderer::Init()
        {
            KTN_PROFILE_FUNCTION();

            m_Resources.PrimitiveShader    = GetShader("Assets/Shaders/PrimitiveLine.ktshader");
            m_Resources.PrimitiveSet       = DescriptorSet::Create({ 0, m_Resources.PrimitiveShader });

            m_Resources.NonPrimitiveShader = GetShader("Assets/Shaders/NonPrimitiveLine.ktshader");
            m_Resources.NonPrimitiveSet    = DescriptorSet::Create({ 0, m_Resources.NonPrimitiveShader });

            m_Resources.IndirectBuffer     = IndirectBuffer::Create(sizeof(DrawElementsIndirectCommand));
        }

        void LineRenderer::Begin()
        {
            KTN_PROFILE_FUNCTION();

        }

        void LineRenderer::Render(RenderPass& p_Pass)
        {
            KTN_PROFILE_FUNCTION();

            Build(p_Pass);

            Draw(p_Pass);
        }

        void LineRenderer::Build(RenderPass& p_Pass)
        {
            KTN_PROFILE_FUNCTION();

            auto& lineData = p_Pass.GetData<LinePassData>();
            lineData.PrimitiveBatches.clear();
            lineData.NonPrimitiveBatches.Clear();

            struct PartitionBatches
            {
                std::unordered_map<float, std::vector<Batch>> Primitive;
                std::vector<Batch> NonPrimitive;
            };

            const auto commands         = CollectCommandsForBuild(p_Pass.Lists);
            const size_t partitionCount = GetBuildPartitionCount(commands.size());
            std::vector<PartitionBatches> partitionBatches(partitionCount);

            ForEachBuildPartition(commands.size(), partitionCount, [&](size_t p_Partition, size_t p_Begin, size_t p_End)
            {
                auto& local = partitionBatches[p_Partition];
                auto append = [](std::vector<Batch>& p_Batches, const InstanceData& p_Data)
                {
                    if (p_Batches.empty() || p_Batches.back().Instances.size() >= (size_t)MAX_INSTANCES)
                        p_Batches.emplace_back();

                    p_Batches.back().Instances.push_back(p_Data);
                };

                for (size_t index = p_Begin; index < p_End; ++index)
                {
                    const auto& renderCommand = *commands[index];
                    if (!std::holds_alternative<LineCommand>(renderCommand.Command))
                        continue;

                    const auto& command = std::get<LineCommand>(renderCommand.Command);
                    InstanceData data   = {};
                    data.Transform      = renderCommand.Transform;
                    data.Start          = glm::vec4(command.Start, 1.0f);
                    data.End            = glm::vec4(command.End, 1.0f);
                    data.Color          = command.Color;
                    data.Width          = command.Width;

                    if (command.Primitive)
                        append(local.Primitive[command.Width], data);
                    else
                        append(local.NonPrimitive, data);
                }
            });

            for (auto& partition : partitionBatches)
            {
                for (auto& [width, batches] : partition.Primitive)
                    AppendBatches(lineData.PrimitiveBatches[width], batches);

                AppendBatches(lineData.NonPrimitiveBatches, partition.NonPrimitive);
            }
        }

        void LineRenderer::Draw(RenderPass& p_Pass)
        {
            KTN_PROFILE_FUNCTION();

            auto& lineData              = p_Pass.GetData<LinePassData>();
            if (lineData.PrimitiveBatches.empty() && lineData.NonPrimitiveBatches.Empty()) return;

            PipelineSpecification pspec = {};
            pspec.pShader               = m_Resources.PrimitiveShader;
            pspec.TransparencyEnabled   = false;
            pspec.ColorTargets[0]       = p_Pass.Targets->Color;
            pspec.DepthTarget           = p_Pass.Targets->Depth;
            pspec.ResolveTexture        = p_Pass.Targets->Resolve;
            pspec.Samples               = p_Pass.Info.Samples;
            pspec.ClearTargets          = false;
            pspec.ClearColor            = p_Pass.Info.ClearColor;
            
            auto commandBuffer          = RendererCommand::GetCurrentCommandBuffer();
            auto vp                     = p_Pass.Info.Projection * p_Pass.Info.View;

            for (auto& [width, batches] : lineData.PrimitiveBatches)
            {
                if (batches.GetCount() == 1 && batches[0].Instances.empty()) continue;

                pspec.LineWidth         = width;
                pspec.DebugName         = "PrimitivePipeline Width: " + std::to_string(width);

                auto pipeline           = Pipeline::Get(pspec);
                pipeline->Begin(commandBuffer);

                RendererCommand::SetViewport(0.0f, 0.0f, p_Pass.Info.Width, p_Pass.Info.Height);

                for (auto& batch : batches)
                {
                    m_Resources.PrimitiveSet->SetUniform("Camera", "u_ViewProjection", &vp);
                    m_Resources.PrimitiveSet->Upload(commandBuffer);

                    m_Resources.PrimitiveSet->SetUniform("u_Instances", "Instances", batch.Instances.data(), batch.Instances.size() * sizeof(InstanceData));
                    m_Resources.PrimitiveSet->Upload(commandBuffer);

                    DrawIndirectCommand command = {
                        2, (uint32_t)batch.Instances.size(), 0, 0
                    };
                    m_Resources.IndirectBuffer->SetData(&command, sizeof(command));

                    commandBuffer->BindSets(&m_Resources.PrimitiveSet);
                    RendererCommand::DrawIndirect(DrawType::LINES, nullptr, m_Resources.IndirectBuffer);

                    Engine::Get().GetStats().DrawCalls += 1;
                }

                pipeline->End(commandBuffer);
            }

            if (lineData.NonPrimitiveBatches.GetCount() == 1 && lineData.NonPrimitiveBatches[0].Instances.empty()) return;

            pspec.pShader               = m_Resources.NonPrimitiveShader;
            pspec.DebugName             = "NonPrimitivePipeline";

            auto pipeline               = Pipeline::Get(pspec);
            pipeline->Begin(commandBuffer);

            RendererCommand::SetViewport(0.0f, 0.0f, p_Pass.Info.Width, p_Pass.Info.Height);

            for (auto& batch : lineData.NonPrimitiveBatches)
            {
                m_Resources.NonPrimitiveSet->SetUniform("Camera", "u_ViewProjection", &vp);
                m_Resources.NonPrimitiveSet->Upload(commandBuffer);

                m_Resources.NonPrimitiveSet->SetUniform("u_Instances", "Instances", batch.Instances.data(), batch.Instances.size() * sizeof(InstanceData));
                m_Resources.NonPrimitiveSet->Upload(commandBuffer);

                DrawIndirectCommand command = {
                    2, (uint32_t)batch.Instances.size(), 0, 0
                };
                m_Resources.IndirectBuffer->SetData(&command, sizeof(command));

                commandBuffer->BindSets(&m_Resources.NonPrimitiveSet);
                RendererCommand::DrawIndirect(DrawType::LINES, nullptr, m_Resources.IndirectBuffer);

                Engine::Get().GetStats().DrawCalls += 1;
            }

            pipeline->End(commandBuffer);
        }

        #pragma endregion

        #pragma region TextRenderer

        void TextRenderer::Init()
        {
            KTN_PROFILE_FUNCTION();

            m_Resources.MainShader = GetShader("Assets/Shaders/Text.ktshader");
            m_Resources.MainSet = DescriptorSet::Create({ 0, m_Resources.MainShader });

            if (Engine::Get().GetSettings().MousePicking)
            {
                m_Resources.PickingShader = GetShader("Assets/Shaders/TextPicking.ktshader");
                m_Resources.PickingSet = DescriptorSet::Create({ 0, m_Resources.PickingShader });
            }

            m_Resources.IndirectBuffer = IndirectBuffer::Create(sizeof(DrawElementsIndirectCommand));
        }

        void TextRenderer::Begin()
        {
            KTN_PROFILE_FUNCTION();

        }

        void TextRenderer::Render(RenderPass& p_Pass)
        {
            KTN_PROFILE_FUNCTION();

            Build(p_Pass);

            Draw(p_Pass);
        }

        void TextRenderer::Build(RenderPass& p_Pass)
        {
            KTN_PROFILE_FUNCTION();

            auto& textData          = p_Pass.GetData<TextPassData>();
            textData.Batches.Clear();

            const auto whiteTexture          = s_Renderer->Resources.WhiteTexture;
            std::atomic_bool hasInvalidFont  = false;
            std::atomic_bool hasInvalidAtlas = false;
            const auto commands              = CollectCommandsForBuild(p_Pass.Lists);
            const size_t partitionCount      = GetBuildPartitionCount(commands.size());
            std::vector<std::vector<Batch>> partitionBatches(partitionCount);

            ForEachBuildPartition(commands.size(), partitionCount, [&](size_t p_Partition, size_t p_Begin, size_t p_End)
            {
                auto& batches       = partitionBatches[p_Partition];
                Batch* currentBatch = nullptr;
                auto newBatch       = [&]() -> Batch&
                {
                    batches.emplace_back();
                    batches.back().Reset(whiteTexture);
                    return batches.back();
                };

                auto ensureInstanceCapacity = [&]() -> Batch&
                {
                    if (!currentBatch || currentBatch->Instances.size() >= (size_t)MAX_INSTANCES)
                        currentBatch = &newBatch();

                    return *currentBatch;
                };

                for (size_t index = p_Begin; index < p_End; ++index)
                {
                    const auto& renderCommand = *commands[index];
                    if (!std::holds_alternative<TextCommand>(renderCommand.Command))
                        continue;

                    const auto& command       = std::get<TextCommand>(renderCommand.Command);
                    if (!command.Font)
                    {
                        hasInvalidFont.store(true, std::memory_order_relaxed);
                        continue;
                    }

                    const auto utf32String   = Utils::UTF8ToUTF32(command.Text);
                    const auto positions     = command.Font->CalculatePositions(utf32String, command.LineSpacing, command.Kerning);
                    const auto texture       = command.Font->GetAtlasTexture();
                    const bool hasValidAtlas = texture && texture->GetWidth() > 0 && texture->GetHeight() > 0;
                    
                    if (!hasValidAtlas && !positions.empty())
                        hasInvalidAtlas.store(true, std::memory_order_relaxed);

                    if (command.DrawBg && command.BgColor.a > 0.0f)
                    {
                        glm::vec2 minPos{ 0.0f }, maxPos{ 0.0f };
                        if (auto bounds = std::get_if<Math::BoundingBox>(&renderCommand.Bounds))
                        {
                            minPos      = bounds->GetMin();
                            maxPos      = bounds->GetMax();
                        }
                        else
                        {
                            for (size_t i = 0; i < positions.size(); ++i)
                            {
                                const auto& pos = positions[i].first;
                                const glm::vec2 quadMin{ pos.x, pos.y };
                                const glm::vec2 quadMax{ pos.z, pos.w };
                                minPos          = i == 0 ? quadMin : glm::min(minPos, quadMin);
                                maxPos          = glm::max(maxPos, quadMax);
                            }
                        }

                        auto& batch         = ensureInstanceCapacity();
                        InstanceData bgData = {};
                        bgData.Transform    = renderCommand.Transform;
                        bgData.Positions    = { minPos, maxPos };
                        bgData.Color        = command.BgColor;
                        bgData.BgColor      = command.BgColor;
                        bgData.UV           = { glm::vec2(0.0f), glm::vec2(1.0f) };
                        bgData.TexIndex     = 0.0f;
                        batch.Instances.push_back(bgData);

                        if (p_Pass.Info.Picking)
                            batch.PickingIDs.push_back(renderCommand.ID);
                    }

                    if (!hasValidAtlas)
                        continue;

                    for (const auto& [pos, uvs] : positions)
                    {
                        auto& batch        = ensureInstanceCapacity();
                        float textureIndex = 0.0f;
                        for (uint32_t slot = 1; slot < batch.TextureSlot; ++slot)
                        {
                            if (batch.FontAtlasTextures[slot]->Handle == texture->Handle)
                            {
                                textureIndex = (float)slot;
                                break;
                            }
                        }

                        if (textureIndex == 0.0f)
                        {
                            if (batch.TextureSlot >= MAX_TEXTURE_SLOTS)
                            {
                                currentBatch = &newBatch();
                                textureIndex = (float)currentBatch->TextureSlot;
                            }
                            else
                            {
                                textureIndex = (float)batch.TextureSlot;
                            }

                            currentBatch->FontAtlasTextures[currentBatch->TextureSlot] = texture;
                            ++currentBatch->TextureSlot;
                        }

                        const glm::vec2 texelSize(1.0f / texture->GetWidth(), 1.0f / texture->GetHeight());
                        const glm::vec2 texCoordMin = glm::vec2(uvs.x, uvs.y) * texelSize;
                        const glm::vec2 texCoordMax = glm::vec2(uvs.z, uvs.w) * texelSize;

                        InstanceData data = {};
                        data.Transform    = renderCommand.Transform;
                        data.Positions    = pos;
                        data.Color        = command.Color;
                        data.BgColor      = command.CharBgColor;
                        data.UV           = { texCoordMin, texCoordMax };
                        data.TexIndex     = textureIndex;

                        currentBatch->Instances.push_back(data);

                        if (p_Pass.Info.Picking)
                            currentBatch->PickingIDs.push_back(renderCommand.ID);
                    }
                }
            });

            for (auto& batches : partitionBatches)
            {
                for (auto& batch : batches)
                    textData.Batches.NewBatch() = std::move(batch);
            }

            if (hasInvalidFont.load(std::memory_order_relaxed))
                KTN_CORE_ERROR("Text render command has no font asset.");

            if (hasInvalidAtlas.load(std::memory_order_relaxed))
                KTN_CORE_ERROR("Text font has no valid atlas texture; glyphs were skipped.");
        }

        void TextRenderer::Draw(RenderPass& p_Pass)
        {
            KTN_PROFILE_FUNCTION();

            auto& textData              = p_Pass.GetData<TextPassData>();
            if (textData.Batches.Empty()) return;
            if (textData.Batches.GetCount() == 1 && textData.Batches[0].Instances.empty()) return;

            PipelineSpecification pspec = {};
            pspec.pShader               = m_Resources.MainShader;
            pspec.TransparencyEnabled   = true;
            pspec.BlendModes[0]         = BlendMode::SrcAlphaOneMinusSrcAlpha;
            pspec.ColorTargets[0]       = p_Pass.Targets->Color;
            pspec.DepthTarget           = p_Pass.Targets->Depth;
            pspec.ResolveTexture        = p_Pass.Targets->Resolve;
            pspec.Samples               = p_Pass.Info.Samples;
            pspec.ClearTargets          = false;
            pspec.ClearColor            = p_Pass.Info.ClearColor;
            pspec.DebugName             = "TextMainPipeline";

            auto pipeline               = Pipeline::Get(pspec);

            auto commandBuffer          = RendererCommand::GetCurrentCommandBuffer();
            auto vp                     = p_Pass.Info.Projection * p_Pass.Info.View;

            pipeline->Begin(commandBuffer);

            RendererCommand::SetViewport(0.0f, 0.0f, p_Pass.Info.Width, p_Pass.Info.Height);

            for (auto& batch : textData.Batches)
            {
                m_Resources.MainSet->SetUniform("Camera", "u_ViewProjection", &vp);
                m_Resources.MainSet->Upload(commandBuffer);

                m_Resources.MainSet->SetUniform("u_Instances", "Instances", batch.Instances.data(), batch.Instances.size() * sizeof(InstanceData));
                m_Resources.MainSet->Upload(commandBuffer);

                m_Resources.MainSet->SetTexture("u_FontAtlasTextures", batch.FontAtlasTextures.data(), (uint32_t)batch.FontAtlasTextures.size());
                m_Resources.MainSet->Upload(commandBuffer);

                DrawElementsIndirectCommand command = { 6, (uint32_t)batch.Instances.size(), 0, 0, 0 };
                m_Resources.IndirectBuffer->SetData(&command, sizeof(command));

                commandBuffer->BindSets(&m_Resources.MainSet);
                RendererCommand::DrawIndirect(DrawType::TRIANGLE_STRIP, nullptr, m_Resources.IndirectBuffer);

                Engine::Get().GetStats().DrawCalls      += 1;
                Engine::Get().GetStats().TrianglesCount += (uint32_t)batch.Instances.size() * 2;
            }

            pipeline->End(commandBuffer);

            if (p_Pass.Info.Picking)
            {
                PipelineSpecification pspec = {};
                pspec.pShader               = m_Resources.PickingShader;
                pspec.TransparencyEnabled   = false;
                pspec.ColorTargets[0]       = p_Pass.Targets->Picking;
                pspec.DepthTarget           = p_Pass.Targets->PickingDepth;
                pspec.DepthWrite            = false;
                pspec.ClearTargets          = false;
                pspec.Samples               = 1;
                pspec.DebugName             = "TextPickingPipeline";

                auto pickingPipeline        = Pipeline::Get(pspec);

                pickingPipeline->Begin(commandBuffer);

                RendererCommand::SetViewport(0.0f, 0.0f, p_Pass.Info.Width, p_Pass.Info.Height);

                for (auto& batch : textData.Batches)
                {
                    m_Resources.PickingSet->SetUniform("Camera", "u_ViewProjection", &vp);
                    m_Resources.PickingSet->Upload(commandBuffer);

                    m_Resources.PickingSet->SetUniform("u_Instances", "Instances", batch.Instances.data(), batch.Instances.size() * sizeof(InstanceData));
                    m_Resources.PickingSet->Upload(commandBuffer);

                    PickingID count         = static_cast<PickingID>(batch.PickingIDs.size());
                    size_t bufferSize       = sizeof(PickingID) + sizeof(PickingID) * batch.PickingIDs.size();
                    m_Resources.PickingSet->PrepareStorageBuffer("PickingBuffer", bufferSize);
                    m_Resources.PickingSet->SetStorage("PickingBuffer", "Count", &count, sizeof(PickingID));
                    m_Resources.PickingSet->SetStorage("PickingBuffer", "PickingIDs", batch.PickingIDs.data(), sizeof(PickingID) * batch.PickingIDs.size());
                    m_Resources.PickingSet->Upload(commandBuffer);

                    commandBuffer->BindSets(&m_Resources.PickingSet);
                    RendererCommand::DrawIndirect(DrawType::TRIANGLE_STRIP, nullptr, m_Resources.IndirectBuffer);

                    Engine::Get().GetStats().DrawCalls += 1;
                }

                pickingPipeline->End(commandBuffer);
            }
        }

        #pragma endregion

        #pragma region RenderCulling

        void RenderCulling::Filter(RenderPass& p_Pass)
        {
            KTN_PROFILE_FUNCTION();

            if (p_Pass.Lists.empty())
                return;

            auto& info = p_Pass.Info;
            if (!info.Culling.FrustumCulling && info.Culling.MaxDistance < 0.0f)
                return;

            const glm::vec3 cameraPosition = glm::inverse(info.View)[3];
            const float maxDistanceSquared = info.Culling.MaxDistance * info.Culling.MaxDistance;
            auto isWithinDistance = [&](const Math::BoundingBox& p_Bounds)
            {
                if (info.Culling.MaxDistance < 0.0f)
                    return true;
                const glm::vec3 closestPoint = glm::clamp(cameraPosition, p_Bounds.GetMin(), p_Bounds.GetMax());
                return glm::length2(closestPoint - cameraPosition) <= maxDistanceSquared;
            };

            std::vector<std::pair<size_t, RenderCommand>> orderedCommands;
            if (p_Pass.CullingData && !p_Pass.CullingData->Objects.empty() && !p_Pass.CullingData->TopLevelTree.Empty())
            {
                const auto& cullingData  = *p_Pass.CullingData;
                const auto& tree         = cullingData.TopLevelTree;
                const uint32_t planeMask = info.Culling.FrustumCulling ? Math::BVH::PlaneMask_All : 0u;

                const Math::BVH::FrustumQuery frustumQuery(p_Pass.Frustum.GetPlanes(), planeMask);
                std::vector<size_t>           visiblePrimitiveIDs;
                std::stack<Math::BVH::Index>  visibleRanges;

                tree.Intersect(frustumQuery, tree.GetRoot().Idx, visibleRanges,
                [&](size_t p_TreePrimitiveIndex)
                {
                    const size_t primitiveID = tree.GetPrimID(p_TreePrimitiveIndex);
                    if (primitiveID >= cullingData.Objects.size())
                    {
                        KTN_CORE_ERROR("PrimID '{}' doesn't exist!", primitiveID);
                        return false;
                    }

                    const auto& object = cullingData.Objects[primitiveID];
                    return isWithinDistance(object.Bounds) &&
                    (!info.Culling.FrustumCulling || p_Pass.Frustum.Intersects(object.Bounds) != Intersection::Outside);
                },
                [&](const Math::BVH::Node& p_Left, const Math::BVH::Node& p_Right)
                {
                    return Math::BVH::InnerNodeIntersection{
                        .HitLeft    = isWithinDistance(p_Left.Bounds),
                        .HitRight   = isWithinDistance(p_Right.Bounds),
                        .ShouldSwap = false
                    };
                });

                while (!visibleRanges.empty())
                {
                    const Math::BVH::Index range = visibleRanges.top();
                    visibleRanges.pop();

                    for (size_t treePrimitiveIndex = range.FirstID(); treePrimitiveIndex < range.FirstID() + range.PrimCount(); ++treePrimitiveIndex)
                        visiblePrimitiveIDs.push_back(tree.GetPrimID(treePrimitiveIndex));
                }

                std::sort(visiblePrimitiveIDs.begin(), visiblePrimitiveIDs.end());
                orderedCommands.reserve(visiblePrimitiveIDs.size());

                for (const size_t primitiveID : visiblePrimitiveIDs)
                {
                    const auto& object = cullingData.Objects[primitiveID];
                    orderedCommands.emplace_back(object.PrimID, object.Command);
                }
            }

            std::vector<std::pair<size_t, const RenderCommand*>> linkedCommands;
            size_t commandOrder      = 0;
            for (const auto* list : p_Pass.Lists)
            {
                const auto& commands = list->GetCommands();
                for (const size_t index : list->GetWorldBodyCommandIndices())
                {
                    if (index < commands.size())
                        linkedCommands.emplace_back(commandOrder + index, &commands[index]);
                }

                commandOrder += list->Size();
            }

            auto visibleLinkedCommands = Execute::Reduce(0, linkedCommands.size(), std::vector<std::pair<size_t, RenderCommand>>{},
            [&](std::vector<std::pair<size_t, RenderCommand>>& p_Result, size_t p_Begin, size_t p_End)
            {
                for (size_t i = p_Begin; i < p_End; ++i)
                {
                    const auto& [order, command]   = linkedCommands[i];
                    const Math::BoundingBox bounds = CalculateCommandBounds(*command);

                    if (isWithinDistance(bounds) && (!info.Culling.FrustumCulling || p_Pass.Frustum.Intersects(bounds) != Intersection::Outside))
                        p_Result.emplace_back(order, *command);
                }
            },
            [](std::vector<std::pair<size_t, RenderCommand>>& p_Result, std::vector<std::pair<size_t, RenderCommand>>&& p_Other)
            {
                p_Result.insert(p_Result.end(), std::make_move_iterator(p_Other.begin()), std::make_move_iterator(p_Other.end()));
            }, 128);

            orderedCommands.insert(orderedCommands.end(), std::make_move_iterator(visibleLinkedCommands.begin()), std::make_move_iterator(visibleLinkedCommands.end()));
            std::sort(orderedCommands.begin(), orderedCommands.end(), [](const auto& p_Left, const auto& p_Right)
            {
                return p_Left.first < p_Right.first;
            });

            std::vector<RenderCommand> visibleCommands;
            visibleCommands.reserve(orderedCommands.size());

            for (auto& [order, command] : orderedCommands)
                visibleCommands.push_back(std::move(command));

            p_Pass.FilteredList = CreateRef<RenderList>();
            p_Pass.FilteredList->ReplaceCommands(std::move(visibleCommands));
            p_Pass.Lists.clear();
            p_Pass.Lists.push_back(p_Pass.FilteredList.get());
        }

        #pragma endregion

    } // namespace

} // namespace KTN