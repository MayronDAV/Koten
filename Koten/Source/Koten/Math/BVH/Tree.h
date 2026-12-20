#pragma once
#include "Koten/Core/Base.h"
#include "Koten/Core/Assert.h"
#include "Koten/Core/Definitions.h"
#include "Koten/Math/BoundingBox.h"
#include "Koten/Math/Ray.h"
#include "Defs.h"

#include "Index.h"
#include "Node.h"

// lib
#include <glm/glm.hpp>

// std
#include <vector>
#include <functional>
#include <stack>



namespace KTN::Math::BVH
{
    using LeafFn  = std::function<bool(size_t p_Begin, size_t p_End)>; 
    using InnerFn = std::function<InnerNodeIntersection(const Node& p_Left, const Node& p_Right)>;

    /**
    * @brief Just the data structure, a builder needs to be called to properly build it
    *
    * @param Nodes list of nodes (each node can be an inner or leaf node, but only leaf nodes contain primitives)
    * @param PrimitiveIDs list of primitive IDs (the actual primitive is up to you to keep), built so that groups of primitives
    * from a leaf stay together (between FirstID() and FirstID() + PrimCount())
    **/
    class KTN_API Tree
    {
        public:
            Tree()                  = default;
            Tree(const Tree&)       = default;
            Tree(Tree&&)            = default;
            ~Tree()                 = default;

            // @return true if `Nodes` or `PrimIDs` is empty, otherwise is false.
            _ALWAYS_INLINE_ bool                       Empty()                      const { return m_Nodes.empty() || m_PrimIDs.empty(); }
            // @return true if `p_Index` is less than the size of `Nodes`, otherwise is false.
            _ALWAYS_INLINE_ bool                       ContainsNode(size_t p_Index) const { return p_Index < m_Nodes.size();    }
            // @return true if `p_Index` is less than the size of `PrimIDs`, otherwise is false.
            _ALWAYS_INLINE_ bool                       ContainsPrim(size_t p_Index) const { return p_Index < m_PrimIDs.size();  }

            // @return the root node of this Tree.
            _ALWAYS_INLINE_ Node&                      GetRoot()                          { return m_Nodes[0];         }
            _ALWAYS_INLINE_ const Node&                GetRoot()                    const { return m_Nodes[0];         }
            _ALWAYS_INLINE_ const Node&                GetNode(size_t p_Index)      const { return m_Nodes[p_Index];   }
            _ALWAYS_INLINE_ size_t                     GetPrimID(size_t p_Index)    const { return m_PrimIDs[p_Index]; }
            _ALWAYS_INLINE_ Node&                      GetNode(size_t p_Index)            { return m_Nodes[p_Index];   }
            _ALWAYS_INLINE_ const std::vector<Node>&   GetNodes()                   const { return m_Nodes;            }
            _ALWAYS_INLINE_ const std::vector<size_t>& GetPrimitiveIDs()            const { return m_PrimIDs;          }
            _ALWAYS_INLINE_ std::vector<Node>&         GetNodes()                         { return m_Nodes;            }
            _ALWAYS_INLINE_ std::vector<size_t>&       GetPrimitiveIDs()                  { return m_PrimIDs;          }

            /**
            * @brief Extracts the Tree rooted at the given node index.
            * @param p_RootID node index.
            * @return the new Tree rooted at `p_RootID`.
            **/
            [[nodiscard]] _ALWAYS_INLINE_ Tree ExtractTree(size_t p_RootID) const
            {
                KTN_PROFILE_FUNCTION();
                KTN_CORE_ASSERT(p_RootID != 0);

                Tree tree;
                tree.m_Nodes.emplace_back();

                std::stack<std::pair<size_t, size_t>> stack;
                stack.emplace(p_RootID, 0);
                while (!stack.empty())
                {
                    auto [srcId, destId] = stack.top();
                    stack.pop();

                    const auto& srcNode  = m_Nodes[srcId];
                    auto& destNode       = tree.m_Nodes[destId];
                    destNode             = srcNode;

                    if (srcNode.IsLeaf())
                    {
                        destNode.Idx.SetFirstID(tree.m_PrimIDs.size());
                        std::copy_n(m_PrimIDs.begin() + srcNode.Idx.FirstID(), srcNode.Idx.PrimCount(), std::back_inserter(tree.m_PrimIDs));
                    }
                    else
                    {
                        destNode.Idx.SetFirstID(tree.m_Nodes.size());
                        stack.emplace(srcNode.Idx.FirstID() + 0, tree.m_Nodes.size() + 0); // LeftSibling
                        stack.emplace(srcNode.Idx.FirstID() + 1, tree.m_Nodes.size() + 1); // RightSibling

                        tree.m_Nodes.emplace_back();
                        tree.m_Nodes.emplace_back();
                    }
                }

                return tree;
            }

