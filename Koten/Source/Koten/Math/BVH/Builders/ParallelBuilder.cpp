#include "ktnpch.h"
#include "ParallelBuilder.h"
#include "Koten/Core/ThreadManager.h"
#include "Koten/Core/Execute.h"
#include "Koten/Core/JobGroup.h"
#include "Koten/Utils/Utils.h"

#include "BinnedSAHBuilder.h"
#include "SweepSAHBuilder.h"

// std
#include <algorithm>
#include <limits>



namespace KTN::Math::BVH
{
    // ------------------------------------------------
    // [SECTION] Private struct defs
    // ------------------------------------------------

    void ParallelBuilder::Bin::Merge(Bin&& p_Other)
    {
        KTN_PROFILE_FUNCTION_LOW();

        if (IDs.empty())
            IDs = std::move(p_Other.IDs);
        else
        {
            IDs.insert(IDs.end(), p_Other.IDs.begin(), p_Other.IDs.end());
            p_Other.IDs.clear();
        }
    }

    void ParallelBuilder::LocalBins::MergeSmallBins(size_t p_Threshold)
    {
        KTN_PROFILE_FUNCTION_LOW();

        for (size_t i = 0; i < Bins.size();)
        {
            size_t j = i + 1;
            for (; j < Bins.size() && Bins[j].IDs.size() + Bins[i].IDs.size() <= p_Threshold; ++j)
                Bins[i].Merge(std::move(Bins[j]));
            i = j;
        }
    }

    void ParallelBuilder::LocalBins::RemoveEmptyBins()
    {
        KTN_PROFILE_FUNCTION_LOW();

        Bins.resize(std::remove_if(Bins.begin(), Bins.end(),
        [](const Bin& p_Bin) { return p_Bin.IDs.empty(); }) - Bins.begin());
    }

    void ParallelBuilder::LocalBins::Merge(LocalBins&& p_Other)
    {
        KTN_PROFILE_FUNCTION_LOW();

        Bins.resize(std::max(Bins.size(), p_Other.Bins.size()));

        for (size_t i = 0, n = std::min(Bins.size(), p_Other.Bins.size()); i < n; ++i)
            Bins[i].Merge(std::move(p_Other[i]));
    }

    // ------------------------------------------------
    // [SECTION] Class defs
    // ------------------------------------------------

    std::vector<Tree> ParallelBuilder::BuildTreelets()
    {
        KTN_PROFILE_FUNCTION();

        // Compute the bounding box of all centers
        auto centerBBox = Execute::Reduce(0, m_Boxes.size(), BoundingBox::MakeEmpty(),
        [this](BoundingBox& p_Box, size_t p_Begin, size_t p_End)
        {
            for (size_t i = p_Begin; i < p_End; ++i)
                p_Box.Merge(m_Centers[i]);
        },
        [](BoundingBox& p_Box, const BoundingBox& p_Other) { p_Box.Merge(p_Other); }, m_Config.ParallelThreshold);

        static constexpr size_t s_Dim = 3;

        KTN_CORE_ASSERT(m_Config.GridDim <= std::numeric_limits<uint32_t>::digits / s_Dim);

        const size_t binCount      = (size_t)1 << (m_Config.GridDim * s_Dim);
        const size_t gridDim       = (size_t)1 << m_Config.GridDim;
        const glm::vec3 gridScale  = static_cast<float>(gridDim) * Utils::Inverse<3>(centerBBox.GetSize());
        const glm::vec3 gridOffset = -centerBBox.GetMin() * gridScale;

        // Place primitives in bins
        auto finalBins             = Execute::Reduce(0, m_Boxes.size(), LocalBins{},
        [&](LocalBins& p_LocalBins, size_t p_Begin, size_t p_End)
        {
            p_LocalBins.Bins.resize(binCount);
            for (size_t i = p_Begin; i < p_End; ++i)
            {
                const glm::vec3 p = glm::max((m_Centers[i] * gridScale + gridOffset), glm::vec3(0.0f));
                const size_t    x = std::min(gridDim - 1, static_cast<size_t>(p.x));
                const size_t    y = std::min(gridDim - 1, static_cast<size_t>(p.y));
                const size_t    z = std::min(gridDim - 1, static_cast<size_t>(p.z));
                p_LocalBins[MortonEncode(x, y, z) & (binCount - 1)].Add(i);
            }
        },
        [&](LocalBins& p_Result, LocalBins&& p_Other) { p_Result.Merge(std::move(p_Other)); }, m_Config.ParallelThreshold);

        if (m_Config.EnablePruning)
            finalBins.MergeSmallBins(m_Config.ParallelThreshold);

        finalBins.RemoveEmptyBins();

        // Iterate over bins to collect groups of primitives and build BVHs over them in parallel
        std::vector<Tree> treelets(finalBins.Bins.size());
        
        auto group = JobGroup::Create();
        for (size_t i = 0; i < finalBins.Bins.size(); ++i)
        {
            ThreadManager::Get().ScheduleJob(group, [builder = this, treelet = &treelets[i], ids = std::move(finalBins[i].IDs)]() mutable
            {
                // Make sure that rebuilds produce the same Tree
                std::sort(ids.begin(), ids.end());

                // Extract bounding boxes and centers for this set of primitives
                std::vector<BoundingBox> boxes(ids.size());
                std::vector<glm::vec3>   centers(ids.size());
                for (size_t i = 0; i < ids.size(); ++i)
                {
                    boxes[i]   = builder->m_Boxes[ids[i]];
                    centers[i] = builder->m_Centers[ids[i]];
                }

                if (builder->m_Config.BuildQuality != Quality::Highest)
                    *treelet       = BinnedSAHBuilder<8>::BuildTree(boxes, centers, builder->m_Config.SAHConfig);
                else
                    *treelet       = SweepSAHBuilder::BuildTree(boxes, centers, builder->m_Config.SAHConfig);

                auto& primIDs      = treelet->GetPrimitiveIDs();

                // Permute primitive indices so that they index the proper set of primitives
                for (size_t i = 0; i < primIDs.size(); ++i)
                    primIDs[i] = ids[primIDs[i]];
            });
        }
        group->Wait();

        return treelets;
    }

