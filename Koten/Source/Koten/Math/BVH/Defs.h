#pragma once
#include "Koten/Core/Base.h"
#include "Koten/Math/Plane.h"

// std
#include <span>



namespace KTN::Math::BVH
{
    struct InnerNodeIntersection
    {
        bool HitLeft;
        bool HitRight;
        bool ShouldSwap;
    };

    enum PlaneMask : uint32_t
    {
        PlaneMask_Left   = BIT(0),
        PlaneMask_Right  = BIT(1),
        PlaneMask_Bottom = BIT(2),
        PlaneMask_Top    = BIT(3),
        PlaneMask_Near   = BIT(4),
        PlaneMask_Far    = BIT(5),
        PlaneMask_All    = PlaneMask_Left | PlaneMask_Right | PlaneMask_Bottom | PlaneMask_Top | PlaneMask_Near | PlaneMask_Far
    };

    struct FrustumQuery
    {
        std::span<const Plane, 6> Planes;   // Planes data, in the order Left, Right, Bottom, Top, Near, and Far (0 to 5).
        uint32_t PlaneMask = PlaneMask_All; // Planes mask to be tested.

        _ALWAYS_INLINE_ FrustumQuery(std::span<const Plane, 6> p_Planes, uint32_t p_Mask = PlaneMask_All)
            : Planes(p_Planes), PlaneMask(p_Mask) {}
    };

} // namespace KTN::Math::BVH