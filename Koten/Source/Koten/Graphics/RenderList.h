#pragma once
#include "Koten/Core/Base.h"
#include "Koten/Graphics/Texture.h"
#include "Koten/Graphics/DFFont.h"
#include "Koten/Math/BoundingSphere.h"
#include "Koten/Math/BoundingBox.h"

// lib
#include <glm/glm.hpp>

// std
#include <atomic>
#include <vector>
#include <variant>



namespace KTN
{
    using PickingID = uint32_t;
    inline constexpr PickingID INVALID_PICKING_ID = 0;

    struct SpriteCommand
    {
        Ref<Texture2D> Texture = nullptr;
        glm::vec4      Color   = { 1.0f, 1.0f, 1.0f, 1.0f };
        RenderType2D   Type    = RenderType2D::Quad;

        // Circle

        float Thickness        = 1.0f;
        float Fade             = 0.005f; // 0.0f = no fade, 1.0f = full fade

        // UV Options

        bool UseDirectUVs      = false;
        glm::vec4 UV           = { 0.0f, 0.0f, 1.0f, 1.0f };

        glm::vec2 Size         = { 0.0f, 0.0f };
        // [true] if you want to pass the tile coord as a multiplier of the tile size
        // [false] if you want to pass the actual coord directly
        bool BySize            = true;
        glm::vec2 Offset       = { 0.0f, 0.0f };
        glm::vec2 Scale        = { 1.0f, 1.0f };
    };

    struct LineCommand
    {
        bool      Primitive  = true;
        float     Width      = 1.0f;
        glm::vec4 Color      = { 1.0f, 1.0f, 1.0f, 1.0f };
        glm::vec3 Start      = { 0.0f, 0.0f, 0.0f };
        glm::vec3 End        = { 1.0f, 0.0f, 0.0f };

        LineCommand()        = default;
        ~LineCommand()       = default;
    };

    struct TextCommand
    {
        Ref<DFFont> Font        = nullptr;
        std::string Text        = "";

        glm::vec4   Color       = { 1.0f, 1.0f, 1.0f, 1.0f };
        glm::vec4   BgColor     = { 0.0f, 0.0f, 0.0f, 0.0f };
        glm::vec4   CharBgColor = { 0.0f, 0.0f, 0.0f, 0.0f };

        bool        DrawBg      = false;
        float       LineSpacing = 0.0f;
        float       Kerning     = 0.0f;
    };

    struct RenderCommand
    {
        PickingID ID          = INVALID_PICKING_ID;
        glm::mat4 Transform   = { 1.0f };
        bool Changed          = false;
        uint64_t WorldBodyID  = UINT64_MAX;
        glm::mat4 BodyLocalTransform = { 1.0f };
        glm::vec2 BodyInitialShapeSize = { 1.0f, 1.0f };

        std::variant<std::monostate, Math::BoundingBox, Math::BoundingSphere> Bounds;

        std::variant<LineCommand, TextCommand, SpriteCommand> Command;
    };

    namespace RenderListDetail
    {
        _ALWAYS_INLINE_ bool Equal(const glm::vec2& p_Left, const glm::vec2& p_Right) { return glm::all(glm::equal(p_Left, p_Right)); }
        _ALWAYS_INLINE_ bool Equal(const glm::vec3& p_Left, const glm::vec3& p_Right) { return glm::all(glm::equal(p_Left, p_Right)); }
        _ALWAYS_INLINE_ bool Equal(const glm::vec4& p_Left, const glm::vec4& p_Right) { return glm::all(glm::equal(p_Left, p_Right)); }

        _ALWAYS_INLINE_ bool Equal(const glm::mat4& p_Left, const glm::mat4& p_Right)
        {
            for (glm::length_t column = 0; column < p_Left.length(); ++column)
                if (!Equal(p_Left[column], p_Right[column]))
                    return false;
            return true;
        }

