#include "ktnpch.h"
#include "TreeOptimizer.h"
#include "Koten/Core/Execute.h"

// std
#include <algorithm>


namespace KTN::Math::BVH
{
    std::vector<size_t> TreeOptimizer::ComputeParents(const Tree& p_Tree)
    {
        KTN_PROFILE_FUNCTION();

        const auto& nodes = p_Tree.GetNodes();

        std::vector<size_t> parents(nodes.size());
        parents[0]        = 0;

        Execute::ForEach(0, nodes.size(),
        [&](size_t p_Begin, size_t p_End)
        {
            for (size_t i = p_Begin; i < p_End; ++i)
            {
                const auto& node = nodes[i];
                if (!node.IsLeaf())
                {
                    parents[(size_t)node.Idx.FirstID() + 0] = i;
                    parents[(size_t)node.Idx.FirstID() + 1] = i;
                }
            }
        });
        return parents;
    }

    std::vector<TreeOptimizer::Candidate> TreeOptimizer::FindCandidates(size_t p_TargetCount)
    {
        KTN_PROFILE_FUNCTION();

        auto& nodes            = m_Tree.GetNodes();
        const size_t nodeCount = std::min(nodes.size(), p_TargetCount + 1);

        std::vector<Candidate> candidates;
        for (size_t i = 1; i < nodeCount; ++i)
            candidates.push_back(Candidate{ i, nodes[i].Bounds.GetHalfArea() });

        std::make_heap(candidates.begin(), candidates.end(), std::greater<>{});
        for (size_t i = nodeCount; i < nodes.size(); ++i)
        {
            auto cost             = nodes[i].Bounds.GetHalfArea();
            if (candidates.front().Cost < cost)
            {
                std::pop_heap(candidates.begin(), candidates.end(), std::greater<>{});
                candidates.back() = Candidate{ i, cost };
                std::push_heap(candidates.begin(), candidates.end(), std::greater<>{});
            }
        }
        return candidates;
    }

    TreeOptimizer::Reinsertion TreeOptimizer::FindReinsertion(size_t p_NodeID)
    {
        KTN_CORE_ASSERT(p_NodeID != 0);

        auto& nodes     = m_Tree.GetNodes();

        Reinsertion bestReinsertion{ .From = p_NodeID };
        auto nodeArea   = nodes[p_NodeID].Bounds.GetHalfArea();
        auto parentArea = nodes[m_Parents[p_NodeID]].Bounds.GetHalfArea();
        auto areaDiff   = parentArea;
        auto siblingID  = Tree::GetSiblingID(p_NodeID);
        auto pivotBBox  = nodes[siblingID].Bounds;
        auto parentID   = m_Parents[p_NodeID];
        auto pivotID    = parentID;

        std::vector<std::pair<float, size_t>> stack;
        do
        {
            // Try to find a reinsertion in the sibling at the current level of the tree
            stack.emplace_back(areaDiff, siblingID);
            while (!stack.empty())
            {
                auto top = stack.back();
                stack.pop_back();
                if (top.first - nodeArea <= bestReinsertion.AreaDiff)
                    continue;

                auto& destNode               = nodes[top.second];
                auto mergedArea              = destNode.Bounds.Merged(nodes[p_NodeID].Bounds).GetHalfArea();
                auto reinsertArea            = top.first - mergedArea;
                if (reinsertArea > bestReinsertion.AreaDiff)
                {
                    bestReinsertion.To       = top.second;
                    bestReinsertion.AreaDiff = reinsertArea;
                }

                if (!destNode.IsLeaf())
                {
                    auto childArea = reinsertArea + destNode.Bounds.GetHalfArea();
                    stack.emplace_back(childArea, destNode.Idx.FirstID() + 0);
                    stack.emplace_back(childArea, destNode.Idx.FirstID() + 1);
                }
            }

            // Compute the bounding box on the path from the node to the root, and record the
            // corresponding decrease in area.
            if (pivotID != parentID)
            {
                pivotBBox.Merge(nodes[siblingID].Bounds);
                areaDiff += nodes[pivotID].Bounds.GetHalfArea() - pivotBBox.GetHalfArea();
            }

            siblingID = Tree::GetSiblingID(pivotID);
            pivotID   = m_Parents[pivotID];

        } while (pivotID != 0);

        if (bestReinsertion.To == Tree::GetSiblingID(bestReinsertion.From) || bestReinsertion.To == m_Parents[bestReinsertion.From])
            bestReinsertion = {};

        return bestReinsertion;
    }

