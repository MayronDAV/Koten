#pragma once
#include "Koten/Core/Base.h"
#include "SAHBuilder.h"
#include "Koten/Math/BVH/Tree.h"
#include "Koten/Math/BoundingBox.h"

// lib
#include <glm/glm.hpp>

// std
#include <span>



namespace KTN::Math::BVH
{
    /**
    * @brief Multi-threaded top-down builder
    **/
    class KTN_API ParallelBuilder
    {
        public:
            enum class BuildQuality : uint8_t
            {
                Low = 0,
                Medium,
                High
            };

            struct Config
            {
                BuildQuality Quality         = BuildQuality::Medium;
                SAHBuilder::Config SAHConfig = {};

                bool EnablePruning           = false;
                float PruningAreaRatio       = 0.1f;
                size_t ParallelThreshold     = 1024;

                // Log of the dimension of the grid used to split the workload horizontally.
                size_t GridDim               = 4;
            };

            [[nodiscard]] _ALWAYS_INLINE_ static Tree BuildTree(std::span<const BoundingBox> p_Boxes, std::span<const glm::vec3> p_Centers, const Config& p_Config = {})
            {
                KTN_PROFILE_FUNCTION();

                ParallelBuilder builder(p_Boxes, p_Centers, p_Config);
                auto treelets = builder.BuildTreelets();
                if (treelets.empty())
                {
                    KTN_CORE_ERROR("Something wrong! Failed to build treelets or the boxes/centers are empty!");
                    return {};
                }
                if (p_Config.EnablePruning)
                {
                    treelets = builder.PruneTreelets(std::move(treelets));
                    if (treelets.empty())
                    {
                        KTN_CORE_ERROR("Something wrong! Failed to prune treelets!");
                        return {};
                    }
                }

                return builder.BuildTopTree(treelets);
            }

        private:
            _ALWAYS_INLINE_ ParallelBuilder(std::span<const BoundingBox> p_Boxes, std::span<const glm::vec3> p_Centers, const Config& p_Config)
                : m_Boxes(p_Boxes), m_Centers(p_Centers), m_Config(p_Config)
            {
                KTN_CORE_ASSERT(p_Boxes.size() == p_Centers.size());
            }

            struct Bin
            {
                std::vector<size_t> IDs;

                _ALWAYS_INLINE_ void Add(size_t p_ID)     { IDs.push_back(p_ID); }
                _ALWAYS_INLINE_ void Merge(Bin&& p_Other);
            };

            struct LocalBins
            {
                std::vector<Bin> Bins;

                _ALWAYS_INLINE_ Bin&       operator [] (size_t p_I)       { return Bins[p_I]; }
                _ALWAYS_INLINE_ const Bin& operator [] (size_t p_I) const { return Bins[p_I]; }

                _ALWAYS_INLINE_ void       MergeSmallBins(size_t p_Threshold);
                _ALWAYS_INLINE_ void       RemoveEmptyBins();

                _ALWAYS_INLINE_ void       Merge(LocalBins&& p_Other);
            };

        private:
            _ALWAYS_INLINE_ std::vector<Tree> BuildTreelets();
            _ALWAYS_INLINE_ std::vector<Tree> PruneTreelets(std::vector<Tree>&& p_Treelets);
            _ALWAYS_INLINE_ Tree BuildTopTree(std::vector<Tree>& p_Treelets);

        private:
            std::span<const BoundingBox> m_Boxes;
            std::span<const glm::vec3> m_Centers;
            const Config& m_Config;

            friend struct TreeletTask;
    };

} // namespace KTN::Math::BVH