        _ALWAYS_INLINE_ bool Equal(const RenderCommand& p_Left, const RenderCommand& p_Right)
        {
            if (p_Left.ID != p_Right.ID || p_Left.WorldBodyID != p_Right.WorldBodyID || !Equal(p_Left.Transform, p_Right.Transform) ||
                !Equal(p_Left.BodyLocalTransform, p_Right.BodyLocalTransform) || !Equal(p_Left.BodyInitialShapeSize, p_Right.BodyInitialShapeSize) ||
                p_Left.Bounds.index() != p_Right.Bounds.index() || p_Left.Command.index() != p_Right.Command.index())
                return false;

            if (auto* leftBox = std::get_if<Math::BoundingBox>(&p_Left.Bounds))
            {
                if (*leftBox != std::get<Math::BoundingBox>(p_Right.Bounds))
                    return false;
            }
            else if (auto* leftSphere = std::get_if<Math::BoundingSphere>(&p_Left.Bounds))
            {
                const auto& rightSphere = std::get<Math::BoundingSphere>(p_Right.Bounds);
                if (!Equal(leftSphere->GetCenter(), rightSphere.GetCenter()) || leftSphere->GetRadius() != rightSphere.GetRadius())
                    return false;
            }

            if (auto* leftLine = std::get_if<LineCommand>(&p_Left.Command))
            {
                const auto& rightLine = std::get<LineCommand>(p_Right.Command);
                return leftLine->Primitive == rightLine.Primitive && leftLine->Width == rightLine.Width && Equal(leftLine->Color, rightLine.Color) && Equal(leftLine->Start, rightLine.Start) && Equal(leftLine->End, rightLine.End);
            }
            if (auto* leftText = std::get_if<TextCommand>(&p_Left.Command))
            {
                const auto& rightText = std::get<TextCommand>(p_Right.Command);
                return leftText->Font == rightText.Font && leftText->Text == rightText.Text && Equal(leftText->Color, rightText.Color) && Equal(leftText->BgColor, rightText.BgColor) &&
                    Equal(leftText->CharBgColor, rightText.CharBgColor) && leftText->DrawBg == rightText.DrawBg && leftText->LineSpacing == rightText.LineSpacing && leftText->Kerning == rightText.Kerning;
            }

            const auto& leftSprite = std::get<SpriteCommand>(p_Left.Command);
            const auto& rightSprite = std::get<SpriteCommand>(p_Right.Command);
            return leftSprite.Texture == rightSprite.Texture && Equal(leftSprite.Color, rightSprite.Color) && leftSprite.Type == rightSprite.Type && leftSprite.Thickness == rightSprite.Thickness &&
                leftSprite.Fade == rightSprite.Fade && leftSprite.UseDirectUVs == rightSprite.UseDirectUVs && Equal(leftSprite.UV, rightSprite.UV) && Equal(leftSprite.Size, rightSprite.Size) &&
                leftSprite.BySize == rightSprite.BySize && Equal(leftSprite.Offset, rightSprite.Offset) && Equal(leftSprite.Scale, rightSprite.Scale);
        }

        _ALWAYS_INLINE_ bool Equal(const std::vector<RenderCommand>& p_Left, const std::vector<RenderCommand>& p_Right)
        {
            if (p_Left.size() != p_Right.size())
                return false;
            for (size_t i = 0; i < p_Left.size(); ++i)
                if (!Equal(p_Left[i], p_Right[i]))
                    return false;
            return true;
        }
    }

    class KTN_API RenderList
    {
        public:
            RenderList() = default;
            RenderList(const RenderList& p_List)                     : m_ID(NextID()), m_Commands(p_List.m_Commands), m_Changed(!m_Commands.empty())            { RebuildWorldBodyCommandIndices(); }
            RenderList(RenderList&& p_List) noexcept                 : m_ID(NextID()), m_Commands(std::move(p_List.m_Commands)), m_Changed(!m_Commands.empty()) { RebuildWorldBodyCommandIndices(); }
            RenderList(const std::vector<RenderCommand>& p_Commands) : m_ID(NextID()), m_Commands(p_Commands), m_Changed(!m_Commands.empty())                   { RebuildWorldBodyCommandIndices(); }
            ~RenderList() = default;

            _ALWAYS_INLINE_ RenderList& operator=(const RenderList& p_List)
            {
                if (this != &p_List)
                    ReplaceCommands(p_List.m_Commands);
                return *this;
            }

            _ALWAYS_INLINE_ RenderList& operator=(RenderList&& p_List) noexcept
            {
                if (this != &p_List)
                    ReplaceCommands(std::move(p_List.m_Commands));
                return *this;
            }

            _ALWAYS_INLINE_ bool ReplaceCommands(std::vector<RenderCommand> p_Commands)
            {
                if (RenderListDetail::Equal(m_Commands, p_Commands))
                {
                    m_Changed = !RenderListDetail::Equal(m_Commands, m_LastSubmittedCommands);
                    return false;
                }

                m_Commands = std::move(p_Commands);
                RebuildWorldBodyCommandIndices();
                m_Changed  = !RenderListDetail::Equal(m_Commands, m_LastSubmittedCommands);
                return true;
            }

            _ALWAYS_INLINE_ void Clear()
            {
                m_Commands.clear();
                m_WorldBodyCommandIndices.clear();
                m_Changed = !RenderListDetail::Equal(m_Commands, m_LastSubmittedCommands);
            }

