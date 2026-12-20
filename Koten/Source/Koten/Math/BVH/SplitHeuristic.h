#pragma once
#include "Koten/Core/Base.h"
#include "Koten/Math/BoundingBox.h"



namespace KTN::Math::BVH
{
    class KTN_API SplitHeuristic
    {
        public:
            /**
            * @brief Creates an SAH evaluator object, used by top-down builders to determine where to split.
            * 
            * @param p_LogClusterSize the log of the size of primitive clusters in base 2.
            * @param p_CostRatio the ratio of the cost of intersecting a node (a ray-box intersection) over the cost of intersecting a
            * primitive.
            **/
            _ALWAYS_INLINE_ SplitHeuristic(size_t p_LogClusterSize = 0, float p_CostRatio = 1.0f)
                : m_LogClusterSize(p_LogClusterSize), m_PrimOffset(MakeBitmask<size_t>(p_LogClusterSize)), m_CostRatio(p_CostRatio)
            {}
            ~SplitHeuristic() = default;

            _ALWAYS_INLINE_ size_t GetPrimCount(size_t p_Size) const { return (p_Size + m_PrimOffset) >> m_LogClusterSize; }

            _ALWAYS_INLINE_ float GetLeafCost(size_t p_Begin, size_t p_End, const BoundingBox& p_Bounds) const
            {
                return p_Bounds.GetHalfArea() * static_cast<float>(GetPrimCount(p_End - p_Begin));
            }
            _ALWAYS_INLINE_ float GetNonSplitCost(size_t p_Begin, size_t p_End, const BoundingBox& p_Bounds) const
            {
                return p_Bounds.GetHalfArea() * (static_cast<float>(GetPrimCount(p_End - p_Begin)) - m_CostRatio);
            }

        private:
            size_t m_LogClusterSize;
            size_t m_PrimOffset;
            float m_CostRatio;
    };

} // namespace KTN::Math::BVH