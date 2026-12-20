#include "ktnpch.h"
#include "B2Physics.h"
#include "Koten/Scene/Scene.h"
#include "Koten/Script/ScriptEngine.h"
#include "Koten/Asset/AssetManager.h"
#include "Koten/Graphics/RenderList.h"
#include "Koten/Core/Execute.h"

// lib
#include <box2d/box2d.h>



namespace KTN
{
    namespace
    {
        enum Category : uint8_t
        {
            CategoryStatic    = BIT(0),
            CategoryCharacter = BIT(1),
            CategoryDynamic   = BIT(2),
            CategoryTrigger   = BIT(3)
        };

        static b2WorldId GetWorldID(const B2WorldID& p_World)
        {
            KTN_PROFILE_FUNCTION();
            b2WorldId worldId = {};
            worldId.index1 = p_World.Index;
            worldId.generation = p_World.Generation;
            return worldId;
        }

        static b2BodyId GetBodyID(const B2BodyID& p_Body)
        {
            KTN_PROFILE_FUNCTION();
            b2BodyId bodyId = {};
            bodyId.index1 = p_Body.Index;
            bodyId.world0 = p_Body.World;
            bodyId.generation = p_Body.Generation;
            return bodyId;
        }

        static B2Physics::ShapeUserData* GetShapeUserData(b2ShapeId p_ShapeId)
        {
            KTN_PROFILE_FUNCTION();

            if (!b2Shape_IsValid(p_ShapeId)) return nullptr;
            void* userData = b2Shape_GetUserData(p_ShapeId);
            return userData ? static_cast<B2Physics::ShapeUserData*>(userData) : nullptr;
        }

        static uint64_t GetFilterCategory(PhysicsBody2D* p_Body)
        {
            KTN_PROFILE_FUNCTION();
            if (p_Body->IsTrigger)                          return CategoryTrigger;
            if (p_Body->GetType() == Body2DType::Static)    return CategoryStatic;
            if (p_Body->GetType() == Body2DType::Character) return CategoryCharacter;
            if (p_Body->GetType() == Body2DType::Rigidbody) return CategoryDynamic;
            return B2_DEFAULT_CATEGORY_BITS;
        }

        struct Hit
        {
            b2ShapeId Shape;
            b2Manifold Manifold;
        };

        struct Context
        {
            Entity CharacterEntity;
            std::vector<Hit> Collisions;
            b2Transform CharacterTransform = {};
            b2ShapeId CharacterShape = {};
            b2BodyId CharacterBody = {};
            glm::vec2 UpDirection = { 0.0f, 1.0f };
            float FloorMaxAngle = glm::radians(45.0f);
            float FloorMinCos = 0.0f;
            bool IsMoveAndSlide = false;
            bool SlideOnCeiling = true;
            float WallMinSlideAngle = glm::radians(15.0f);

            Context(Entity p_Entity, bool p_IsSlide)
                : CharacterEntity(p_Entity), IsMoveAndSlide(p_IsSlide)
            {
                if (p_Entity.HasComponent<CharacterBody2DComponent>())
                {
                    auto& character = p_Entity.GetComponent<CharacterBody2DComponent>();
                    UpDirection = character.UpDirection;
                    FloorMaxAngle = character.FloorMaxAngle;
                    SlideOnCeiling = character.SlideOnCeiling;
                    WallMinSlideAngle = character.WallMinSlideAngle;
                    FloorMinCos = cosf(FloorMaxAngle);
                }
            }
        };

        static bool OverlapCallback(b2ShapeId p_ShapeId, void* p_Context)
        {
            KTN_PROFILE_FUNCTION();

            auto* ctx = static_cast<Context*>(p_Context);
            auto* userData = GetShapeUserData(p_ShapeId);
            if (userData && userData->IsTrigger)
                return true;

            if (ctx->CharacterShape.index1 == p_ShapeId.index1)
                return true;

            auto cShapeType = b2Shape_GetType(ctx->CharacterShape);
            auto shapeType = b2Shape_GetType(p_ShapeId);

            auto body = b2Shape_GetBody(p_ShapeId);
            if (body.index1 == ctx->CharacterBody.index1)
                return true;

            auto trB = b2Body_GetTransform(body);

            b2Manifold manifold = {};
            if (cShapeType == b2_polygonShape && shapeType == b2_polygonShape)
            {
                auto sA = b2Shape_GetPolygon(ctx->CharacterShape);
                auto sB = b2Shape_GetPolygon(p_ShapeId);
                manifold = b2CollidePolygons(&sA, ctx->CharacterTransform, &sB, trB);
            }
            else if (cShapeType == b2_circleShape && shapeType == b2_circleShape)
            {
                auto sA = b2Shape_GetCircle(ctx->CharacterShape);
                auto sB = b2Shape_GetCircle(p_ShapeId);
                manifold = b2CollideCircles(&sA, ctx->CharacterTransform, &sB, trB);
            }
            else if (cShapeType == b2_polygonShape && shapeType == b2_circleShape)
            {
                auto polygon = b2Shape_GetPolygon(ctx->CharacterShape);
                auto circle = b2Shape_GetCircle(p_ShapeId);
                manifold = b2CollidePolygonAndCircle(&polygon, ctx->CharacterTransform, &circle, trB);
            }
            else if (cShapeType == b2_circleShape && shapeType == b2_polygonShape)
            {
                auto polygon = b2Shape_GetPolygon(p_ShapeId);
                auto circle = b2Shape_GetCircle(ctx->CharacterShape);
                manifold = b2CollidePolygonAndCircle(&polygon, trB, &circle, ctx->CharacterTransform);
                manifold.normal = -manifold.normal;
            }

            if (manifold.pointCount > 0)
            {
                ctx->Collisions.push_back({ p_ShapeId, manifold });
            }

            return true;
        }

        static void QueryCharacterCollisions(Context& p_Context, b2WorldId p_World, b2BodyId p_Body)
        {
            p_Context.Collisions.clear();
            p_Context.CharacterTransform = b2Body_GetTransform(p_Body);

            b2QueryFilter filter{};
            filter.categoryBits          = CategoryCharacter;
            filter.maskBits              = CategoryStatic | CategoryCharacter;

            const b2AABB aabb            = b2Body_ComputeAABB(p_Body);
            b2World_OverlapAABB(p_World, aabb, filter, OverlapCallback, &p_Context);
            std::sort(p_Context.Collisions.begin(), p_Context.Collisions.end(), [](const Hit& p_Left, const Hit& p_Right)
            {
                return p_Left.Shape.index1 < p_Right.Shape.index1;
            });
        }