    void TreeOptimizer::ReinsertNode(size_t p_From, size_t p_To)
    {
        KTN_PROFILE_FUNCTION();

        auto& nodes            = m_Tree.GetNodes();
        auto siblingID         = Tree::GetSiblingID(p_From);
        auto parentID          = m_Parents[p_From];
        const Node siblingNode = nodes[siblingID];
        const Node destNode    = nodes[p_To];

        nodes[p_To].Idx        = Index::MakeInner(Tree::GetLeftSiblingID(p_From));
        nodes[siblingID]       = destNode;
        nodes[parentID]        = siblingNode;

        if (!destNode.IsLeaf())
        {
            m_Parents[(size_t)destNode.Idx.FirstID() + 0]    = siblingID;
            m_Parents[(size_t)destNode.Idx.FirstID() + 1]    = siblingID;
        }
        if (!siblingNode.IsLeaf())
        {
            m_Parents[(size_t)siblingNode.Idx.FirstID() + 0] = parentID;
            m_Parents[(size_t)siblingNode.Idx.FirstID() + 1] = parentID;
        }

        m_Parents[siblingID] = p_To;
        m_Parents[p_From]    = p_To;
        RefitFrom(p_To);
        RefitFrom(parentID);
    }

    void TreeOptimizer::RefitFrom(size_t p_Index)
    {
        KTN_PROFILE_FUNCTION();

        auto& nodes         = m_Tree.GetNodes();
        do
        {
            auto& node      = nodes[p_Index];
            if (!node.IsLeaf())
            {
                node.Bounds = nodes[(size_t)node.Idx.FirstID() + 0].Bounds.Merged(nodes[(size_t)node.Idx.FirstID() + 1].Bounds);
            }
            p_Index         = m_Parents[p_Index];

        } while (p_Index != 0);
    }

    std::array<size_t, 5> TreeOptimizer::GetConflicts(size_t p_From, size_t p_To)
    {
        return {
            p_To, p_From,
            Tree::GetSiblingID(p_From),
            m_Parents[p_To],
            m_Parents[p_From]
        };
    }

    void TreeOptimizer::OptimizeImpl(const TreeOptimizerConfig& p_Config)
    {
        KTN_PROFILE_FUNCTION();

        auto& nodes            = m_Tree.GetNodes();
        const size_t batchSize = std::max((size_t)1, static_cast<size_t>(static_cast<float>(nodes.size()) * p_Config.BatchSizeRatio));

        std::vector<Reinsertion> reinsertions;
        std::vector<bool> touched(nodes.size());

        for (size_t iter = 0; iter < p_Config.MaxIterCount; ++iter)
        {
            auto candidates = FindCandidates(batchSize);
            std::fill(touched.begin(), touched.end(), false);

            reinsertions.resize(candidates.size());
            Execute::ForEach(0, candidates.size(),
            [&](size_t p_Begin, size_t p_End)
            {
                for (size_t i = p_Begin; i < p_End; ++i)
                    reinsertions[i] = FindReinsertion(candidates[i].NodeID);
            });

            reinsertions.erase(std::remove_if(reinsertions.begin(), reinsertions.end(),
            [](auto& r) { return r.AreaDiff <= 0; }), reinsertions.end());

            std::sort(reinsertions.begin(), reinsertions.end(), std::greater<>{});

            for (auto& reinsertion : reinsertions)
            {
                auto conflicts = GetConflicts(reinsertion.From, reinsertion.To);
                if (std::any_of(conflicts.begin(), conflicts.end(), [&](size_t i) { return touched[i]; }))
                    continue;

                for (auto conflict : conflicts)
                    touched[conflict] = true;

                ReinsertNode(reinsertion.From, reinsertion.To);
            }
        }
    }

} // namespace KTN::Math::BVH