            /**
            * @brief Traverses the Tree starting from the given index `p_Start` using the provided stack.
            * Every leaf encountered on the way is processed using the given `LeafFn` function, and every pair of
            * nodes is processed with the function in `InnerFn`, which returns a `InnerNodeIntersection`
            * 
            * @tparam IsAnyHit if there's any hit, it returns and stops the traversal.
            * @tparam Stack structure used to traverse the Tree (used only inside the traverse function), needs to have push, empty, top and pop functions.
            **/
            template <bool IsAnyHit = false, typename Stack>
            _FORCE_INLINE_ void TraverseTopDown(Index p_Start, Stack& p_Stack, LeafFn&& p_LeafFn, InnerFn&& p_InnerFn) const
            {
                KTN_PROFILE_FUNCTION();

                p_Stack.push(p_Start);
            restart:
                while (!p_Stack.empty())
                {
                    Index top = p_Stack.top();
                    p_Stack.pop();

                    while (top.PrimCount() == 0)
                    {
                        auto& left                   = m_Nodes[(size_t)top.FirstID()];
                        auto& right                  = m_Nodes[(size_t)top.FirstID() + 1];
                        InnerNodeIntersection result = p_InnerFn(left, right);

                        if (result.HitLeft)
                        {
                            auto nearIdx    = left.Idx;
                            if (result.HitRight)
                            {
                                auto farIdx = right.Idx;
                                if (result.ShouldSwap)
                                    std::swap(nearIdx, farIdx);

                                p_Stack.push(farIdx);
                            }

                            top             = nearIdx;
                        }
                        else if (result.HitRight)
                            top             = right.Idx;
                        else [[unlikely]]
                            goto restart;
                    }

                    [[maybe_unused]] bool wasHit = p_LeafFn(top.FirstID(), (size_t)top.FirstID() + top.PrimCount());
                    if constexpr (IsAnyHit)
                    {
                        if (wasHit) return;
                    }
                }
            }

            /**
            * @brief Traverses this BVH from the bottom to the top, using the given function objects to process
            * leaves and inner nodes.
            * 
            * @tparam LeafNodefn function to be used on each leaf node, it receives the `Node`. [&](Node& or const Node&) {}
            * @tparam InnerNodefn function to be used on each inner node, it receives the `Node`. [&](Node& or const Node&) {}
            **/
            template <typename LeafNodefn, typename InnerNodefn>
            _FORCE_INLINE_ void TraverseBottomUp(LeafNodefn&& p_LeafFn = {}, InnerNodefn&& p_InnerFn = {})
            {
                KTN_PROFILE_FUNCTION();

                std::vector<size_t> parents(m_Nodes.size(), 0);

                for (size_t i = 0; i < m_Nodes.size(); ++i)
                {
                    if (m_Nodes[i].IsLeaf())
                        continue;

                    parents[(size_t)m_Nodes[i].Idx.FirstID() + 0] = i;
                    parents[(size_t)m_Nodes[i].Idx.FirstID() + 1] = i;
                }

                std::vector<bool> seen(m_Nodes.size(), false);
                for (size_t i = m_Nodes.size(); i-- > 0;)
                {
                    if (!m_Nodes[i].IsLeaf())
                        continue;

                    p_LeafFn(m_Nodes[i]);
                    seen[i]        = true;
                    for (size_t j = parents[i];; j = parents[j])
                    {
                        auto& node = m_Nodes[j];
                        if (seen[j] || !seen[(size_t)node.Idx.FirstID() + 0] || !seen[(size_t)node.Idx.FirstID() + 1])
                            break;

                        p_InnerFn(m_Nodes[j]);
                        seen[j]    = true;
                    }
                }
            }

