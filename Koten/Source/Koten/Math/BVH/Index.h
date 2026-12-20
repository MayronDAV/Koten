#pragma once
#include "Koten/Core/Base.h"
#include "Koten/Core/Assert.h"



namespace KTN::Math::BVH
{

    /**
    * @brief Packed index data structure. This index can either refer to a range of primitives for a
    * leaf, or to the children of a `Node`. In either case, the index corresponds to a contiguous
    * range.
    * 
    * @details
    * - For leaves, primitives in a BVH node should be accessed via:
    * 
    *       size_t begin  = idx.FirstID();
    *       size_t end    = begin + idx.PrimCount();
    *       for (size_t i = begin; i < end; ++i)
    *       {
    *           size_t primID = tree.GetPrimID(i);
    *           // ...
    *       }
    * 
    * - For inner nodes, children should be accessed via:
    * 
    *       auto& leftChild  = tree.GetNode[idx.FirstID() + 0];
    *       auto& rightChild = tree.GetNode[idx.FirstID() + 1];
    *
    **/
    class KTN_API Index
    {
        public:
            Index() = default;
            explicit Index(uint32_t p_Value) : m_Value(p_Value) {}
            ~Index() = default;

            inline static constexpr size_t   Bits          = 32ULL;
            inline static constexpr size_t   PrimBitsCount = 4ULL;
            inline static constexpr uint32_t MaxPrimCount  = MakeBitmask<uint32_t>(PrimBitsCount);
            inline static constexpr uint32_t MaxFirstID    = MakeBitmask<uint32_t>(Bits - PrimBitsCount);

            _ALWAYS_INLINE_ uint32_t Value()     const { return m_Value;                  }
            _ALWAYS_INLINE_ uint32_t FirstID()   const { return m_Value >> PrimBitsCount; }
            _ALWAYS_INLINE_ uint32_t PrimCount() const { return m_Value & MaxPrimCount;   }
            _ALWAYS_INLINE_ bool     IsLeaf()    const { return PrimCount() != 0;         }
            _ALWAYS_INLINE_ bool     IsInner()   const { return !IsLeaf();                }

            _ALWAYS_INLINE_ void     SetFirstID(size_t p_FirstID)
            {
                *this = Index{ p_FirstID, static_cast<size_t>(PrimCount()) };
            }

            _ALWAYS_INLINE_ void     SetPrimCount(size_t p_PrimCount)
            {
                *this = Index{ static_cast<size_t>(FirstID()), p_PrimCount };
            }

            _ALWAYS_INLINE_ static Index MakeLeaf(size_t p_FirstID, size_t p_PrimCount)
            {
                KTN_CORE_ASSERT(p_PrimCount != 0);
                return Index{ p_FirstID, p_PrimCount };
            }

            _ALWAYS_INLINE_ static Index MakeInner(size_t p_FirstChild)
            {
                return Index{ p_FirstChild, 0 };
            }

            bool operator ==(const Index&) const = default;
            bool operator !=(const Index&) const = default;

        private:
            uint32_t m_Value;

            explicit Index(size_t p_FirstID, size_t p_PrimCount)
                : Index((static_cast<uint32_t>(p_FirstID) << PrimBitsCount) | (static_cast<uint32_t>(p_PrimCount) & MaxPrimCount))
            {
                KTN_CORE_ASSERT(p_FirstID <= static_cast<size_t>(MaxFirstID));
                KTN_CORE_ASSERT(p_PrimCount <= static_cast<size_t>(MaxPrimCount));
            }
    };

} // namespace KTN::Math::BVH