#pragma once
#include "Koten/Core/Base.h"
#include "Components.h"
#include "SceneGraph.h"
#include "Koten/Systems/SystemManager.h"
#include "Koten/Asset/Asset.h"
#include "Koten/Graphics/RenderList.h"

// lib
#include <entt/entt.hpp>

// std
#include <string>



namespace KTN
{
    struct CustomRenderList
    {
        bool Enabled = true;
        // if 0, use the RenderTarget or the Viewport w/h
        uint32_t Width  = 0, Height = 0;
        Ref<Texture2D> RenderTarget = nullptr;

        RenderCullingSettings Culling = { true, 1000.0f };

        std::variant<std::monostate, ViewportViewData> CameraData = std::monostate{};
        RenderList List = {};

        std::vector<uint32_t> WorldBodies;
    };

    class KTN_API Entity;

    template<typename T>
    concept HasOnComponentAdded = requires(T p_Component, Scene* p_Scene, Entity* p_Entity)
    {
        { p_Component.OnComponentAdded(p_Scene, p_Entity) };
    };

    template<typename T>
    concept HasOnComponentRemoved = requires(T p_Component, Scene* p_Scene, Entity* p_Entity)
    {
        { p_Component.OnComponentRemoved(p_Scene, p_Entity) };
    };

    struct SceneConfig
    {
        bool UsePhysics2D = true;
    };

    class KTN_API Scene : public Asset
    {
        public:
            Scene();
            Scene(const Scene&) = default;
            ~Scene();

            static void Copy(const Ref<Scene>& p_Src, const Ref<Scene>& p_Dest);
            static Entity DuplicateEntity(const Entity& p_Entity);
            static Ref<Scene> Copy(const Ref<Scene>& p_Scene);
            static bool ProccessEntityRenderCommand(RenderCommand& p_Command, Entity& p_Entity);

            Entity CreateEntity(const std::string& p_Tag = std::string());
            Entity CreateEntity(UUID p_UUID, const std::string& p_Tag = std::string());

            void UpdateRenderList();

            void OnUpdate();

            void OnSimulationStart();
            void OnSimulationStop();
            void OnUpdateSimulation();

            void OnRuntimeStart();
            void OnRuntimeStop();

            void OnUpdateRuntime();

            void OnViewportUpdate(const Ref<ViewportContext>& p_Viewport);
            void OnViewportRender(const Ref<ViewportContext>& p_Viewport);

            void SetIsPaused(bool p_Paused) { m_IsPaused = p_Paused; }

            void SetEntityTransform(Entity p_Entity, const glm::vec3& p_Pos = glm::vec3{ 0.0f }, const glm::vec3& p_Scale = glm::vec3{ 1.0f }, const glm::vec3& p_Rot = glm::vec3{ 0.0f });

            void Step(int p_Frames = 1);

            void DestroyCustomRenderList(uint32_t p_ID);

            bool IsPaused() const { return m_IsPaused; }
            Entity GetEntityByUUID(UUID p_UUID);
            Entity GetEntityByTag(const std::string& p_Tag);
            Unique<SystemManager>& GetSystemManager() { return m_SystemManager; }
            const std::unordered_map<UUID, entt::entity>& GetEntityMap() const { return m_EntityMap; }
            entt::registry& GetRegistry() { return m_Registry; }
            SceneConfig& GetConfig() { return m_Config; }

            std::unordered_map<uint32_t, CustomRenderList>& GetCustomRenderLists() { return m_CustomRenderLists; }

            uint32_t CreateCustomRenderList();
            CustomRenderList& GetCustomRenderList(uint32_t p_ID) { return m_CustomRenderLists[p_ID]; }

            ASSET_CLASS_METHODS(Scene)
        private:
            void RemoveSystems();

            template<typename T>
            static void OnComponentAdded(entt::registry& p_Registry, entt::entity p_Entity)
            {
                KTN_PROFILE_FUNCTION_LOW();

                auto& comp = p_Registry.get<T>(p_Entity);

                if constexpr (HasOnComponentAdded<T>)
                {
                    Scene* scene = p_Registry.ctx().get<Scene*>();
                    Entity e(p_Entity, scene);

                    comp.OnComponentAdded(scene, &e);
                }
            }

            template<typename T>
            static void OnComponentRemoved(entt::registry& p_Registry, entt::entity p_Entity)
            {
                KTN_PROFILE_FUNCTION_LOW();

                auto& comp = p_Registry.get<T>(p_Entity);

                if constexpr (HasOnComponentRemoved<T>)
                {
                    Scene* scene = p_Registry.ctx().get<Scene*>();
                    Entity e(p_Entity, scene);

                    comp.OnComponentRemoved(scene, &e);
                }
            }

            template<typename T>
            static void RegisterComponent(entt::registry& p_Registry)
            {
                KTN_PROFILE_FUNCTION_LOW();

                p_Registry.on_construct<T>().template connect<&Scene::template OnComponentAdded<T>>();
                p_Registry.on_destroy<T>().template connect<&Scene::template OnComponentRemoved<T>>();
            }

            template<typename... Component>
            static void RegisterComponentCallbacks(entt::registry& p_Registry)
            {
                KTN_PROFILE_FUNCTION();

                (RegisterComponent<Component>(p_Registry), ...);
            }

        private:
            entt::registry m_Registry;

            bool m_HaveCamera                     = false;
            bool m_IsPaused                       = false;
            int m_StepFrames                      = 0;
            Unique<SystemManager> m_SystemManager = nullptr;

            std::unordered_map<UUID, entt::entity> m_EntityMap;
            std::vector<entt::entity> m_EntityList;

            Unique<SceneGraph> m_SceneGraph       = nullptr;

            SceneConfig m_Config                  = {};
            RenderList m_RenderList               = {};
            std::unordered_map<uint32_t, CustomRenderList> m_CustomRenderLists;

            friend class Entity;
    };


} // namespace KTN