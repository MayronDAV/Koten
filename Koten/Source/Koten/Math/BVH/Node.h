#pragma once
#include "Koten/Core/Base.h"
#include "Koten/Core/Assert.h"
#include "Koten/Math/BoundingBox.h"
#include "Koten/Math/Ray.h"

#include "Index.h"
#include "Defs.h"

// lib
#include <glm/glm.hpp>

// std
#include <algorithm>




namespace KTN::Math::BVH
{
    struct IntersectionResult
    {
        float TMin;
        float TMax;
    };

    /**
    * @brief Binary Tree node, containing its `Bounds` and an index `Idx` into its children or the primitives it
    * contains. By definition, inner nodes do not contain primitives; only leaves do.
    **/
    struct Node
    {
        BoundingBox Bounds;

        // Index to the children of an inner node, or to the primitives for a leaf node.
        Index Idx;

        _ALWAYS_INLINE_ bool IsLeaf() const { return Idx.IsLeaf(); }

        [[nodiscard]] _ALWAYS_INLINE_ IntersectionResult IntersectRobust(const Ray& p_Ray, const glm::vec3& p_InvDir, const glm::vec3& p_InvDirPad) const
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto tmin = (Bounds.GetMin() - p_Ray.Origin()) * p_InvDir;
            auto tmax = (Bounds.GetMax() - p_Ray.Origin()) * p_InvDirPad;
            return MakeIntersectionResult(p_Ray, tmin, tmax);
        }

        [[nodiscard]] _ALWAYS_INLINE_ IntersectionResult IntersectFast(const Ray& p_Ray, const glm::vec3& p_InvDir, const glm::vec3& p_InvOrg) const
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto tmin = Bounds.GetMin() * p_InvDir + p_InvOrg;
            auto tmax = Bounds.GetMax() * p_InvDir + p_InvOrg;
            return MakeIntersectionResult(p_Ray, tmin, tmax);
        }

        [[nodiscard]] _ALWAYS_INLINE_ bool Intersect(const FrustumQuery& p_Frustum, uint32_t& p_RemainingPlaneMask) const
        {
            KTN_PROFILE_FUNCTION_LOW();

            p_RemainingPlaneMask &= p_Frustum.PlaneMask;
            for (uint32_t planeIndex = 0; planeIndex < p_Frustum.Planes.size(); ++planeIndex)
            {
                const uint32_t planeMask = uint32_t{ 1 } << planeIndex;
                if ((p_RemainingPlaneMask & planeMask) == 0)
                    continue;

                const Intersection result = p_Frustum.Planes[planeIndex].Intersects(Bounds);
                if (result == Intersection::Outside)
                    return false;
                if (result == Intersection::Inside)
                    p_RemainingPlaneMask &= ~planeMask;
            }

            return true;
        }

        _ALWAYS_INLINE_ bool operator == (const Node&) const = default;
        _ALWAYS_INLINE_ bool operator != (const Node&) const = default;

    private:
        _ALWAYS_INLINE_ static IntersectionResult MakeIntersectionResult(const Ray& p_Ray, const glm::vec3& p_TMin, const glm::vec3& p_TMax)
        {
            return {
                std::max(p_TMin.z, std::max(p_TMin.y, std::max(p_TMin.x, p_Ray.TMin()))),
                std::min(p_TMax.z, std::min(p_TMax.y, std::min(p_TMax.x, p_Ray.TMax())))
            };
        }
    };


} // namespace KTN::Math::BVH