        static void ResolveCharacterPenetration(Context& p_Context, b2WorldId p_World, b2BodyId p_Body)
        {
            constexpr int maxIterations = 6;

            for (int iteration = 0; iteration < maxIterations; ++iteration)
            {
                QueryCharacterCollisions(p_Context, p_World, p_Body);
                if (p_Context.Collisions.empty())
                    break;

                const b2Vec2 position = b2Body_GetPosition(p_Body);
                const b2Rot rotation  = b2Body_GetRotation(p_Body);

                std::vector<b2CollisionPlane> planes;
                planes.reserve(p_Context.Collisions.size());

                for (const auto& collision : p_Context.Collisions)
                {
                    float separation    = FLT_MAX;
                    for (int pointIndex = 0; pointIndex < collision.Manifold.pointCount; ++pointIndex)
                        separation      = std::min(separation, collision.Manifold.points[pointIndex].separation);

                    if (separation == FLT_MAX)
                        continue;

                    const b2Vec2 normal = -collision.Manifold.normal;
                    b2Plane plane       = { normal, -separation };
                    planes.push_back({ plane, FLT_MAX, 0.0f, true });
                }

                if (planes.empty())
                    break;

                const b2PlaneSolverResult result = b2SolvePlanes(position, planes.data(), (int)planes.size());
                const b2Vec2 correction          = result.position - position;
                if (b2LengthSquared(correction) <= 0.000001f)
                    break;

                b2Body_SetTransform(p_Body, result.position, rotation);
            }

            QueryCharacterCollisions(p_Context, p_World, p_Body);
        }

        static std::pair<UUID, UUID> MakePair(const UUID& p_A, const UUID& p_B)
        {
            return p_A < p_B ? std::make_pair(p_A, p_B) : std::make_pair(p_B, p_A);
        }

        static B2BodyID GetPhysicsBody2D(Entity p_Entity)
        {
            KTN_PROFILE_FUNCTION_LOW();

            if (p_Entity.HasComponent<Rigidbody2DComponent>())
                return p_Entity.GetComponent<Rigidbody2DComponent>().Body;
            else if (p_Entity.HasComponent<CharacterBody2DComponent>())
                return p_Entity.GetComponent<CharacterBody2DComponent>().Body;
            else if (p_Entity.HasComponent<StaticBody2DComponent>())
                return p_Entity.GetComponent<StaticBody2DComponent>().Body;

            return {};
        }


    } // namespace

    B2Physics::B2Physics()
    {
        KTN_PROFILE_FUNCTION();

    }

    B2Physics::~B2Physics()
    {
        KTN_PROFILE_FUNCTION();

        for (auto* userData : m_ToDelete)
        {
            delete userData;
        }
        m_ToDelete.clear();

        b2WorldId world = { .index1 = m_World.Index, .generation = m_World.Generation };
        b2DestroyWorld(world);
        m_PhysicEntities.clear();
    }

    bool B2Physics::DestroyBody(const B2BodyID& p_Body)
    {
        KTN_PROFILE_FUNCTION();

        b2BodyId body = {
            .index1 = p_Body.Index,
            .world0 = p_Body.World,
            .generation = p_Body.Generation
        };

        b2DestroyBody(body);

        return true;
    }

    bool B2Physics::OnStart(Scene* p_Scene)
    {
        KTN_PROFILE_FUNCTION();

        auto& registry = p_Scene->GetRegistry();

        for (auto& entity : m_PhysicEntities)
        {
            if (!entity.IsActive()) continue;
            if (!entity.HasComponent<TransformComponent>()) continue;

            auto& transform = entity.GetComponent<TransformComponent>();
            if (entity.HasComponent<CharacterBody2DComponent>())
            {
                auto& body = entity.GetComponent<CharacterBody2DComponent>();
                body.Body = {};
                CreatePhysicsBody(p_Scene, entity, transform, &body);
            }
            else if (entity.HasComponent<Rigidbody2DComponent>())
            {
                auto& body = entity.GetComponent<Rigidbody2DComponent>();
                body.Body = {};
                CreatePhysicsBody(p_Scene, entity, transform, &body);
            }
            else if (entity.HasComponent<StaticBody2DComponent>())
            {
                auto& body = entity.GetComponent<StaticBody2DComponent>();
                body.Body = {};
                CreatePhysicsBody(p_Scene, entity, transform, &body);
            }
        }

        m_IsRunning = true;
        return true;
    }

    bool B2Physics::OnStop(Scene* p_Scene)
    {
        KTN_PROFILE_FUNCTION();

        auto sceneHandle = p_Scene->Handle;
        for (ShapeUserData* userData : m_ToDelete)
        {
            if (userData)
                delete userData;
        }
        m_ToDelete.clear();
        m_ActiveSensorEvents.clear();
        m_ActiveContactEvents.clear();
        m_FrameContactEvents.clear();
        m_ActiveFrameContactEvents.clear();

        auto& registry = p_Scene->GetRegistry();
        registry.view<TransformComponent, PhysicsBody2D>().each(
        [&](auto p_Entt, TransformComponent& p_Transform, PhysicsBody2D& p_Body)
        {
            if (p_Body.Body != B2BodyID{})
            {
                DestroyBody(p_Body.Body);
                p_Body.Body = {};
            }
        });

        for (auto& [id, worldBody] : m_WorldBodies)
        {
            if (worldBody.Body != B2BodyID{})
            {
                DestroyBody(worldBody.Body);
                worldBody.Body = {};
            }
        }
        m_WorldBodies.clear();

        m_IsRunning = false;
        return true;
    }

    void B2Physics::OnCreateEntity(Entity p_Entity)
    {
        KTN_PROFILE_FUNCTION();

        if (!p_Entity.IsActive()) return;
        if (!p_Entity.HasComponent<TransformComponent>()) return;

        auto& transform = p_Entity.GetComponent<TransformComponent>();

        if (p_Entity.HasComponent<CharacterBody2DComponent>())
        {
            auto& body = p_Entity.GetComponent<CharacterBody2DComponent>();
            body.Body  = {};
            CreatePhysicsBody(p_Entity.GetScene(), p_Entity, transform, &body);
        }
        else if (p_Entity.HasComponent<Rigidbody2DComponent>())
        {
            auto& body = p_Entity.GetComponent<Rigidbody2DComponent>();
            body.Body  = {};
            CreatePhysicsBody(p_Entity.GetScene(), p_Entity, transform, &body);
        }
        else if (p_Entity.HasComponent<StaticBody2DComponent>())
        {
            auto& body = p_Entity.GetComponent<StaticBody2DComponent>();
            body.Body  = {};
            CreatePhysicsBody(p_Entity.GetScene(), p_Entity, transform, &body);
        }
    }