    std::vector<Tree> ParallelBuilder::PruneTreelets(std::vector<Tree>&& p_Treelets)
    {
        KTN_PROFILE_FUNCTION();

        // Compute the area threshold based on the area of the entire set of primitives
        auto avg_area         = 0.0f;
        for (auto& treelet: p_Treelets)
            avg_area         += treelet.GetRoot().Bounds.GetHalfArea();

        avg_area             /= static_cast<float>(p_Treelets.size());
        const float threshold = avg_area * m_Config.PruningAreaRatio;

        // Cull nodes whose area is above the threshold
        std::stack<size_t> stack;
        std::vector<std::pair<size_t, size_t>> prunedRoots;

        for (size_t i = 0; i < p_Treelets.size(); ++i)
        {
            stack.push(0);
            auto& treelet     = p_Treelets[i];

            while (!stack.empty())
            {
                size_t nodeID = stack.top();
                Node& node    = treelet.GetNode(nodeID);
                stack.pop();

                if (node.Bounds.GetHalfArea() < threshold || node.IsLeaf())
                    prunedRoots.emplace_back(i, nodeID);
                else
                {
                    stack.push((size_t)node.Idx.FirstID() + 0);
                    stack.push((size_t)node.Idx.FirstID() + 1);
                }
            }
        }

        // Extract the BVHs rooted at the previously computed indices
        std::vector<Tree> prunedTrees(prunedRoots.size());
        Execute::ForEach(0, prunedRoots.size(),
        [&](size_t begin, size_t end)
        {
            for (size_t i = begin; i < end; ++i)
            {
                if (prunedRoots[i].second == 0)
                    prunedTrees[i] = std::move(p_Treelets[prunedRoots[i].first]);
                else
                    prunedTrees[i] = p_Treelets[prunedRoots[i].first].ExtractTree(prunedRoots[i].second);
            }
        });

        return prunedTrees;
    }

    Tree ParallelBuilder::BuildTopTree(std::vector<Tree>& p_Treelets)
    {
        KTN_PROFILE_FUNCTION();

        // Build a Tree using the treelets as leaves
        std::vector<BoundingBox> boxes(p_Treelets.size());
        std::vector<glm::vec3>   centers(p_Treelets.size());
        for (size_t i = 0; i < p_Treelets.size(); ++i)
        {
            boxes[i]   = p_Treelets[i].GetRoot().Bounds;
            centers[i] = boxes[i].GetCenter();
        }

        SAHBuilderConfig config = m_Config.SAHConfig;
        config.MaxLeafSize        = config.MinLeafSize = 1;

        Tree tree;
        if (m_Config.BuildQuality != Quality::Low)
            tree                  = SweepSAHBuilder::BuildTree(boxes, centers, config);
        else
            tree                  = BinnedSAHBuilder<8>::BuildTree(boxes, centers, config);
        auto& treeNodes           = tree.GetNodes();
        auto& treePrimIDs         = tree.GetPrimitiveIDs();

        // Compute the offsets to apply to primitive and node indices
        std::vector<size_t> nodeOffsets(p_Treelets.size());
        std::vector<size_t> primOffsets(p_Treelets.size());

        size_t nodeCount   = treeNodes.size();
        size_t primCount   = 0;

        for (size_t i = 0; i < p_Treelets.size(); ++i)
        {
            nodeOffsets[i] = nodeCount - 1; // Skip root node
            primOffsets[i] = primCount;
            nodeCount     += p_Treelets[i].GetNodes().size() - 1;
            primCount     += p_Treelets[i].GetPrimitiveIDs().size();
        }

        auto CopyNodeFn = [&](size_t p_I, Node& p_DestNode, const Node& p_SrcNode)
        {
            p_DestNode = p_SrcNode;
            p_DestNode.Idx.SetFirstID(p_DestNode.Idx.FirstID() +
                (p_SrcNode.IsLeaf() ? primOffsets[p_I] : nodeOffsets[p_I]));
        };

        // Make the leaves of the top Tree point to the right internal nodes
        for (auto& node : treeNodes)
        {
            if (!node.IsLeaf())
                continue;

            KTN_CORE_ASSERT(node.Idx.PrimCount() == 1);

            size_t treeID = tree.GetPrimID(node.Idx.FirstID());
            CopyNodeFn(treeID, node, p_Treelets[treeID].GetRoot());
        }

        treeNodes.resize(nodeCount);
        treePrimIDs.resize(primCount);

        Execute::ForEach(0, p_Treelets.size(),
        [&](size_t p_Begin, size_t p_End)
        {
            for (size_t i = p_Begin; i < p_End; ++i)
            {
                auto& treelet = p_Treelets[i];
                auto& nodes   = treelet.GetNodes();
                auto& primIDs = treelet.GetPrimitiveIDs();

                for (size_t j = 1; j < nodes.size(); ++j)
                    CopyNodeFn(i, treeNodes[nodeOffsets[i] + j], nodes[j]);

                std::copy(primIDs.begin(), primIDs.end(), treePrimIDs.begin() + primOffsets[i]);
            }
        }, m_Config.ParallelThreshold);

        return tree;
    }

} // namespace KTN::Math::BVH
