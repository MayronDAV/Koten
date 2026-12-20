#pragma once
#include "Koten/Core/Base.h"
#include "Tree.h"

// std
#include <span>



namespace KTN::Math::BVH
{
    /**
    * @brief Top-level Tree builder constructed from many small given trees (Treelets).
    **/
    class KTN_API TreeletBuilder
    {
        public:
            enum class BuildQuality : uint8_t
            {
                Low = 0,
                Medium,
                High
            };

            [[nodiscard]] static Tree Build(std::span<const Tree> p_Treelets, BuildQuality p_Quality = BuildQuality::Medium);
    };


} // namespace KTN::Math::BVH