            _ALWAYS_INLINE_ bool Empty() const { return m_Commands.empty(); }

            _ALWAYS_INLINE_ void Submit(const RenderCommand& p_Command)
            {
                const size_t index = m_Commands.size();
                m_Commands.push_back(p_Command);
                if (p_Command.WorldBodyID != UINT64_MAX)
                    m_WorldBodyCommandIndices.push_back(index);
                MarkChanged();
            }
            _ALWAYS_INLINE_ void Append(const RenderList& p_List)
            {
                if (p_List.Empty())
                    return;
                const size_t firstIndex = m_Commands.size();
                m_Commands.insert(m_Commands.end(), p_List.begin(), p_List.end());
                for (const size_t index : p_List.GetWorldBodyCommandIndices())
                    m_WorldBodyCommandIndices.push_back(firstIndex + index);
                MarkChanged();
            }

            _ALWAYS_INLINE_ const std::vector<RenderCommand>& GetCommands() const        { return m_Commands;                                                                 }
            _ALWAYS_INLINE_ std::vector<RenderCommand>& GetCommandsForPhysicsSync()      { return m_Commands;                                                                 }
            _ALWAYS_INLINE_ const std::vector<size_t>& GetWorldBodyCommandIndices() const { return m_WorldBodyCommandIndices;                                                }
            _ALWAYS_INLINE_ std::vector<RenderCommand>&       GetCommands()              { MarkChanged(); return m_Commands;                                                  }
            _ALWAYS_INLINE_ bool                              IsChanged()   const        { return m_Changed && !RenderListDetail::Equal(m_Commands, m_LastSubmittedCommands); }
            _ALWAYS_INLINE_ void                              SetIsChanged(bool p_Value) { m_Changed = p_Value;                                                               }
            _ALWAYS_INLINE_ uint64_t                          GetID()       const        { return m_ID;                                                                       }
            _ALWAYS_INLINE_ uint64_t                          GetRevision() const
            {
                if (!m_Changed)
                    return m_Revision;

                if (!RenderListDetail::Equal(m_Commands, m_LastSubmittedCommands))
                {
                    ++m_Revision;
                    m_LastSubmittedCommands = m_Commands;
                }
                m_Changed = false;
                return m_Revision;
            }

            _ALWAYS_INLINE_ size_t Size() const { return m_Commands.size(); }

            _ALWAYS_INLINE_ RenderCommand& operator[](size_t p_Index) { MarkChanged(); return m_Commands[p_Index]; }
            _ALWAYS_INLINE_ const RenderCommand& operator[](size_t p_Index) const { return m_Commands[p_Index]; }

            RenderCommand& back() { MarkChanged(); return m_Commands.back(); }

            std::vector<RenderCommand>::iterator begin()          { MarkChanged(); return m_Commands.begin(); }
            std::vector<RenderCommand>::iterator end()            { MarkChanged(); return m_Commands.end(); }
            std::vector<RenderCommand>::reverse_iterator rbegin() { MarkChanged(); return m_Commands.rbegin(); }
            std::vector<RenderCommand>::reverse_iterator rend()   { MarkChanged(); return m_Commands.rend(); }

            std::vector<RenderCommand>::const_iterator begin()          const { return m_Commands.begin(); }
            std::vector<RenderCommand>::const_iterator end()            const { return m_Commands.end(); }
            std::vector<RenderCommand>::const_reverse_iterator rbegin() const { return m_Commands.rbegin(); }
            std::vector<RenderCommand>::const_reverse_iterator rend()   const { return m_Commands.rend(); }

        private:
            _ALWAYS_INLINE_ static uint64_t NextID()      { return s_NextID.fetch_add(1, std::memory_order_relaxed); }
            _ALWAYS_INLINE_ void            MarkChanged() { m_Changed = true; }
            void RebuildWorldBodyCommandIndices()
            {
                m_WorldBodyCommandIndices.clear();
                for (size_t i = 0; i < m_Commands.size(); ++i)
                    if (m_Commands[i].WorldBodyID != UINT64_MAX)
                        m_WorldBodyCommandIndices.push_back(i);
            }

            inline static std::atomic_uint64_t s_NextID{ 1 };
            uint64_t m_ID = NextID();
            std::vector<RenderCommand> m_Commands;
            std::vector<size_t> m_WorldBodyCommandIndices;

            mutable std::vector<RenderCommand> m_LastSubmittedCommands;
            mutable uint64_t m_Revision = 0;
            mutable bool m_Changed = false;
    };

} // namespace KTN