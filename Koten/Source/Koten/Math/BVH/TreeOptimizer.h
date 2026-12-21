#pragma once
#include "Koten/Core/Base.h"
#include "Tree.h"

// std
#include <vector>
#include <array>


namespace KTN::Math::BVH
{
    struct TreeOptimizerConfig
    {
        float  BatchSizeRatio = 0.05f;
        size_t MaxIterCount   = 3;
    };

    class KTN_API TreeOptimizer
    {
        public:
            _ALWAYS_INLINE_ static void Optimize(Tree& p_Tree, const TreeOptimizerConfig& p_Config = TreeOptimizerConfig{})
            {
                KTN_PROFILE_FUNCTION();

                auto parents = ComputeParents(p_Tree);
                TreeOptimizer(p_Tree, std::move(parents)).OptimizeImpl(p_Config);
            }

        private:
            struct Candidate
            {
                size_t NodeID = 0;
                float  Cost   = -std::numeric_limits<float>::max();

                _ALWAYS_INLINE_ bool operator >(const Candidate& p_Other) const { return Cost > p_Other.Cost; }
            };

            struct Reinsertion
            {
                size_t From = 0;
                size_t To = 0;
                float AreaDiff = 0.0f;

                _ALWAYS_INLINE_ bool operator >(const Reinsertion& p_Other) const { return AreaDiff > p_Other.AreaDiff; }
            };

            TreeOptimizer(Tree& p_Tree, std::vector<size_t>&& p_Parents)
                : m_Tree(p_Tree), m_Parents(std::move(p_Parents))
            {}

             static std::vector<size_t> ComputeParents(const Tree& p_Tree);
             std::vector<Candidate>     FindCandidates(size_t p_TargetCount);
             Reinsertion                FindReinsertion(size_t p_NodeID);
             void                       ReinsertNode(size_t p_From, size_t p_To);
             void                       RefitFrom(size_t p_Index);
             std::array<size_t, 5>      GetConflicts(size_t p_From, size_t p_To);
             void                       OptimizeImpl(const TreeOptimizerConfig& p_Config);

        private:
            Tree& m_Tree;
            std::vector<size_t> m_Parents;
    };


} // namespace KTN::Math::BVH