    uint64_t B2Physics::CreateWorldBody(const Math::Transform& p_Transform, const WorldBody2D& p_Body)
    {
        KTN_PROFILE_FUNCTION();

        if (!m_IsRunning)
        {
            KTN_CORE_ERROR("Cannot create a world body while B2Physics is not running.");
            return INVALID_B2_ID;
        }

        uint64_t id = UUID();
        auto& body  = m_WorldBodies[id];
        body        = p_Body;
        body.ID     = id;
        CreateWorldBodyImpl(p_Transform, body);

        return id;
    }

    bool B2Physics::DestroyWorldBody(uint64_t p_ID)
    {
        auto it = m_WorldBodies.find(p_ID);
        if (it == m_WorldBodies.end() || it->second.Body == B2BodyID{})
            return false;

        DestroyBody(it->second.Body);
        m_WorldBodies.erase(it);
        return true;
    }

    bool B2Physics::GetWorldBodyTransform(uint64_t p_ID, glm::mat4& p_Transform) const
    {
        auto it = m_WorldBodies.find(p_ID);
        if (it == m_WorldBodies.end() || it->second.Body == B2BodyID{})
            return false;

        const b2BodyId body   = GetBodyID(it->second.Body);
        const b2Vec2 position = b2Body_GetPosition(body);
        const float rotation  = b2Rot_GetAngle(b2Body_GetRotation(body));
        Math::Transform transform({ position.x, position.y, 0.0f }, { 1.0f, 1.0f, 1.0f }, { 0.0f, 0.0f, rotation });
        p_Transform           = transform.GetLocalMatrix();
        return true;
    }

    bool B2Physics::GetWorldBodyShapeSize(uint64_t p_ID, glm::vec2& p_Size) const
    {
        auto it = m_WorldBodies.find(p_ID);
        if (it == m_WorldBodies.end())
            return false;

        if (const auto* box = std::get_if<Math::BoundingBox>(&it->second.Shape))
        {
            const glm::vec3 size = box->GetSize();
            p_Size               = { size.x, size.y };
        }
        else if (const auto* circle = std::get_if<Math::BoundingSphere>(&it->second.Shape))
        {
            p_Size               = glm::vec2(circle->GetRadius() * 2.0f);
        }
        return true;
    }

    bool B2Physics::GetWorldBodyPosition(uint64_t p_ID, glm::vec2& p_Position) const
    {
        auto it = m_WorldBodies.find(p_ID);
        if (it == m_WorldBodies.end() || it->second.Body == B2BodyID{})
            return false;

        const b2Vec2 position = b2Body_GetPosition(GetBodyID(it->second.Body));
        p_Position            = { position.x, position.y };
        return true;
    }

    bool B2Physics::SetWorldBodyPosition(uint64_t p_ID, const glm::vec2& p_Position)
    {
        auto it             = m_WorldBodies.find(p_ID);
        if (it == m_WorldBodies.end() || it->second.Body == B2BodyID{})
            return false;

        const b2BodyId body = GetBodyID(it->second.Body);
        b2Body_SetTransform(body, { p_Position.x, p_Position.y }, b2Body_GetRotation(body));
        return true;
    }

    bool B2Physics::GetWorldBodyRotation(uint64_t p_ID, float& p_Rotation) const
    {
        auto it    = m_WorldBodies.find(p_ID);
        if (it == m_WorldBodies.end() || it->second.Body == B2BodyID{})
            return false;

        p_Rotation = b2Rot_GetAngle(b2Body_GetRotation(GetBodyID(it->second.Body)));
        return true;
    }

    bool B2Physics::SetWorldBodyRotation(uint64_t p_ID, float p_Rotation)
    {
        auto it = m_WorldBodies.find(p_ID);
        if (it == m_WorldBodies.end() || it->second.Body == B2BodyID{} || !std::isfinite(p_Rotation))
            return false;

        const b2BodyId body   = GetBodyID(it->second.Body);
        const b2Vec2 position = b2Body_GetPosition(body);
        b2Body_SetTransform(body, position, b2MakeRot(p_Rotation));
        return true;
    }

    bool B2Physics::GetWorldBodyLinearVelocity(uint64_t p_ID, glm::vec2& p_Velocity) const
    {
        auto it = m_WorldBodies.find(p_ID);
        if (it == m_WorldBodies.end() || it->second.Body == B2BodyID{})
            return false;

        const b2Vec2 velocity = b2Body_GetLinearVelocity(GetBodyID(it->second.Body));
        p_Velocity            = { velocity.x, velocity.y };
        return true;
    }

    bool B2Physics::SetWorldBodyLinearVelocity(uint64_t p_ID, const glm::vec2& p_Velocity)
    {
        auto it = m_WorldBodies.find(p_ID);
        if (it == m_WorldBodies.end() || it->second.Body == B2BodyID{} || it->second.BodyType == WorldBody2D::Type::Static)
            return false;

        b2Body_SetLinearVelocity(GetBodyID(it->second.Body), { p_Velocity.x, p_Velocity.y });
        return true;
    }

    bool B2Physics::SetWorldBodyBoxSize(uint64_t p_ID, const glm::vec2& p_Size)
    {
        auto it = m_WorldBodies.find(p_ID);
        if (it == m_WorldBodies.end() || it->second.Body == B2BodyID{} || p_Size.x <= 0.0f || p_Size.y <= 0.0f ||
            !std::isfinite(p_Size.x) || !std::isfinite(p_Size.y))
            return false;

        auto* box = std::get_if<Math::BoundingBox>(&it->second.Shape);
        if (!box)
            return false;

        const glm::vec3 center = box->GetCenter();
        const b2BodyId body    = GetBodyID(it->second.Body);
        b2ShapeId shape        = {};
        if (b2Body_GetShapeCount(body) < 1 || b2Body_GetShapes(body, &shape, 1) != 1 || b2Shape_GetType(shape) != b2_polygonShape)
            return false;

        const glm::vec3 halfSize = glm::vec3(p_Size, 0.0f) * 0.5f;
        const b2Polygon polygon  = b2MakeOffsetBox(halfSize.x, halfSize.y, { center.x, center.y }, b2MakeRot(0.0f));
        b2Shape_SetPolygon(shape, &polygon);

        *box                     = Math::BoundingBox(center - halfSize, center + halfSize);
        return true;
    }