            /**
            * @brief Refits the Tree, using the given function object to recompute the bounding box of the leaves.
            *
            * @tparam LeafNodefn function to be used on each leaf node, it receives the `Node`. [&](Node& or const Node&) {}
            **/
            template <typename LeafNodefn>
            _FORCE_INLINE_ void Refit(LeafNodefn&& p_LeafFn)
            {
                KTN_PROFILE_FUNCTION();

                TraverseBottomUp(p_LeafFn, [&](Node& p_Node)
                {
                    const auto& left  = m_Nodes[(size_t)p_Node.Idx.FirstID() + 0];
                    const auto& right = m_Nodes[(size_t)p_Node.Idx.FirstID() + 1];
                    p_Node.Bounds.Merge(left.Bounds);
                    p_Node.Bounds.Merge(right.Bounds);
                });
            }

            /**
            * @brief Intersects the Tree with a single ray, using the given function to intersect the contents of a leaf.
            * The algorithm starts at the node index `p_Start` and uses the given stack object.
            * When `IsAnyHit` is true, the function stops at the first intersection (useful for shadow
            * rays), otherwise it finds the closest intersection. When `IsRobust` is true, a slower but
            * numerically robust ray-box test is used, otherwise a fast, but less precise test is used.
            * 
            * @param p_Ray ray to be used
            * @param p_Start the given node index to be used as root
            * @tparam IsAnyHit if there's any hit, it returns and stops the traversal.
            * @tparam Stack structure used to traverse the Tree, needs to have push, empty, top and pop functions.
            **/
            template <bool IsAnyHit = false, bool IsRobust = false, typename Stack>
            _FORCE_INLINE_ void Intersect(const Ray& p_Ray, Index p_Start, Stack& p_Stack, LeafFn&& p_LeafFn, InnerFn&& p_InnerFn = {}) const
            {
                KTN_PROFILE_FUNCTION();

                auto invDir     = p_Ray.GetInvDir<!IsRobust>();
                auto invOrg     = -invDir * p_Ray.Origin();
                auto invDirPad  = p_Ray.PadInvDir(invDir);

                TraverseTopDown<IsAnyHit>(p_Start, p_Stack, std::move(p_LeafFn), [&](const Node& p_Left, const Node& p_Right)
                {
                    if (p_InnerFn)
                    {
                       [[maybe_unused]] auto intr = p_InnerFn(p_Left, p_Right);
                    }

                    IntersectionResult intrLeft, intrRight;
                    if constexpr (IsRobust)
                    {
                        intrLeft  = p_Left.IntersectRobust (p_Ray, invDir, invDirPad);
                        intrRight = p_Right.IntersectRobust(p_Ray, invDir, invDirPad);
                    }
                    else
                    {
                        intrLeft  = p_Left.IntersectFast (p_Ray, invDir, invOrg);
                        intrRight = p_Right.IntersectFast(p_Ray, invDir, invOrg);
                    }

                    return InnerNodeIntersection{
                        .HitLeft    = intrLeft.TMin  <= intrLeft.TMax,
                        .HitRight   = intrRight.TMin <= intrRight.TMax,
                        .ShouldSwap = !IsAnyHit && intrLeft.TMin > intrRight.TMax
                    };
                });
            }

