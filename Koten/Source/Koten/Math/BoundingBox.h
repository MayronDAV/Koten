#pragma once
#include "Koten/Core/Base.h"

// lib
#include <glm/glm.hpp>



namespace KTN::Math
{
    class KTN_API BoundingSphere;

    class KTN_API BoundingBox
    {
        public:
            BoundingBox() : BoundingBox(MakeEmpty()) {};
            BoundingBox(const glm::vec3& p_Min, const glm::vec3& p_Max) : m_Min(p_Min), m_Max(p_Max) {}
            BoundingBox(const BoundingBox& p_Other) : m_Min(p_Other.m_Min), m_Max(p_Other.m_Max) {}
            BoundingBox(const glm::vec3* p_Points, uint32_t p_Count) { Merge(p_Points, p_Count); }
            BoundingBox(const BoundingSphere& p_Sphere) { Merge(p_Sphere); }
            BoundingBox(const glm::mat4& p_Transform);
            ~BoundingBox() = default;

            _FORCE_INLINE_ bool Contains(const BoundingBox& p_Box) const;

            _FORCE_INLINE_ bool IsInside(const BoundingBox& p_Box) const;
            _FORCE_INLINE_ bool IsInside(const glm::vec3& p_Point) const;

            _FORCE_INLINE_ void Merge(const BoundingBox& p_Other);
            _FORCE_INLINE_ void Merge(const BoundingSphere& p_Sphere);
            _FORCE_INLINE_ void Merge(const glm::vec3& p_Point);
            _FORCE_INLINE_ void Merge(const glm::vec3* p_Points, uint32_t p_Count);

            template<typename... Args>
            [[nodiscard]] _FORCE_INLINE_ BoundingBox Merged(Args&&... p_Args)
            {
                BoundingBox box(*this);
                box.Merge(std::forward<Args>(p_Args)...);
                return box;
            }

            _FORCE_INLINE_  void Transform(const glm::mat4& p_Transform);
            [[nodiscard]] _FORCE_INLINE_ BoundingBox Transformed(const glm::mat4& p_Transform) const;

            _ALWAYS_INLINE_ void SetMin(const glm::vec3& p_Min)                      { m_Min = p_Min;                }
            _ALWAYS_INLINE_ void SetMax(const glm::vec3& p_Max)                      { m_Max = p_Max;                }
            _ALWAYS_INLINE_ void Set(const glm::vec3& p_Min, const glm::vec3& p_Max) { m_Min = p_Min; m_Max = p_Max; }

            _ALWAYS_INLINE_ glm::vec3 GetSize()    const { return m_Max - m_Min;          }
            _ALWAYS_INLINE_ glm::vec3 GetCenter()  const { return (m_Max + m_Min) * 0.5f; }
            _ALWAYS_INLINE_ glm::vec3 GetMin()     const { return m_Min;                  }
            _ALWAYS_INLINE_ glm::vec3 GetMax()     const { return m_Max;                  }
            _ALWAYS_INLINE_ glm::vec3 GetExtents() const { return m_Max - m_Min;          }
            _ALWAYS_INLINE_ float GetHalfArea()    const
            {
                const auto size = glm::max(GetSize(), glm::vec3(0.0f));
                return (size.x + size.y) * size.z + size.x * size.y;
            }
            _ALWAYS_INLINE_ float GetSurfaceArea() const { return 2.0f * GetHalfArea(); }

            _FORCE_INLINE_  void ExtendToCube();

            _ALWAYS_INLINE_ bool IsCube() const { return m_Min.z != 0.0f || m_Max.z != 0.0f; }

            _ALWAYS_INLINE_ bool IsValid() const
            {
                return m_Min.x <= m_Max.x && m_Min.y <= m_Max.y && m_Min.z <= m_Max.z;
            }

            _ALWAYS_INLINE_ BoundingBox& operator=(const BoundingBox& p_Other);
            _ALWAYS_INLINE_ bool operator==(const BoundingBox& p_Other) const { return p_Other.m_Min == m_Min && p_Other.m_Max == m_Max; }
            _ALWAYS_INLINE_ bool operator!=(const BoundingBox& p_Other) const { return !(*this == p_Other); }

            _ALWAYS_INLINE_ static BoundingBox Union(const BoundingBox& p_A, const BoundingBox& p_B)
            {
                BoundingBox result(p_A);
                result.Merge(p_B);
                return result;
            }

            _ALWAYS_INLINE_ static BoundingBox MakeEmpty()
            {
                return {
                    glm::vec3(+std::numeric_limits<float>::max()),
                    glm::vec3(-std::numeric_limits<float>::max())
                };
            }

        private:
            glm::vec3 m_Min{ 0.0f };
            glm::vec3 m_Max{ 0.0f };
    };

} // namespace KTN::Math