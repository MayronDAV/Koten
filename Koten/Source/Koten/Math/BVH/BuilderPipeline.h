#pragma once
#include "Koten/Core/Base.h"
#include "Tree.h"
#include "TreeOptimizer.h"
#include "Koten/Math/BoundingBox.h"
#include "Builders/SAHBuilder.h"
#include "Builders/BinnedSAHBuilder.h"
#include "Builders/SweepSAHBuilder.h"
#include "Builders/ParallelBuilder.h"

// lib
#include <glm/glm.hpp>

// std
#include <span>



namespace KTN::Math::BVH
{
    /**
    * @brief This builder is only a wrapper around all the other builders, which selects the best builder
    * depending on the desired Tree quality and whether a multi-threaded build is desired.
    **/
    class KTN_API BuilderPipeline
    {
        public:
            enum class BuildQuality : uint8_t
            {
                Fast = 0,
                Balanced,
                High,
                Highest
            };

            struct Config
            {
                // The quality of the Tree produced by the builder. The higher the quality the faster the
                // Tree is to traverse, but the slower it is to build.
                BuildQuality Quality            = BuildQuality::Balanced;
                bool         EnableOptimization = false;
                size_t       ParallelThreshold  = 1024;
            };

            [[nodiscard]] _ALWAYS_INLINE_ static Tree Build(std::span<const BoundingBox> p_Boxes, std::span<const glm::vec3> p_Centers, const Config& p_Config)
            {
                KTN_PROFILE_FUNCTION();

                if (p_Boxes.size() < p_Config.ParallelThreshold)
                {
                    Tree result;
                    if (p_Config.Quality == BuildQuality::Fast)
                        result = BinnedSAHBuilder<8>::BuildTree(p_Boxes, p_Centers, MakeSAHConfig(p_Config));
                    else
                        result = SweepSAHBuilder::BuildTree(p_Boxes, p_Centers, MakeSAHConfig(p_Config));

                    if (p_Config.EnableOptimization)
                        TreeOptimizer::Optimize(result, MakeOptimizerConfig(p_Config));

                    return result;
                }

                Tree result = ParallelBuilder::BuildTree(p_Boxes, p_Centers, MakeParallelConfig(p_Config));

                if (p_Config.EnableOptimization)
                    TreeOptimizer::Optimize(result, MakeOptimizerConfig(p_Config));

                return result;
            }

        private:
            _ALWAYS_INLINE_ static SAHBuilder::Config       MakeSAHConfig(const Config& p_Config)
            {
                return {
                    .SAH         = SplitHeuristic(/*LogClusterSize*/0, /*CostRatio*/1.0f),
                    .MinLeafSize = 1,
                    .MaxLeafSize = 8
                };
            }

            _ALWAYS_INLINE_ static TreeOptimizer::Config    MakeOptimizerConfig(const Config& p_Config)
            {
                TreeOptimizer::Config config = {};

                switch (p_Config.Quality)
                {
                    case BuildQuality::Fast:
                        config.MaxIterCount = 1;
                        break;
                    case BuildQuality::Balanced:
                        config.MaxIterCount = 3;
                        break;
                    case BuildQuality::High:
                        config.MaxIterCount = 4;
                        break;
                    case BuildQuality::Highest:
                        config.MaxIterCount = 8;
                        break;
                }
                return config;
            }

            _ALWAYS_INLINE_ static  ParallelBuilder::Config MakeParallelConfig(const Config& p_Config)
            {
                using PQuality                 = ParallelBuilder::BuildQuality;

                ParallelBuilder::Config config = {};
                config.SAHConfig                = MakeSAHConfig(p_Config);
                if (p_Config.Quality == BuildQuality::Fast)
                    config.Quality              = PQuality::Low;
                else if (p_Config.Quality == BuildQuality::Balanced || p_Config.Quality == BuildQuality::High)
                    config.Quality              = PQuality::Medium;
                else
                    config.Quality              = PQuality::High;

                config.EnablePruning            = p_Config.Quality == BuildQuality::Fast ? false : true;
                config.ParallelThreshold        = p_Config.ParallelThreshold;
                switch (p_Config.Quality)
                {
                    case BuildQuality::Fast:
                        config.PruningAreaRatio = 0.1f;
                        break;
                    case BuildQuality::Balanced:
                        config.PruningAreaRatio = 0.05f;
                        break;
                    case BuildQuality::High:
                        config.PruningAreaRatio = 0.01f;
                        break;
                    case BuildQuality::Highest:
                        config.PruningAreaRatio = 0.005f;
                        break;
                }
                return config;
            }
    };


} // namespace KTN::Math::BVH