            /**
            * @brief Traverses the Tree using the provided `FrustumQuery`, the algorithm starts at the node index
            * `p_Start` and uses the provided stack object to return the `Index` of the PrimIDs within the Planes.
            *
            * @param p_Ray ray to be used
            * @param p_Start the given node index to be used as root
            * @tparam Stack structure used to traverse the Tree, needs to have push, empty, top and pop functions.
            * @tparam IntersectsFn Function to test if a primitive is inside the Frustum. bool(size_t p_Index)
            **/
            template <typename Stack, typename IntersectsFn>
            _FORCE_INLINE_ void Intersect(const FrustumQuery& p_Frustum, Index p_Start, Stack& p_Stack, IntersectsFn&& p_InterFn, InnerFn&& p_InnerFn = {}) const
            {
                KTN_PROFILE_FUNCTION();

                if (Empty())
                    return;

                auto emitVisiblePrimitives = [&](size_t p_Begin, size_t p_End)
                {
                    Index visibleRange;
                    size_t lastPrimitive = UINT64_MAX;
                    for (size_t primitiveIndex = p_Begin; primitiveIndex < p_End; ++primitiveIndex)
                    {
                        if (!p_InterFn(primitiveIndex))
                            continue;

                        if (lastPrimitive == UINT64_MAX)
                            visibleRange = Index::MakeLeaf(primitiveIndex, 1);
                        else if (lastPrimitive + 1 == primitiveIndex)
                            visibleRange.SetPrimCount(static_cast<size_t>(visibleRange.PrimCount()) + 1);
                        else
                        {
                            p_Stack.push(visibleRange);
                            visibleRange = Index::MakeLeaf(primitiveIndex, 1);
                        }
                        lastPrimitive = primitiveIndex;
                    }

                    if (lastPrimitive != UINT64_MAX)
                        p_Stack.push(visibleRange);
                };

                uint32_t rootPlaneMask = p_Frustum.PlaneMask;
                const Node& root       = GetRoot();

                if (!root.Intersect(p_Frustum, rootPlaneMask))
                    return;

                if (p_Start.IsLeaf())
                {
                    emitVisiblePrimitives(p_Start.FirstID(), p_Start.FirstID() + p_Start.PrimCount());
                    return;
                }

                struct WorkItem
                {
                    size_t NodeID;
                    uint32_t PlaneMask;
                };
                std::stack<WorkItem> nodesToProcess;

                auto processChildren = [&](size_t p_FirstChild, uint32_t p_ParentPlaneMask)
                {
                    const Node& left  = GetNode(p_FirstChild);
                    const Node& right = GetNode(p_FirstChild + 1);

                    InnerNodeIntersection childFilter{
                        .HitLeft      = true,
                        .HitRight     = true,
                        .ShouldSwap   = false
                    };
                    if (p_InnerFn)
                        childFilter = p_InnerFn(left, right);

                    uint32_t leftPlaneMask  = p_ParentPlaneMask;
                    uint32_t rightPlaneMask = p_ParentPlaneMask;
                    const bool hitLeft      = childFilter.HitLeft  && left.Intersect(p_Frustum, leftPlaneMask);
                    const bool hitRight     = childFilter.HitRight && right.Intersect(p_Frustum, rightPlaneMask);

                    auto processChild = [&](const Node& p_Child, size_t p_NodeID, uint32_t p_PlaneMask)
                    {
                        if (p_Child.IsLeaf())
                            emitVisiblePrimitives(p_Child.Idx.FirstID(), p_Child.Idx.FirstID() + p_Child.Idx.PrimCount());
                        else
                            nodesToProcess.push({ p_NodeID, p_PlaneMask });
                    };

                    if (childFilter.ShouldSwap)
                    {
                        if (hitLeft)  processChild(left,  p_FirstChild + 0, leftPlaneMask );
                        if (hitRight) processChild(right, p_FirstChild + 1, rightPlaneMask);
                    }
                    else
                    {
                        if (hitRight) processChild(right, p_FirstChild + 1, rightPlaneMask);
                        if (hitLeft)  processChild(left,  p_FirstChild + 0, leftPlaneMask );
                    }
                };

                processChildren(p_Start.FirstID(), rootPlaneMask);
                while (!nodesToProcess.empty())
                {
                    const WorkItem item = nodesToProcess.top();
                    nodesToProcess.pop();
                    processChildren(GetNode(item.NodeID).Idx.FirstID(), item.PlaneMask);
                }
            }


            // @return if the node located at the given index is the left child of its parent.
            _ALWAYS_INLINE_ static constexpr bool IsLeftSibling(size_t p_NodeID) { return p_NodeID % 2 == 1; }

            // @return the index of a node's sibling (right or left sibling)
            _ALWAYS_INLINE_ static constexpr size_t GetSiblingID(size_t p_NodeID) { return IsLeftSibling(p_NodeID) ? p_NodeID + 1 : p_NodeID - 1; }

            // @return the index of the left sibling of the node. This basically returns the given index
            // unchanged if the node is the left sibling, or the index of the other sibling otherwise.
            _ALWAYS_INLINE_ static constexpr size_t GetLeftSiblingID(size_t p_NodeID) { return IsLeftSibling(p_NodeID) ? p_NodeID : p_NodeID - 1; }

            // @return the index of the right sibling of the node. This basically returns the given index
            // unchanged if the node is the right sibling, or the index of the other sibling otherwise.
            _ALWAYS_INLINE_ static constexpr size_t GetRightSiblingID(size_t p_NodeID) { return IsLeftSibling(p_NodeID) ? p_NodeID + 1 : p_NodeID; }

            Tree& operator =(Tree&&)            = default;
            bool operator ==(const Tree&) const = default;
            bool operator !=(const Tree&) const = default;

        private:
            std::vector<Node> m_Nodes;
            std::vector<size_t> m_PrimIDs;
    };


} // namespace KTN::Math::BVH