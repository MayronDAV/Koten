#pragma once
#include "Koten/Core/Base.h"
#include "Koten/Math/BoundingBox.h"
#include "Koten/Math/BVH/Tree.h"
#include "Koten/Math/BVH/SplitHeuristic.h"

// std
#include <span>
#include <optional>



namespace KTN::Math::BVH
{
    /**
    * @brief Base class for all SAH-based classes ( top-down ).
    **/
    class KTN_API SAHBuilder
    {
        public:
            struct Config
            {
                SplitHeuristic SAH;

                /**
                * @brief Nodes containing less than this amount of primitives will not be split.
                * This is mostly to speed up Tree construction, and using large values may lead to lower
                * quality Trees.
                **/
                size_t MinLeafSize = 1;

                /**
                * @brief Nodes that cannot be split based on the SAH and have a number of primitives larger than
                * this will be split using a fallback strategy. This should not happen often, but may
                * happen in worst-case scenarios or poorly designed scenes.
                **/
                size_t MaxLeafSize = 8;
            };

        protected:
            struct WorkItem
            {
                size_t NodeID;
                size_t Begin;
                size_t End;

                _ALWAYS_INLINE_ size_t Size() const { return End - Begin; }
            };

            SAHBuilder() = default;
            _ALWAYS_INLINE_ SAHBuilder(std::span<const BoundingBox> p_Boxes, std::span<const glm::vec3> p_Centers, const Config& p_Config)
                : m_Boxes(p_Boxes), m_Centers(p_Centers), m_Config(p_Config)
            {
                KTN_CORE_ASSERT(m_Boxes.size() == m_Centers.size());
                KTN_CORE_ASSERT(m_Config.MinLeafSize <= m_Config.MaxLeafSize);
            }

            virtual ~SAHBuilder() = default;

            virtual std::vector<size_t>& GetPrimIDs() = 0;
            virtual std::optional<size_t> TrySplit(const BoundingBox& p_Box, size_t p_Begin, size_t p_End) = 0;

            _ALWAYS_INLINE_ const std::vector<size_t>& GetPrimIDs() const { return const_cast<SAHBuilder*>(this)->GetPrimIDs(); }

            Tree Build();

            _ALWAYS_INLINE_ BoundingBox ComputeBBox(size_t p_Begin, size_t p_End) const;

        protected:
            std::span<const BoundingBox> m_Boxes;
            std::span<const glm::vec3> m_Centers;
            Config m_Config;
    };

} // namespace KTN::Math::BVH