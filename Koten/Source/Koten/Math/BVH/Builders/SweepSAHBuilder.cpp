#include "ktnpch.h"
#include "SweepSAHBuilder.h"

// std
#include <numeric>
#include <algorithm>



namespace KTN::Math::BVH
{
    SweepSAHBuilder::SweepSAHBuilder(std::span<const BoundingBox> p_Boxes, std::span<const glm::vec3> p_Centers, const SAHBuilderConfig& p_Config)
        : SAHBuilder(p_Boxes, p_Centers, p_Config)
    {
        KTN_PROFILE_FUNCTION_LOW();

        m_Marks.resize(p_Boxes.size());
        m_Accum.resize(p_Boxes.size());
        for (size_t axis = 0; axis < 3; ++axis)
        {
            m_PrimIDs[axis].resize(p_Boxes.size());
            std::iota(m_PrimIDs[axis].begin(), m_PrimIDs[axis].end(), 0);
            std::sort(m_PrimIDs[axis].begin(), m_PrimIDs[axis].end(), [&](size_t i, size_t j)
            {
                return p_Centers[i][(int)axis] < p_Centers[j][(int)axis];
            });
        }
    }

    void SweepSAHBuilder::FindBestSplit(size_t p_Axis, size_t p_Begin, size_t p_End, Split& p_BestSplit)
    {
        KTN_PROFILE_FUNCTION();

        size_t firstRight = p_Begin;

        // Sweep from the right to the left, computing the partial SAH cost
        auto rightBBox    = BoundingBox::MakeEmpty();
        for (size_t i = p_End - 1; i > p_Begin;)
        {
            static constexpr size_t chunkSize = 32;
            size_t next                       = i - std::min(i - p_Begin, chunkSize);
            float rightCost                   = 0.0f;
            for (; i > next; --i)
            {
                rightBBox.Merge(m_Boxes[m_PrimIDs[p_Axis][i]]);
                m_Accum[i] = rightCost = m_Config.SAH.GetLeafCost(i, p_End, rightBBox);
            }

            // Every `chunkSize` elements, check that we are not above the maximum cost
            if (rightCost > p_BestSplit.Cost)
            {
                firstRight = i;
                break;
            }
        }

        // Sweep from the left to the right, computing the full cost
        auto leftBBox = BoundingBox::MakeEmpty();
        for (size_t i = p_Begin; i < firstRight; ++i)
            leftBBox.Merge(m_Boxes[m_PrimIDs[p_Axis][i]]);

        for (size_t i = firstRight; i < p_End - 1; ++i)
        {
            leftBBox.Merge(m_Boxes[m_PrimIDs[p_Axis][i]]);
            auto left_cost  = m_Config.SAH.GetLeafCost(p_Begin, i + 1, leftBBox);
            auto cost       = left_cost + m_Accum[i + 1];
            if (cost < p_BestSplit.Cost)
                p_BestSplit = { i + 1, cost, p_Axis };

            else if (left_cost > p_BestSplit.Cost)
                break;
        }
    }

    void SweepSAHBuilder::MarkPrimitives(size_t p_Axis, size_t p_Begin, size_t p_SplitPos, size_t p_End)
    {
        KTN_PROFILE_FUNCTION_LOW();

        for (size_t i = p_Begin; i < p_SplitPos; ++i) m_Marks[m_PrimIDs[p_Axis][i]] = true;
        for (size_t i = p_SplitPos; i < p_End; ++i)   m_Marks[m_PrimIDs[p_Axis][i]] = false;
    }

    std::optional<size_t> SweepSAHBuilder::TrySplit(const BoundingBox& p_Box, size_t p_Begin, size_t p_End)
    {
        KTN_PROFILE_FUNCTION();

        // Find the best split over all axes
        auto leaf_cost   = m_Config.SAH.GetNonSplitCost(p_Begin, p_End, p_Box);
        Split bestSplit  = { (p_Begin + p_End + 1) / 2, leaf_cost, 0 };
        for (size_t axis = 0; axis < 3; ++axis)
            FindBestSplit(axis, p_Begin, p_End, bestSplit);

        // Make sure that the split is good before proceeding with it
        if (bestSplit.Cost >= leaf_cost)
        {
            if (p_End - p_Begin <= m_Config.MaxLeafSize)
                return std::nullopt;

            // If the number of primitives is too high, fallback on a split at the
            // median on the largest axis.
            bestSplit.Pos  = (p_Begin + p_End + 1) / 2;
            bestSplit.Axis = Utils::GetLargestAxis<3>(p_Box.GetSize());
        }

        // Partition primitives (keeping the order intact so that the next recursive calls do not
        // need to sort primitives again).
        MarkPrimitives(bestSplit.Axis, p_Begin, bestSplit.Pos, p_End);
        for (size_t axis = 0; axis < 3; ++axis)
        {
            if (axis == bestSplit.Axis)
                continue;

            std::stable_partition(m_PrimIDs[axis].begin() + p_Begin, m_PrimIDs[axis].begin() + p_End, [&](size_t i) { return m_Marks[i]; });
        }

        return std::make_optional(bestSplit.Pos);
    }

} // namespace KTN::Math::BVH