    bool B2Physics::SetWorldBodyCircleRadius(uint64_t p_ID, float p_Radius)
    {
        auto it                = m_WorldBodies.find(p_ID);
        if (it == m_WorldBodies.end() || it->second.Body == B2BodyID{} || !std::isfinite(p_Radius) || p_Radius <= 0.0f)
            return false;

        auto* circle           = std::get_if<Math::BoundingSphere>(&it->second.Shape);
        if (!circle)
            return false;

        const glm::vec3 center = circle->GetCenter();
        const b2BodyId body    = GetBodyID(it->second.Body);
        b2ShapeId shape        = {};
        if (b2Body_GetShapeCount(body) < 1 || b2Body_GetShapes(body, &shape, 1) != 1 || b2Shape_GetType(shape) != b2_circleShape)
            return false;

        const b2Circle updatedCircle = { { center.x, center.y }, p_Radius };
        b2Shape_SetCircle(shape, &updatedCircle);
        *circle = Math::BoundingSphere(center, p_Radius);
        return true;
    }

    void B2Physics::SyncRenderList(RenderList& p_RenderList) const
    {
        struct BodyRenderState
        {
            size_t CommandIndex;
            glm::mat4 Transform;
            glm::vec2 ShapeSize;
        };

        const auto& indices = p_RenderList.GetWorldBodyCommandIndices();
        std::vector<BodyRenderState> states;
        states.reserve(indices.size());

        auto& commands = p_RenderList.GetCommandsForPhysicsSync();

        for (const size_t index : indices)
        {
            if (index >= commands.size())
                continue;

            const RenderCommand& command = commands[index];
            BodyRenderState state = { index };
            if (GetWorldBodyTransform(command.WorldBodyID, state.Transform) && GetWorldBodyShapeSize(command.WorldBodyID, state.ShapeSize))
                states.push_back(state);
        }

        Execute::ForEach(0, states.size(), [&](size_t p_Begin, size_t p_End)
        {
            for (size_t i = p_Begin; i < p_End; ++i)
            {
                const auto& state = states[i];
                auto& command     = commands[state.CommandIndex];

                if (command.BodyInitialShapeSize.x <= 0.0f || command.BodyInitialShapeSize.y <= 0.0f)
                    continue;

                glm::vec2 ratio   = state.ShapeSize / command.BodyInitialShapeSize;
                command.Transform = state.Transform * command.BodyLocalTransform * glm::scale(glm::mat4(1.0f), glm::vec3(ratio, 1.0f));
                command.Bounds    = std::monostate{};
            }
        }, 128);
    }

    bool B2Physics::OnInit()
    {
        KTN_PROFILE_FUNCTION();

        b2WorldDef worldDef = b2DefaultWorldDef();
        worldDef.gravity    = { m_Gravity.x, m_Gravity.y };
        worldDef.userData   = this;

        b2WorldId world     = b2CreateWorld(&worldDef);
        m_World.Index       = world.index1;
        m_World.Generation  = world.generation;
        return true;
    }

    void B2Physics::OnUpdate(Scene* p_Scene)
    {
        KTN_PROFILE_FUNCTION();

        if (m_Paused || p_Scene->IsPaused() || !m_IsRunning) return;

        auto ts = Time::GetDeltaTime();
        b2World_Step(GetWorldID(m_World), (float)ts, 4);

        SyncTransforms(p_Scene);

        SensorEvents(p_Scene);

        ContactEvents(p_Scene);
    }

    glm::vec2 B2Physics::GetGravity(Entity p_Entity) const
    {
        auto gravity = m_Gravity;
        auto rigid = p_Entity.TryGetComponent<Rigidbody2DComponent>();
        if (rigid)
        {
            gravity *= rigid->GravityScale;
        }

        return gravity;
    }

    void B2Physics::SetGravity(const glm::vec2& p_Gravity)
    {
        KTN_PROFILE_FUNCTION();

        if (m_Gravity == p_Gravity) return;

        b2WorldId world = { .index1 = m_World.Index, .generation = m_World.Generation };
        b2World_SetGravity(world, { p_Gravity.x, p_Gravity.y });
        m_Gravity = p_Gravity;
    }

    void B2Physics::SyncTransforms(Scene* p_Scene)
    {
        KTN_PROFILE_FUNCTION();

        if (m_Paused) return;

        // TODO: Do not duplicate the code.

        auto& registry = p_Scene->GetRegistry();
        registry.view<TransformComponent, CharacterBody2DComponent>().each(
        [&](auto p_Entt, TransformComponent& p_Transform, CharacterBody2DComponent& p_Body)
        {
            if (p_Body.Body == B2BodyID{}) return;

            Entity entt   = { p_Entt, p_Scene };
            b2BodyId body = {
                .index1     = p_Body.Body.Index,
                .world0     = p_Body.Body.World,
                .generation = p_Body.Body.Generation
            };

            auto pos = b2Body_GetPosition(body);
            p_Transform.SetLocalTranslation({ pos.x, pos.y, p_Transform.GetLocalTranslation().z });
            p_Transform.SetLocalRotation({ p_Transform.GetLocalRotation().x, p_Transform.GetLocalRotation().y, b2Rot_GetAngle(b2Body_GetRotation(body)) });
            p_Transform.SetWorldMatrix(glm::mat4(1.0f));
        });

        registry.view<TransformComponent, Rigidbody2DComponent>().each(
        [&](auto p_Entt, TransformComponent& p_Transform, Rigidbody2DComponent& p_Body)
        {
            if (p_Body.Body == B2BodyID{}) return;

            Entity entt   = { p_Entt, p_Scene };
            b2BodyId body = {
                .index1     = p_Body.Body.Index,
                .world0     = p_Body.Body.World,
                .generation = p_Body.Body.Generation
            };

            auto pos = b2Body_GetPosition(body);
            p_Transform.SetLocalTranslation({ pos.x, pos.y, p_Transform.GetLocalTranslation().z });
            p_Transform.SetLocalRotation({ p_Transform.GetLocalRotation().x, p_Transform.GetLocalRotation().y, b2Rot_GetAngle(b2Body_GetRotation(body)) });
            p_Transform.SetWorldMatrix(glm::mat4(1.0f));
        });
    }

    void B2Physics::SetTransform(Entity p_Entity, const glm::vec3& p_Pos, float p_Rot)
    {
        KTN_PROFILE_FUNCTION();

        auto body = GetPhysicsBody2D(p_Entity);

        return SetTransform(body, p_Pos, p_Rot);
    }

    void B2Physics::SetTransform(B2BodyID p_Body, const glm::vec3& p_Pos, float p_Rot)
    {
        KTN_PROFILE_FUNCTION();

        if (p_Body == B2BodyID{}) return;

        b2BodyId bodyId = {
            .index1     = p_Body.Index,
            .world0     = p_Body.World,
            .generation = p_Body.Generation
        };
        b2Body_SetTransform(bodyId, { p_Pos.x, p_Pos.y }, b2MakeRot(p_Rot));
    }

