#pragma once
#include "Koten/Core/Base.h"
#include "Koten/Core/Definitions.h"
#include "Koten/OS/FileDialog.h"

// lib
#include <vector>
#include <utility>



namespace KTN::Utils
{
    KTN_API std::u32string UTF8ToUTF32(const std::string_view& p_UTF8);

    KTN_API uint32_t DataTypeSize(DataType p_Type);
    KTN_API uint8_t  TextureFormatToChannels(TextureFormat p_Format);
    KTN_API uint8_t  TextureFormatToBytesPerChannels(TextureFormat p_Format);

    KTN_API void GetMaxImageSize(uint32_t* p_Width, uint32_t* p_Height);
    KTN_API void SetMaxImageSize(uint32_t p_Width, uint32_t p_Height);
    KTN_API uint8_t* LoadImageFromFile(const char* p_Path, uint32_t* p_Width, uint32_t* p_Height, uint32_t* p_Channels, uint32_t* p_Bytes, bool* p_IsHDR = nullptr, bool p_FlipY = true);

    KTN_API void WriteString(std::ofstream& p_Out, const std::string& p_Str);
    KTN_API void WriteString(Buffer& p_Buffer, const std::string& p_String);
    KTN_API std::string ReadString(BufferReader& p_Buffer);
    KTN_API std::string ReadString(std::ifstream& p_In);

    KTN_API std::vector<char> BuildFilter(const FilterList& p_Filters);

    template<size_t Dim, typename Vec>
    _ALWAYS_INLINE_ size_t GetLargestAxis(const Vec& p_Vector)
    {
        size_t axis = 0;
        StaticFor<1, Dim>([&](size_t i)
        {
            if (p_Vector[(int)i] > p_Vector[(int)axis])
                axis = i;
        });
        return axis;
    }

    template<size_t Dim, typename Vec>
    _ALWAYS_INLINE_ size_t GetSmallestAxis(const Vec& p_Vector)
    {
        size_t axis = 0;
        StaticFor<1, Dim>([&](size_t i)
        {
            if (p_Vector[(int)i] < p_Vector[(int)axis])
                axis = i;
        });
        return axis;
    }

    template<size_t Dim, bool UseSafeInverse = true, typename Vec>
    _ALWAYS_INLINE_ Vec Inverse(const Vec& p_Vector)
    {
        auto ret = Vec{};
        StaticFor<0, Dim>([&](size_t p_I)
        {
            if constexpr (UseSafeInverse)
               ret[(int)p_I] = SafeInverse(p_Vector[(int)p_I]);
            else
                ret[(int)p_I] = 1.0f / p_Vector[(int)p_I];
        });

        return ret;
    }

    _ALWAYS_INLINE_ uint64_t Pack(uint32_t p_First, uint32_t p_Second)
    {
        return (static_cast<uint64_t>(p_First) << 32) | p_Second;
    }

    _ALWAYS_INLINE_ std::pair<uint32_t, uint32_t> Unpack(uint64_t p_Value)
    {
        return { static_cast<uint32_t>(p_Value >> 32), static_cast<uint32_t>(p_Value & 0xFFFFFFFF) };
    }

} // namespace KTN::Utils