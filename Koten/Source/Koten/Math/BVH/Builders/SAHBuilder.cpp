#include "ktnpch.h"
#include "SAHBuilder.h"

#include "Koten/Math/BVH/Index.h"



namespace KTN::Math::BVH
{
    Tree SAHBuilder::Build()
    {
        KTN_PROFILE_FUNCTION();

        const auto primCount = m_Boxes.size();

        Tree tree;
        auto& nodes          = tree.GetNodes();

        nodes.reserve((2 * primCount) / m_Config.MinLeafSize);
        nodes.emplace_back();
        nodes.back().Bounds  = ComputeBBox(0, primCount);

        std::stack<WorkItem> stack;
        stack.push(WorkItem{ 0, 0, primCount });

        while (!stack.empty())
        {
            auto item                = stack.top();
            stack.pop();

            auto& node               = nodes[item.NodeID];
            if (item.Size() > m_Config.MinLeafSize)
            {
                if (auto splitPos    = TrySplit(node.Bounds, item.Begin, item.End))
                {
                    auto firstChild  = nodes.size();
                    node.Idx         = Index::MakeInner(firstChild);

                    nodes.resize(firstChild + 2);

                    auto firstBBox   = ComputeBBox(item.Begin, *splitPos);
                    auto secondBBox  = ComputeBBox(*splitPos, item.End);
                    auto firstRange  = std::make_pair(item.Begin, *splitPos);
                    auto secondRange = std::make_pair(*splitPos, item.End);

                    if (firstBBox.GetHalfArea() < secondBBox.GetHalfArea())
                    {
                        std::swap(firstBBox,  secondBBox);
                        std::swap(firstRange, secondRange);
                    }

                    auto firstItem               = WorkItem{ firstChild + 0, firstRange.first, firstRange.second };
                    auto secondItem              = WorkItem{ firstChild + 1, secondRange.first, secondRange.second };
                    nodes[firstChild + 0].Bounds = firstBBox;
                    nodes[firstChild + 1].Bounds = secondBBox;

                    // Process the largest child item first, in order to minimize the stack size.
                    if (firstItem.Size() < secondItem.Size())
                        std::swap(firstItem, secondItem);

                    stack.push(firstItem);
                    stack.push(secondItem);
                    continue;
                }
            }

            node.Idx = Index::MakeLeaf(item.Begin, item.Size());
        }

        tree.GetPrimitiveIDs() = std::move(GetPrimIDs());
        nodes.shrink_to_fit();
        return tree;
    }

    _ALWAYS_INLINE_ BoundingBox SAHBuilder::ComputeBBox(size_t p_Begin, size_t p_End) const
    {
        KTN_PROFILE_FUNCTION_LOW();

        const auto& primIDs = GetPrimIDs();
        auto bbox           = BoundingBox::MakeEmpty();
        for (size_t i = p_Begin; i < p_End; ++i)
            bbox.Merge(m_Boxes[primIDs[i]]);

        return bbox;
    }


} // namespace KTN::Math::BVH