    void B2Physics::MoveAndSlide(Entity p_Entity)
    {
        KTN_PROFILE_FUNCTION();

        if (!p_Entity.HasComponent<CharacterBody2DComponent>())
            return;

        auto& character = p_Entity.GetComponent<CharacterBody2DComponent>();
        if (character.Body == B2BodyID{})
            return;

        auto it = std::erase_if(m_FrameContactEvents, [&](const EventData& data) -> bool
        {
            auto id = p_Entity.GetUUID();
            return id == data.IdA || id == data.IdB;
        });

        b2BodyId body = {
            character.Body.Index,
            character.Body.World,
            character.Body.Generation
        };


        b2Vec2 velocity = b2Body_GetLinearVelocity(body);

        b2ShapeId shape;
        b2Body_GetShapes(body, &shape, 1);

        Context context(p_Entity, true);
        context.CharacterShape = shape;
        context.CharacterBody  = body;
        ResolveCharacterPenetration(context, GetWorldID(m_World), body);

        character.OnFloor = character.OnWall = character.OnCeiling = false;
        std::vector<b2Vec2> collisionNormals;
        collisionNormals.reserve(context.Collisions.size());

        for (auto& collision : context.Collisions)
        {
            auto& manifold = collision.Manifold;
            collisionNormals.push_back(manifold.normal);

            float dotUp    = b2Dot(-manifold.normal, { character.UpDirection.x, character.UpDirection.y });
            if      (dotUp >  context.FloorMinCos) character.OnFloor   = true;
            else if (dotUp < -context.FloorMinCos) character.OnCeiling = true;
            else                                   character.OnWall    = true;

            auto* userdata = GetShapeUserData(collision.Shape);
            if (!userdata)
                continue;

            uint64_t id = userdata->ID;
            if (id == INVALID_B2_ID)
                continue;

            auto& registry = p_Entity.GetScene()->GetRegistry();
            if ((!userdata->IsWorldBody && !registry.valid((entt::entity)(uint32_t)id))
             || ( userdata->IsWorldBody && !m_WorldBodies.contains(id)))
                continue;

            EventData data = { p_Entity.GetUUID() , false, id, userdata->IsWorldBody };
            if (!m_FrameContactEvents.contains(data))
                m_FrameContactEvents.insert(std::move(data));
        }

        std::sort(collisionNormals.begin(), collisionNormals.end(), [](const b2Vec2& p_Left, const b2Vec2& p_Right)
        {
            return p_Left.x == p_Right.x ? p_Left.y < p_Right.y : p_Left.x < p_Right.x;
        });

        for (int iteration = 0; iteration < 4; ++iteration)
        {
            for (const b2Vec2 normal : collisionNormals)
            {
                const float intoSurface = b2Dot(velocity, normal);
                if (intoSurface > 0.0f)
                    velocity -= intoSurface * normal;
            }
        }
        b2Body_SetLinearVelocity(body, velocity);

        OverlapContactEvents(p_Entity.GetScene());
    }

    void B2Physics::MoveAndCollide(Entity p_Entity)
    {
        KTN_PROFILE_FUNCTION();

        if (!p_Entity.HasComponent<CharacterBody2DComponent>())
            return;

        auto& character = p_Entity.GetComponent<CharacterBody2DComponent>();
        if (character.Body == B2BodyID{})
            return;

        auto it = std::erase_if(m_FrameContactEvents, [&](const EventData& data) -> bool
        {
            auto id = p_Entity.GetUUID();
            return id == data.IdA || id == data.IdB;
        });

        b2BodyId body = {
            character.Body.Index,
            character.Body.World,
            character.Body.Generation
        };


        b2Vec2 velocity = b2Body_GetLinearVelocity(body);

        b2ShapeId shape;
        b2Body_GetShapes(body, &shape, 1);

        Context context(p_Entity, false);
        context.CharacterShape = shape;
        context.CharacterBody  = body;
        ResolveCharacterPenetration(context, GetWorldID(m_World), body);

        character.OnFloor = character.OnWall = character.OnCeiling = false;
        bool shouldStop   = false;

        for (auto& collision : context.Collisions)
        {
            auto& manifold = collision.Manifold;

            float dotUp    = b2Dot(-manifold.normal, { character.UpDirection.x, character.UpDirection.y });
            if      (dotUp >  context.FloorMinCos) character.OnFloor   = true;
            else if (dotUp < -context.FloorMinCos) character.OnCeiling = true;
            else                                   character.OnWall    = true;

            if (b2Dot(velocity, -manifold.normal) < 0.0f)
                shouldStop = true;

            auto* userdata = GetShapeUserData(collision.Shape);
            if (!userdata)
                continue;

            uint64_t id = userdata->ID;
            if (id == INVALID_B2_ID)
                continue;

            auto& registry = p_Entity.GetScene()->GetRegistry();
            if ((!userdata->IsWorldBody && !registry.valid((entt::entity)(uint32_t)id))
                || (userdata->IsWorldBody && !m_WorldBodies.contains(id)))
                continue;

            EventData data = { p_Entity.GetUUID() , false, id, userdata->IsWorldBody };
            if (!m_FrameContactEvents.contains(data))
                m_FrameContactEvents.insert(std::move(data));
        }

        if (shouldStop)
            b2Body_SetLinearVelocity(body, b2Vec2_zero);

        OverlapContactEvents(p_Entity.GetScene());
    }

