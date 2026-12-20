#pragma once
#include "System.h"
#include "Koten/Scene/Entity.h"
#include "Koten/Math/BoundingBox.h"
#include "Koten/Math/BoundingSphere.h"

// lib
#include <glm/glm.hpp>




namespace KTN
{
    class RenderList;

    using WorldBody2DShape = std::variant<Math::BoundingBox, Math::BoundingSphere>;

    inline constexpr uint64_t INVALID_B2_ID = UINT64_MAX;

    struct WorldBody2D
    {
        uint64_t ID = INVALID_B2_ID;

        enum class Type : uint8_t
        {
            Static = 0,
            Rigidbody
        };

        AssetHandle Material = 0;
        Type BodyType        = Type::Static;
        float Mass           = 1.0f;
        bool IsTrigger       = false;
        bool Enabled         = true;

        struct
        {
            float LinearDamping  = 0.0f;
            float AngularDamping = 0.1f;
            float GravityScale   = 1.0f;
            bool FixedRotation   = false;
            bool Sleeping        = false;
            bool CanSleep        = true;
        } Rigidbody;

        WorldBody2DShape Shape = Math::BoundingBox{};
        B2BodyID Body          = {};
    };

    class KTN_API B2Physics : public System
    {
        public:
            struct ShapeUserData
            {
                uint64_t ID      = INVALID_B2_ID;
                bool IsTrigger   = false;
                bool IsWorldBody = false;
            };

            struct EventData
            {
                uint64_t IdA    = 0;
                bool WorldBodyA = false;
                uint64_t IdB    = 0;
                bool WorldBodyB = false;

                bool operator==(const EventData& p_Other) const
                {
                    return IdA == p_Other.IdA               &&
                           IdB == p_Other.IdB               &&
                           WorldBodyA == p_Other.WorldBodyA &&
                           WorldBodyB == p_Other.WorldBodyB;
                }

                size_t hash() const
                {
                    std::size_t h1 = std::hash<int>{}(WorldBodyA);
                    std::size_t h2 = std::hash<int>{}(WorldBodyB);
                    return IdA ^ (IdB << 1) ^ (h1 << 2) ^ (h2 << 3);
                }
            };

            struct EventDataHash
            {
                std::size_t operator()(const EventData& p_Data) const noexcept
                {
                    return p_Data.hash();
                }
            };

        public:
            B2Physics();
            ~B2Physics() override;

            bool DestroyBody(const B2BodyID& p_Body);
            bool DestroyWorldBody(uint64_t p_ID);

            bool OnStart(Scene* p_Scene) override;
            bool OnStop(Scene* p_Scene) override;
            void OnCreateEntity(Entity p_Entity);
            uint64_t CreateWorldBody(const Math::Transform& p_Transform, const WorldBody2D& p_Body);
            bool GetWorldBodyTransform(uint64_t p_ID, glm::mat4& p_Transform) const;
            bool GetWorldBodyShapeSize(uint64_t p_ID, glm::vec2& p_Size) const;
            bool GetWorldBodyPosition(uint64_t p_ID, glm::vec2& p_Position) const;
            bool SetWorldBodyPosition(uint64_t p_ID, const glm::vec2& p_Position);
            bool GetWorldBodyRotation(uint64_t p_ID, float& p_Rotation) const;
            bool SetWorldBodyRotation(uint64_t p_ID, float p_Rotation);
            bool GetWorldBodyLinearVelocity(uint64_t p_ID, glm::vec2& p_Velocity) const;
            bool SetWorldBodyLinearVelocity(uint64_t p_ID, const glm::vec2& p_Velocity);
            bool SetWorldBodyBoxSize(uint64_t p_ID, const glm::vec2& p_Size);
            bool SetWorldBodyCircleRadius(uint64_t p_ID, float p_Radius);
            void SyncRenderList(RenderList& p_RenderList) const;

            bool OnInit() override;
            void OnUpdate(Scene* p_Scene) override;
            
            const glm::vec2& GetRealGravity() const { return m_Gravity; }
            glm::vec2 GetGravity(Entity p_Entity) const;

            void SetGravity(const glm::vec2& p_Gravity);

            void SyncTransforms(Scene* p_Scene);
            
            void SetTransform(Entity p_Entity, const glm::vec3& p_Pos, float p_Rot = 0.0f);
            void SetTransform(B2BodyID p_Body, const glm::vec3& p_Pos, float p_Rot = 0.0f);

            void MoveAndCollide(Entity p_Entity);
            void MoveAndSlide(Entity p_Entity);

            bool IsRunning() const { return m_IsRunning; }

            void AddPhysicEntity(Entity p_Entity) { m_PhysicEntities.push_back(p_Entity); }
            void RemovePhysicEntity(Entity p_Entity) { m_PhysicEntities.erase(std::remove(m_PhysicEntities.begin(), m_PhysicEntities.end(), p_Entity), m_PhysicEntities.end()); }

        private:
            void SensorEvents(Scene* p_Scene);
            void ContactEvents(Scene* p_Scene);
            void OverlapContactEvents(Scene* p_Scene);
            void CreateShape(Scene* p_Scene, Entity p_Entt, PhysicsBody2D* p_PhyBody, BodyShape2DComponent& p_Shape, const glm::vec3& p_Scale);
            void CreatePhysicsBody(Scene* p_Scene, Entity p_Entt, TransformComponent& p_Transform, PhysicsBody2D* p_Body);

            void CreateWorldShape(const WorldBody2D& p_Body, const WorldBody2DShape& p_Shape, const glm::vec3& p_Scale);
            void CreateWorldBodyImpl(const Math::Transform& p_Transform, WorldBody2D& p_Body);

        private:
            bool m_IsRunning = false;
            glm::vec2 m_Gravity = { 0.0f, -9.81f };

            B2WorldID m_World = {};
            int32_t m_VelocityIterations = 6;
            int32_t m_PositionIterations = 2;

            std::vector<ShapeUserData*> m_ToDelete;
            std::unordered_set<EventData, EventDataHash> m_ActiveSensorEvents;
            std::unordered_set<EventData, EventDataHash> m_ActiveContactEvents;

            std::unordered_set<EventData, EventDataHash> m_FrameContactEvents;
            std::unordered_set<EventData, EventDataHash> m_ActiveFrameContactEvents;

            std::vector<Entity> m_PhysicEntities;
            std::unordered_map<uint64_t, WorldBody2D> m_WorldBodies;
    };

} // namespace KTN