#pragma once
#include "Koten/Core/Base.h"
#include "SAHBuilder.h"
#include "Koten/Utils/Utils.h"

// std
#include <span>
#include <optional>



namespace KTN::Math::BVH
{
    class KTN_API SweepSAHBuilder : public SAHBuilder
    {
        public:
            [[nodiscard]] _ALWAYS_INLINE_ static Tree BuildTree(std::span<const BoundingBox> p_Boxes, std::span<const glm::vec3> p_Centers, const SAHBuilderConfig& p_Config = {})
            {
                KTN_PROFILE_FUNCTION();

                return SweepSAHBuilder(p_Boxes, p_Centers, p_Config).Build();
            }

        protected:
            struct Split
            {
                size_t Pos;
                float  Cost;
                size_t Axis;
            };

            SweepSAHBuilder(std::span<const BoundingBox> p_Boxes, std::span<const glm::vec3> p_Centers, const SAHBuilderConfig& p_Config);

            std::vector<size_t>& GetPrimIDs() override { return m_PrimIDs[0]; }

            void FindBestSplit(size_t p_Axis, size_t p_Begin, size_t p_End, Split& p_BestSplit);

            void MarkPrimitives(size_t p_Axis, size_t p_Begin, size_t p_SplitPos, size_t p_End);

            std::optional<size_t> TrySplit(const BoundingBox& p_Box, size_t p_Begin, size_t p_End) override;

        protected:
            std::vector<bool> m_Marks;
            std::vector<float> m_Accum;
            std::vector<size_t> m_PrimIDs[3]; // per axis
    };

} // namespace KTN::Math::BVH