    void B2Physics::SensorEvents(Scene* p_Scene)
    {
        KTN_PROFILE_FUNCTION();

        b2WorldId world  = GetWorldID(m_World);

        auto sceneHandle = p_Scene->Handle;
        auto& registry   = p_Scene->GetRegistry();

        b2SensorEvents sensorEvents = b2World_GetSensorEvents(world);
        for (int i = 0; i < sensorEvents.beginCount; ++i)
        {
            b2SensorBeginTouchEvent* beginEvent = sensorEvents.beginEvents + i;

            auto* sensorData = GetShapeUserData(beginEvent->sensorShapeId);
            auto* visitorData = GetShapeUserData(beginEvent->visitorShapeId);

            if (!sensorData || !visitorData) continue;

            uint64_t sensorID  = sensorData->ID;
            uint64_t visitorID = visitorData->ID;

            if (sensorData->ID == INVALID_B2_ID || visitorData->ID == INVALID_B2_ID)
            {
                KTN_CORE_ERROR("One of the entities involved in the sensor begin event is invalid. Sensor ID: '{}', Visitor ID: '{}'", sensorID, visitorID);
                continue;
            }

            bool worldBodyA = sensorData->IsWorldBody, worldBodyB = visitorData->IsWorldBody;

            m_ActiveSensorEvents.insert({ sensorID, worldBodyA, visitorID, worldBodyB });
            if (!worldBodyA)
            {
                auto sensorInstance = ScriptEngine::GetEntityScriptInstance(sensorID);
                if (sensorInstance)
                {
                    void* params[] = { &visitorID, &worldBodyB };
                    sensorInstance->TryInvokeMethod("OnTriggerEnter", 2, params);
                }
            }

            if (!worldBodyB)
            {
                auto visitorInstance = ScriptEngine::GetEntityScriptInstance(visitorID);
                if (visitorInstance)
                {
                    void* params[] = { &sensorID, &worldBodyA };
                    visitorInstance->TryInvokeMethod("OnTriggerEnter", 2, params);
                }
            }
        }

        for (int i = 0; i < sensorEvents.endCount; ++i)
        {
            b2SensorEndTouchEvent* endEvent = sensorEvents.endEvents + i;

            auto* sensorData = GetShapeUserData(endEvent->sensorShapeId);
            auto* visitorData = GetShapeUserData(endEvent->visitorShapeId);

            if (!sensorData || !visitorData) continue;

            uint64_t sensorID  = sensorData->ID;
            uint64_t visitorID = visitorData->ID;

            if (sensorData->ID == INVALID_B2_ID || visitorData->ID == INVALID_B2_ID)
            {
                KTN_CORE_ERROR("One of the entities involved in the sensor end event is invalid. Sensor ID: '{}', Visitor ID: '{}'", sensorID, visitorID);
                continue;
            }


            bool worldBodyA = sensorData->IsWorldBody, worldBodyB = visitorData->IsWorldBody;

            m_ActiveSensorEvents.erase({ sensorID,  worldBodyA, visitorID, worldBodyB });
            m_ActiveSensorEvents.erase({ visitorID, worldBodyB, sensorID,  worldBodyA });

            if (!worldBodyA)
            {
                auto sensorInstance = ScriptEngine::GetEntityScriptInstance(sensorID);
                if (sensorInstance)
                {
                    void* params[] = { &visitorID, &worldBodyB };
                    sensorInstance->TryInvokeMethod("OnTriggerExit", 2, params);
                }
            }

            if (!worldBodyB)
            {
                auto visitorInstance = ScriptEngine::GetEntityScriptInstance(visitorID);
                if (visitorInstance)
                {
                    void* params[] = { &sensorID, &worldBodyA };
                    visitorInstance->TryInvokeParentMethod("OnTriggerExit", 2, params);
                }
            }
        }

        for (const auto& eventData : m_ActiveSensorEvents)
        {
            EventData data = eventData;

            if (!data.WorldBodyA)
            {
                auto sensorInstance = ScriptEngine::GetEntityScriptInstance(data.IdA);
                if (sensorInstance)
                {
                    void* params[] = { &data.IdB, &data.WorldBodyB };
                    sensorInstance->TryInvokeMethod("OnTriggerStay", 2, params);
                }
            }

            if (!data.WorldBodyB)
            {
                auto visitorInstance = ScriptEngine::GetEntityScriptInstance(data.IdB);
                if (visitorInstance)
                {
                    void* params[] = { &data.IdA, &data.WorldBodyA };
                    visitorInstance->TryInvokeMethod("OnTriggerStay", 2, params);
                }
            }
        }
    }

    void B2Physics::ContactEvents(Scene* p_Scene)
    {
        KTN_PROFILE_FUNCTION();

        b2WorldId world  = GetWorldID(m_World);

        auto sceneHandle = p_Scene->Handle;
        auto& registry   = p_Scene->GetRegistry();

        b2ContactEvents contactEvents = b2World_GetContactEvents(world);
        for (int i = 0; i < contactEvents.beginCount; ++i)
        {
            b2ContactBeginTouchEvent* beginEvent = contactEvents.beginEvents + i;

            auto* userDataA = GetShapeUserData(beginEvent->shapeIdA);
            auto* userDataB = GetShapeUserData(beginEvent->shapeIdB);

            if (!userDataA || !userDataB) continue;

            uint64_t aID = userDataA->ID;
            uint64_t bID = userDataB->ID;

            if (userDataA->ID == INVALID_B2_ID || userDataB->ID == INVALID_B2_ID)
            {
                KTN_CORE_ERROR("One of the entities involved in the contact begin event is invalid. ShapeA ID: '{}', ShapeB ID: '{}'", aID, bID);
                continue;
            }

            bool worldBodyA = userDataA->IsWorldBody, worldBodyB = userDataB->IsWorldBody;

            m_ActiveContactEvents.insert({ aID, worldBodyA , bID, worldBodyB });

            if (!worldBodyA)
            {
                auto aInstance = ScriptEngine::GetEntityScriptInstance(aID);
                if (aInstance)
                {
                    void* params[] = { &bID, &worldBodyB };
                    aInstance->TryInvokeMethod("OnCollisionEnter", 2, params);
                }
            }

            if (!worldBodyB)
            {
                auto bInstance = ScriptEngine::GetEntityScriptInstance(bID);
                if (bInstance)
                {
                    void* params[] = { &aID, &worldBodyA };
                    bInstance->TryInvokeMethod("OnCollisionEnter", 2, params);
                }
            }

        }

        for (int i = 0; i < contactEvents.endCount; ++i)
        {
            b2ContactEndTouchEvent* endEvent = contactEvents.endEvents + i;

            auto* userDataA = GetShapeUserData(endEvent->shapeIdA);
            auto* userDataB = GetShapeUserData(endEvent->shapeIdB);

            if (!userDataA || !userDataB) continue;

            uint64_t aID = userDataA->ID;
            uint64_t bID = userDataB->ID;

            if (userDataA->ID == INVALID_B2_ID || userDataB->ID == INVALID_B2_ID)
            {
                KTN_CORE_ERROR("One of the entities involved in the contact end event is invalid. ShapeA ID: '{}', ShapeB ID: '{}'", aID, bID);
                continue;
            }

            bool worldBodyA = userDataA->IsWorldBody, worldBodyB = userDataB->IsWorldBody;

            m_ActiveContactEvents.insert({ aID, worldBodyA, bID, worldBodyB });

            if (!worldBodyA)
            {
                auto aInstance = ScriptEngine::GetEntityScriptInstance(aID);
                if (aInstance)
                {
                    void* params[] = { &bID, &worldBodyB };
                    aInstance->TryInvokeMethod("OnCollisionExit", 2, params);
                }
            }

            if (!worldBodyB)
            {
                auto bInstance = ScriptEngine::GetEntityScriptInstance(bID);
                if (bInstance)
                {
                    void* params[] = { &aID, &worldBodyA };
                    bInstance->TryInvokeMethod("OnCollisionExit", 2, params);
                }
            }
        }

        for (const auto& eventData : m_ActiveContactEvents)
        {
            EventData data = eventData;

            if (!data.WorldBodyA)
            {
                auto aInstance = ScriptEngine::GetEntityScriptInstance(data.IdA);
                if (aInstance)
                {
                    void* params[] = { &data.IdB, &data.WorldBodyB };
                    aInstance->TryInvokeMethod("OnCollisionStay", 2, params);
                }
            }

            if (!data.WorldBodyB)
            {
                auto bInstance = ScriptEngine::GetEntityScriptInstance(data.IdB);
                if (bInstance)
                {
                    void* params[] = { &data.IdA, &data.WorldBodyA };
                    bInstance->TryInvokeMethod("OnCollisionStay", 2, params);
                }
            }
        }
    }

