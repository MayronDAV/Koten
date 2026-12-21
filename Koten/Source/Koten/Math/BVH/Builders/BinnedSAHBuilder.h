#pragma once
#include "Koten/Core/Base.h"
#include "SAHBuilder.h"
#include "Koten/Utils/Utils.h"

// std
#include <span>
#include <optional>
#include <algorithm>
#include <numeric>



namespace KTN::Math::BVH
{
    /**
    * @brief Single-threaded top-down builder that partitions primitives based on a binned approximation
    * of the Surface Area Heuristic (SAH).
    **/
    template <size_t BinCount = 8>
    class KTN_API BinnedSAHBuilder : public SAHBuilder
    {
        public:
            [[nodiscard]] _ALWAYS_INLINE_ static Tree BuildTree(std::span<const BoundingBox> p_Boxes, std::span<const glm::vec3> p_Centers, const SAHBuilderConfig& p_Config = {})
            {
                KTN_PROFILE_FUNCTION();

                return BinnedSAHBuilder(p_Boxes, p_Centers, p_Config).Build();
            }

        protected:
            struct Split
            {
                size_t BinID;
                float Cost;
                size_t Axis;
            };

            struct Bin
            {
                BoundingBox Box  = BoundingBox::MakeEmpty();
                size_t PrimCount = 0;

                Bin() = default;

                _ALWAYS_INLINE_ float GetCost(const SplitHeuristic& p_SAH) const { return p_SAH.GetLeafCost(0, PrimCount, Box); }

                _ALWAYS_INLINE_ void  Add(const BoundingBox& p_Box, size_t p_PrimCount = 1)
                {
                    Box.Merge(p_Box);
                    PrimCount += PrimCount;
                }

                _ALWAYS_INLINE_ void Add(const Bin& p_Bin) { Add(p_Bin.Box, p_Bin.PrimCount); }
            };

            using Bins        = std::array<Bin, BinCount>;
            using PerAxisBins = std::array<Bins, 3>;

        protected:
            _ALWAYS_INLINE_ BinnedSAHBuilder(std::span<const BoundingBox> p_Boxes, std::span<const glm::vec3> p_Centers, const SAHBuilderConfig& p_Config)
                : SAHBuilder(p_Boxes, p_Centers, p_Config), m_PrimIDs(p_Boxes.size())
            {
                std::iota(m_PrimIDs.begin(), m_PrimIDs.end(), 0);
            }

            std::vector<size_t>& GetPrimIDs() override { return m_PrimIDs; }

            _ALWAYS_INLINE_ void FillBins(PerAxisBins& p_PerAxisBins, const BoundingBox& p_Box, size_t p_Begin, size_t p_End)
            {
                KTN_PROFILE_FUNCTION();

                const glm::vec3 binScale  = glm::vec3(static_cast<float>(BinCount)) / p_Box.GetSize();
                const glm::vec3 binOffset = -p_Box.GetMin() * binScale;

                for (size_t i  = p_Begin; i < p_End; ++i)
                {
                    const glm::vec3 pos   = m_Centers[m_PrimIDs[i]] * binScale + binOffset;
                    StaticFor<0, 3>([&](size_t p_Axis)
                    {
                        size_t index = std::min(BinCount - 1, static_cast<size_t>(std::max(pos[(int)p_Axis], 0.0f)));
                        p_PerAxisBins[p_Axis][index].Add(m_Boxes[m_PrimIDs[i]]);
                    });
                }
            }

            void FindBestSplit(size_t p_Axis, const Bins& p_Bins, Split& p_BestSplit)
            {
                KTN_PROFILE_FUNCTION();

                Bin rightAccum = {};
                std::array<float, BinCount> rightCosts;
                for (size_t i = BinCount - 1; i > 0; --i)
                {
                    rightAccum.Add(p_Bins[i]);
                    rightCosts[i] = rightAccum.GetCost(m_Config.SAH);
                }

                Bin leftAccum = {};
                for (size_t i = 0; i < BinCount - 1; ++i)
                {
                    leftAccum.Add(p_Bins[i]);
                    auto cost = leftAccum.GetCost(m_Config.SAH) + rightCosts[i + 1];
                    if (cost < p_BestSplit.Cost)
                        p_BestSplit = Split{ i + 1, cost, p_Axis };
                }
            }

            size_t FallbackSplit(size_t p_Axis, size_t p_Begin, size_t p_End)
            {
                KTN_PROFILE_FUNCTION_LOW();

                size_t mid = (p_Begin + p_End + 1) / 2;

                std::partial_sort(m_PrimIDs.begin() + p_Begin, m_PrimIDs.begin() + mid, m_PrimIDs.begin() + p_End,
                [&](size_t i, size_t j) { return m_Centers[i][(int)p_Axis] < m_Centers[j][(int)p_Axis]; });

                return mid;
            }

            std::optional<size_t> TrySplit(const BoundingBox& p_Box, size_t p_Begin, size_t p_End) override
            {
                KTN_PROFILE_FUNCTION();

                PerAxisBins perAxisBins;
                FillBins(perAxisBins, p_Box, p_Begin, p_End);

                const size_t largestAxis = Utils::GetLargestAxis<3>(p_Box.GetSize());
                Split bestSplit          = { BinCount / 2, std::numeric_limits<float>::max(), largestAxis };

                for (size_t axis = 0; axis < 3; ++axis)
                    FindBestSplit(axis, perAxisBins[axis], bestSplit);

                // Make sure that the split is good before proceeding with it
                auto leaf_cost = m_Config.SAH.GetNonSplitCost(p_Begin, p_End, p_Box);
                if (bestSplit.Cost >= leaf_cost)
                {
                    if (p_End - p_Begin <= m_Config.MaxLeafSize)
                        return std::nullopt;

                    return FallbackSplit(largestAxis, p_Begin, p_End);
                }

                auto splitPos = p_Box.GetSize()[(int)bestSplit.Axis] / static_cast<float>(BinCount) *
                                static_cast<float>(bestSplit.BinID) + p_Box.GetMin()[(int)bestSplit.Axis];

                size_t index = std::partition(m_PrimIDs.begin() + p_Begin, m_PrimIDs.begin() + p_End,
                [&](size_t i) { return m_Centers[i][(int)bestSplit.Axis] < splitPos; }) - m_PrimIDs.begin();

                if (index == p_Begin || index == p_End)
                    return FallbackSplit(largestAxis, p_Begin, p_End);

                return std::make_optional(index);
            }

        protected:
            std::vector<size_t> m_PrimIDs;
    };

} // namespace KTN::Math::BVH