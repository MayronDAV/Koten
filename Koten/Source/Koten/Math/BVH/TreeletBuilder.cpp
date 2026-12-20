#include "ktnpch.h"
#include "TreeletBuilder.h"
#include "Koten/Core/Execute.h"
#include "Koten/Math/BoundingBox.h"
#include "TreeOptimizer.h"
#include "Builders/BinnedSAHBuilder.h"
#include "Builders/SweepSAHBuilder.h"

// lib
#include <glm/glm.hpp>



namespace KTN::Math::BVH
{

    Tree TreeletBuilder::Build(std::span<const Tree> p_Treelets, BuildQuality p_Quality)
    {
        KTN_PROFILE_FUNCTION();

        if (p_Treelets.empty())
            return {};

        // Build a Tree using the treelets as leaves
        std::vector<BoundingBox> boxes(p_Treelets.size());
        std::vector<glm::vec3>   centers(p_Treelets.size());
        for (size_t i = 0; i < p_Treelets.size(); ++i)
        {
            boxes[i]    = p_Treelets[i].GetRoot().Bounds;
            centers[i]  = boxes[i].GetCenter();
        }

        SAHBuilder::Config config = {};
        config.MaxLeafSize = config.MinLeafSize = 1;

        Tree tree         = p_Quality == BuildQuality::Low ? BinnedSAHBuilder<8>::BuildTree(boxes, centers, config)  : SweepSAHBuilder::BuildTree(boxes, centers, config);
        auto& treeNodes   = tree.GetNodes();
        auto& treePrimIDs = tree.GetPrimitiveIDs();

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

        for (size_t i = 0; i < p_Treelets.size(); ++i)
        {
            auto& treelet = p_Treelets[i];
            auto& nodes   = treelet.GetNodes();
            auto& primIDs = treelet.GetPrimitiveIDs();

            for (size_t nodeID = 1; nodeID < nodes.size(); ++nodeID)
                CopyNodeFn(i, treeNodes[nodeOffsets[i] + nodeID], nodes[nodeID]);

            for (size_t primID = 0; primID < primIDs.size(); ++primID)
                treePrimIDs[primOffsets[i] + primID] = primOffsets[i] + primIDs[primID];
        }

        if (p_Quality == BuildQuality::High)
            TreeOptimizer::Optimize(tree);

        return tree;
    }
}