    void B2Physics::OverlapContactEvents(Scene* p_Scene)
    {
        KTN_PROFILE_FUNCTION();

        for (const auto& eventData : m_FrameContactEvents)
        {
            if (m_ActiveFrameContactEvents.empty() || !m_ActiveFrameContactEvents.contains(eventData))
            {
                EventData data = eventData;
                m_ActiveFrameContactEvents.insert(data);

                if (!data.WorldBodyA)
                {
                    auto aInstance = ScriptEngine::GetEntityScriptInstance(data.IdA);
                    if (aInstance)
                    {
                        void* params[] = { &data.IdB, &data.WorldBodyB };
                        aInstance->TryInvokeMethod("OnCollisionEnter", 2, params);
                    }
                }

                if (!data.WorldBodyB)
                {
                    auto bInstance = ScriptEngine::GetEntityScriptInstance(data.IdB);
                    if (bInstance)
                    {
                        void* params[] = { &data.IdA, &data.WorldBodyA };
                        bInstance->TryInvokeMethod("OnCollisionEnter", 2, params);
                    }
                }
            }
        }

        for (const auto& eventData : m_FrameContactEvents)
        {
            if (!m_ActiveFrameContactEvents.empty() && m_ActiveFrameContactEvents.contains(eventData))
            {
                EventData data = eventData;
                if (!data.WorldBodyA)
                {
                    auto aInstance = ScriptEngine::GetEntityScriptInstance(data.IdA);
                    if (aInstance)
                    {
                        void* params[] = { &data.IdB, &data.WorldBodyB };
                        aInstance->TryInvokeMethod("OnCollisionStay", 2, params);
                    }
                }

                if (!data.WorldBodyB)
                {
                    auto bInstance = ScriptEngine::GetEntityScriptInstance(data.IdB);
                    if (bInstance)
                    {
                        void* params[] = { &data.IdA, &data.WorldBodyA };
                        bInstance->TryInvokeMethod("OnCollisionStay", 2, params);
                    }
                }
            }
        }

        std::unordered_set<EventData, EventDataHash> toDelete;

        for (const auto& eventData : m_ActiveFrameContactEvents)
        {
            if (m_FrameContactEvents.empty() || !m_FrameContactEvents.contains(eventData))
            {
                toDelete.insert(eventData);

                EventData data = eventData;
                if (!data.WorldBodyA)
                {
                    auto aInstance = ScriptEngine::GetEntityScriptInstance(data.IdA);
                    if (aInstance)
                    {
                        void* params[] = { &data.IdB, &data.WorldBodyB };
                        aInstance->TryInvokeMethod("OnCollisionExit", 2, params);
                    }
                }
                if (!data.WorldBodyB)
                {
                    auto bInstance = ScriptEngine::GetEntityScriptInstance(data.IdB);
                    if (bInstance)
                    {
                        void* params[] = { &data.IdA, &data.WorldBodyA };
                        bInstance->TryInvokeMethod("OnCollisionExit", 2, params);
                    }
                }
            }
        }

        for (const auto& pair : toDelete)
        {
            m_ActiveFrameContactEvents.erase(pair);
        }
    }

    void B2Physics::CreateShape(Scene* p_Scene, Entity p_Entt, PhysicsBody2D* p_PhyBody, BodyShape2DComponent& p_Shape, const glm::vec3& p_Scale)
    {
        KTN_PROFILE_FUNCTION();

        if (!p_Scene || !p_Entt)
        {
            KTN_CORE_ERROR("Scene or Entity is null!");
            return;
        }

        if (!p_PhyBody)
        {
            KTN_CORE_ERROR("PhysicsBody2D is null!");
            return;
        }

        auto* userData = new ShapeUserData{
            .ID          = (uint32_t)p_Entt.GetHandle(),
            .IsTrigger   = p_PhyBody->IsTrigger,
            .IsWorldBody = false
        };
        m_ToDelete.push_back(userData);

        b2ShapeDef shapeDef                 = b2DefaultShapeDef();
        auto material                       = AssetManager::Get()->GetAsset<PhysicsMaterial2D>(p_PhyBody->PhysicsMaterial2D);
        shapeDef.density                    = p_PhyBody->Mass;
        shapeDef.material.friction          = material->Friction;
        shapeDef.material.restitution       = material->Restitution;
        shapeDef.material.rollingResistance = material->RestitutionThreshold;
        shapeDef.userData                   = userData;
        shapeDef.enableSensorEvents         = true;
        shapeDef.enableContactEvents        = !p_PhyBody->IsTrigger;
        shapeDef.filter.categoryBits        = GetFilterCategory(p_PhyBody);
        shapeDef.filter.maskBits            = CategoryTrigger | CategoryStatic | CategoryCharacter | CategoryDynamic;

        if (p_PhyBody->IsTrigger)
        {
            shapeDef.isSensor = true;
            shapeDef.density  = 0.0f;
        }

        b2BodyId body = GetBodyID(p_PhyBody->Body);

        if (p_Shape.Shape == Shape2D::Rect)
        {
            b2Polygon box = b2MakeOffsetBox(p_Shape.Size.x * p_Scale.x, p_Shape.Size.y * p_Scale.y, b2Vec2(p_Shape.Offset.x, p_Shape.Offset.y), b2MakeRot(0.0f));
            b2CreatePolygonShape(body, &shapeDef, &box);
        }

        if (p_Shape.Shape == Shape2D::Circle)
        {
            b2Circle circle = { { p_Shape.Offset.x, p_Shape.Offset.y }, p_Shape.Size.x * p_Scale.x };
            b2CreateCircleShape(body, &shapeDef, &circle);
        }
    }

