#pragma once
#include "Koten/Core/Base.h"
#include "BoundingBox.h"
#include "BoundingSphere.h"

// lib
#include <glm/glm.hpp>

// std
#include <limits>



namespace KTN::Math
{
    struct RayIntersection
    {
        bool Intersects = false;
        float TMin      = 0.0f;
        float TMax      = 0.0f;
    };

    class KTN_API Ray
    {
        public:
            Ray() = default;
            _ALWAYS_INLINE_ Ray(const glm::vec3& p_Origin, const glm::vec3& p_Direction, float p_TMin = 0, float p_TMax = std::numeric_limits<float>::max())
                : m_Origin(p_Origin), m_Direction(p_Direction), m_TMin(p_TMin), m_TMax(p_TMax) {}
            ~Ray() = default;

            template <bool UseSafeInverse = false>
            _ALWAYS_INLINE_ glm::vec3        GetInvDir() const
            {
                if constexpr (UseSafeInverse)
                    return { SafeInverse(m_Direction.x), SafeInverse(m_Direction.y), SafeInverse(m_Direction.z) };
                else
                    return { 1.0f / m_Direction.x, 1.0f / m_Direction.y, 1.0f / m_Direction.z };
            }

            _ALWAYS_INLINE_ const glm::vec3& Origin()    const { return m_Origin;    }
            _ALWAYS_INLINE_ const glm::vec3& Direction() const { return m_Direction; }
            _ALWAYS_INLINE_ float            TMin()      const { return m_TMin;      }
            _ALWAYS_INLINE_ float            TMax()      const { return m_TMin;      }

            _FORCE_INLINE_  RayIntersection  Intersects(const BoundingBox& p_Box) const
            {
                KTN_PROFILE_FUNCTION();

                // Check for ray origin being inside the box
                if (p_Box.IsInside(m_Origin))
                    return { true, 0.0f };

                auto invDir        = GetInvDir();
                glm::vec3 tminVec  = (p_Box.GetMin() - m_Origin) * invDir;
                glm::vec3 tmaxVec  = (p_Box.GetMax() - m_Origin) * PadInvDir(invDir);
                float tmin         = std::max(tminVec.z, std::max(tminVec.y, std::max(tminVec.x, m_TMin)));
                float tmax         = std::min(tmaxVec.z, std::min(tmaxVec.y, std::min(tmaxVec.x, m_TMax)));
                return { tmin <= tmax, tmin, tmax };
            }

            template <bool AssumeNormalized = false>
            _FORCE_INLINE_  RayIntersection  Intersects(const BoundingSphere& p_Sphere) const
            {
                KTN_PROFILE_FUNCTION();

                auto oc    = m_Origin - p_Sphere.GetCenter();
                auto a     = AssumeNormalized ? 1.0f : dot(m_Direction, m_Direction);
                auto b     = 2.0f * dot(m_Direction, oc);
                auto c     = dot(oc, oc) - p_Sphere.GetRadius() * p_Sphere.GetRadius();

                auto delta = b * b - 4.0f * a * c;
                if (delta >= 0)
                {
                    auto inv        = -0.5f / a;
                    auto sqrt_delta = std::sqrt(delta);
                    auto t0         = std::max((b + sqrt_delta) * inv, m_TMin);
                    auto t1         = std::min((b - sqrt_delta) * inv, m_TMax);
                    return { t0 <= t1, t0, t1 };
                }

                return{ false, 0.0f, 0.0f };
            }

            _ALWAYS_INLINE_ static glm::vec3 PadInvDir(const glm::vec3& p_InvDir)
            {
                return { AddULPsMagnitude(p_InvDir.x, 2), AddULPsMagnitude(p_InvDir.y, 2), AddULPsMagnitude(p_InvDir.z, 2) };
            }

        private:
            glm::vec3 m_Origin{ 0.0f };
            glm::vec3 m_Direction{ 0.0f };
            float m_TMin = 0.0f;
            float m_TMax = 0.0f;
    };

} // namespace KTN::Math