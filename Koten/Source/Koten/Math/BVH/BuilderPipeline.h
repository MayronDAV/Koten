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
    struct BuilderPipelineConfig
    {
        // The quality of the Tree produced by the builder. The higher the quality the faster the
        // Tree is to traverse, but the slower it is to build.
        Quality BuildQuality       = Quality::Medium;
        bool    EnableOptimization = false;
        size_t  ParallelThreshold  = 1024;
    };

    /**
    * @brief This builder is only a wrapper around all the other builders, which selects the best builder
    * depending on the desired Tree quality and whether a multi-threaded build is desired.
    **/
    class KTN_API BuilderPipeline
    {
        public:
            [[nodiscard]] _ALWAYS_INLINE_ static Tree Build(std::span<const BoundingBox> p_Boxes, std::span<const glm::vec3> p_Centers, const BuilderPipelineConfig& p_Config = BuilderPipelineConfig{})
            {
                KTN_PROFILE_FUNCTION();

                if (p_Boxes.size() < p_Config.ParallelThreshold)
                {
                    Tree result;
                    if (p_Config.BuildQuality == Quality::Low)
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
            _ALWAYS_INLINE_ static SAHBuilderConfig       MakeSAHConfig(const BuilderPipelineConfig& p_Config)
            {
                return {
                    .SAH         = SplitHeuristic(/*LogClusterSize*/0, /*CostRatio*/1.0f),
                    .MinLeafSize = 1,
                    .MaxLeafSize = 8
                };
            }

            _ALWAYS_INLINE_ static TreeOptimizerConfig    MakeOptimizerConfig(const BuilderPipelineConfig& p_Config)
            {
                TreeOptimizerConfig config = {};

                switch (p_Config.BuildQuality)
                {
                    case Quality::Low:
                        config.MaxIterCount = 1;
                        break;
                    case Quality::Medium:
                        config.MaxIterCount = 3;
                        break;
                    case Quality::High:
                        config.MaxIterCount = 4;
                        break;
                    case Quality::Highest:
                        config.MaxIterCount = 8;
                        break;
                }
                return config;
            }

            _ALWAYS_INLINE_ static  ParallelBuilderConfig MakeParallelConfig(const BuilderPipelineConfig& p_Config)
            {
                ParallelBuilderConfig config = {};
                config.SAHConfig             = MakeSAHConfig(p_Config);
                if (p_Config.BuildQuality == Quality::Low)
                    config.BuildQuality      = Quality::Low;
                else if (p_Config.BuildQuality == Quality::Medium|| p_Config.BuildQuality == Quality::High)
                    config.BuildQuality      = Quality::Medium;
                else
                    config.BuildQuality      = Quality::High;

                config.EnablePruning         = p_Config.BuildQuality == Quality::Low ? false : true;
                config.ParallelThreshold     = p_Config.ParallelThreshold;
                switch (p_Config.BuildQuality)
                {
                    case Quality::Low:
                        config.PruningAreaRatio = 0.1f;
                        break;
                    case Quality::Medium:
                        config.PruningAreaRatio = 0.05f;
                        break;
                    case Quality::High:
                        config.PruningAreaRatio = 0.01f;
                        break;
                    case Quality::Highest:
                        config.PruningAreaRatio = 0.005f;
                        break;
                }
                return config;
            }
    };


} // namespace KTN::Math::BVH