    void B2Physics::CreatePhysicsBody(Scene* p_Scene, Entity p_Entt, TransformComponent& p_Transform, PhysicsBody2D* p_Body)
    {
        KTN_PROFILE_FUNCTION();

        if (!p_Scene || !p_Entt)
        {
            KTN_CORE_ERROR("Scene or Entity is null!");
            return;
        }

        if (!p_Body)
        {
            KTN_CORE_ERROR("PhysicsBody2D is null!");
            return;
        }

        b2BodyDef bodyDef      = b2DefaultBodyDef();

        bodyDef.gravityScale   = 0.0f;
        bodyDef.fixedRotation  = true;
        bodyDef.linearDamping  = 0.0f;
        bodyDef.angularDamping = 0.0f;
        bodyDef.isEnabled      = p_Entt.IsEnabled();

        switch (p_Body->GetType())
        {
            case Body2DType::Static:
                bodyDef.type           = b2_staticBody;
                break;
            case Body2DType::Rigidbody:
            {
                bodyDef.type           = b2_dynamicBody;
                auto* rc               = static_cast<Rigidbody2DComponent*>(p_Body);
                bodyDef.gravityScale   = rc->GravityScale;
                bodyDef.fixedRotation  = rc->FixedRotation;
                bodyDef.linearDamping  = rc->LinearDamping;
                bodyDef.angularDamping = rc->AngularDamping;
                bodyDef.isAwake        = !rc->Sleeping;
                bodyDef.enableSleep    = rc->CanSleep;
                break;
            }
            case Body2DType::Character:
                bodyDef.type           = b2_kinematicBody;
                break;
        }

        glm::vec3 pos    = p_Transform.GetWorldTranslation();
        glm::vec3 scale  = p_Transform.GetWorldScale();
        glm::vec3 rot    = p_Transform.GetWorldRotation();

        bodyDef.position = { pos.x, pos.y };
        bodyDef.rotation = b2MakeRot(rot.z);

        b2WorldId world = GetWorldID(m_World);
        b2BodyId body   = b2CreateBody(world, &bodyDef);

        p_Body->Body.Index      = body.index1;
        p_Body->Body.World      = body.world0;
        p_Body->Body.Generation = body.generation;

        if (auto shape = p_Entt.TryGetComponent<BodyShape2DComponent>())
        {
            CreateShape(p_Scene, p_Entt, p_Body, *shape, scale);
        }
    }

    void B2Physics::CreateWorldShape(const WorldBody2D& p_Body, const WorldBody2DShape& p_Shape, const glm::vec3& p_Scale)
    {
        KTN_PROFILE_FUNCTION();

        auto* userData = new ShapeUserData{
            .ID          = p_Body.ID,
            .IsTrigger   = p_Body.IsTrigger,
            .IsWorldBody = true
        };
        m_ToDelete.push_back(userData);

        b2ShapeDef shapeDef                 = b2DefaultShapeDef();
        auto material                       = AssetManager::Get()->GetAsset<PhysicsMaterial2D>(p_Body.Material);
        shapeDef.density                    = p_Body.BodyType == WorldBody2D::Type::Static ? 0.0f : p_Body.Mass;
        shapeDef.material.friction          = material->Friction;
        shapeDef.material.restitution       = material->Restitution;
        shapeDef.material.rollingResistance = material->RestitutionThreshold;
        shapeDef.userData                   = userData;
        shapeDef.enableSensorEvents         = true;
        shapeDef.enableContactEvents        = !p_Body.IsTrigger;
        shapeDef.filter.categoryBits        = p_Body.BodyType == WorldBody2D::Type::Static ? CategoryStatic : CategoryDynamic;
        shapeDef.filter.maskBits            = CategoryTrigger | CategoryStatic | CategoryCharacter | CategoryDynamic;

        if (p_Body.IsTrigger)
        {
            shapeDef.isSensor = true;
            shapeDef.density  = 0.0f;
        }

        b2BodyId body = GetBodyID(p_Body.Body);

        if (auto shape = std::get_if<Math::BoundingBox>(&p_Body.Shape))
        {
            auto size     = shape->GetSize() * 0.5f;
            auto center   = shape->GetCenter();
            b2Polygon box = b2MakeOffsetBox(size.x * p_Scale.x, size.y * p_Scale.y, b2Vec2(center.x, center.y), b2MakeRot(0.0f));
            b2CreatePolygonShape(body, &shapeDef, &box);
        }
        else if (auto shape = std::get_if<Math::BoundingSphere>(&p_Body.Shape))
        {
            auto center     = shape->GetCenter();
            b2Circle circle = { { center.x, center.y }, shape->GetRadius() * p_Scale.x };
            b2CreateCircleShape(body, &shapeDef, &circle);
        }
    }

    void B2Physics::CreateWorldBodyImpl(const Math::Transform& p_Transform, WorldBody2D& p_Body)
    {
        KTN_PROFILE_FUNCTION();

        b2BodyDef bodyDef      = b2DefaultBodyDef();
        bodyDef.gravityScale   = 0.0f;
        bodyDef.fixedRotation  = true;
        bodyDef.linearDamping  = 0.0f;
        bodyDef.angularDamping = 0.0f;
        bodyDef.isEnabled      = p_Body.Enabled;

        switch (p_Body.BodyType)
        {
            case WorldBody2D::Type::Static:
                bodyDef.type = b2_staticBody;
                break;
            case WorldBody2D::Type::Rigidbody:
                bodyDef.type           = b2_dynamicBody;
                bodyDef.gravityScale   = p_Body.Rigidbody.GravityScale;
                bodyDef.fixedRotation  = p_Body.Rigidbody.FixedRotation;
                bodyDef.linearDamping  = p_Body.Rigidbody.LinearDamping;
                bodyDef.angularDamping = p_Body.Rigidbody.AngularDamping;
                bodyDef.isAwake        = !p_Body.Rigidbody.Sleeping;
                bodyDef.enableSleep    = p_Body.Rigidbody.CanSleep;
                break;
        }

        glm::vec3 pos    = p_Transform.GetWorldTranslation();
        glm::vec3 scale  = p_Transform.GetWorldScale();
        glm::vec3 rot    = p_Transform.GetWorldRotation();

        bodyDef.position = { pos.x, pos.y };
        bodyDef.rotation = b2MakeRot(rot.z);

        b2WorldId world  = GetWorldID(m_World);
        b2BodyId body    = b2CreateBody(world, &bodyDef);

        p_Body.Body.Index      = body.index1;
        p_Body.Body.World      = body.world0;
        p_Body.Body.Generation = body.generation;

        CreateWorldShape(p_Body, p_Body.Shape, scale);
    }

} // namespace KTN
