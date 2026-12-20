#pragma once

#include "Koten/Debug/Profile.h"

// std
#include <cstdint>
#include <cstring>
#include <cmath>
#include <memory>
#include <limits>

#define GLM_ENABLE_EXPERIMENTAL


#ifdef KTN_WINDOWS
    #ifdef KTN_EXPORT
        #define KTN_API __declspec(dllexport)
    #else
        #define KTN_API __declspec(dllimport)
    #endif
    #define YAML_CPP_NO_EXPORT
#elif defined(KTN_LINUX)
    #ifdef KTN_EXPORT
        #define KTN_API __attribute__((visibility("default")))
    #else
        #define KTN_API
    #endif

    #define YAML_CPP_NO_EXPORT __attribute__((visibility("hidden")))
#else
    #error Currently only support Windows and Linux!
#endif

// Should always inline no matter what.
#ifndef _ALWAYS_INLINE_
    #if defined(__GNUC__) || defined(__clang__)
        #define _ALWAYS_INLINE_ __attribute__((always_inline)) inline
    #elif defined(_MSC_VER)
        #define _ALWAYS_INLINE_ __forceinline
    #else
        #define _ALWAYS_INLINE_ inline
    #endif
#endif

// Should always inline, except in dev builds because it makes debugging harder,
#ifndef _FORCE_INLINE_
    #if !defined(KTN_DIST)
        #define _FORCE_INLINE_ inline
    #else
        #define _FORCE_INLINE_ _ALWAYS_INLINE_
    #endif
#endif

#define YAML_CPP_API KTN_API

#define BIT(x) (1 << x)

namespace KTN
{
    template<typename T>
    using Unique = std::unique_ptr<T>;
    template<typename T, typename ...Args>
    _ALWAYS_INLINE_ constexpr Unique<T> CreateUnique(Args&& ...p_Args)
    {
        return std::make_unique<T>(std::forward<Args>(p_Args)...);
    }

    template<typename T>
    using Ref = std::shared_ptr<T>;
    template<typename T, typename ...Args>
    _ALWAYS_INLINE_ constexpr Ref<T> CreateRef(Args&& ...p_Args)
    {
        return std::make_shared<T>(std::forward<Args>(p_Args)...);
    }

    template<class T, class U>
    _ALWAYS_INLINE_ constexpr Ref<U> As(const Ref<T>& p_Class)
    {
        static_assert(std::is_convertible_v<U*, T*> || std::is_base_of_v<U, T>,
            "Invalid cast: T must be convertible to U or U must be a base of T.");
        return std::dynamic_pointer_cast<U>(p_Class);
    }

    // Generates a bitmask with the given number of bits.
    template <typename T, std::enable_if_t<std::is_unsigned_v<T>, bool> = true>
    _ALWAYS_INLINE_ constexpr T MakeBitmask(size_t p_Bits)
    {
        return p_Bits >= std::numeric_limits<T>::digits ? static_cast<T>(-1) : (static_cast<T>(1) << p_Bits) - 1;
    }

    template <typename IN_T, typename OUT_T>
    _ALWAYS_INLINE_ OUT_T ReinterpretType(const IN_T p_In)
    {
        OUT_T out;
        std::memcpy(&out, &p_In, sizeof(out));
        return out;
    }

    // Adds the given number of ULPs (Units in the Last Place) to the given floating number.
    _ALWAYS_INLINE_ float AddULPsMagnitude(float p_Value, unsigned p_ULPs)
    {
        if (!std::isfinite(p_Value)) return p_Value;

        const unsigned bits = ReinterpretType<float, unsigned>(p_Value);
        return ReinterpretType<unsigned, float>(bits + p_ULPs);
    }

    // Computes the inverse of the given value, always returning a finite value.
    _ALWAYS_INLINE_ float SafeInverse(float p_Value)
    {
        return std::fabs(p_Value) <= std::numeric_limits<float>::epsilon()
            ? std::copysign(std::numeric_limits<float>::max(), p_Value)
            : 1.0f / p_Value;
    }

    // Executes the given function once for every integer in the range `[Begin, End)`.
    template <size_t Begin, size_t End, typename Func>
    _ALWAYS_INLINE_ void StaticFor(Func&& p_Func)
    {
        if constexpr (Begin < End)
        {
            p_Func(Begin);
            StaticFor<Begin + 1, End>(std::forward<Func>(p_Func));
        }
    }

    // Computes the (rounded-up) compile-time log in base-2 of an unsigned integer.
    template <typename T, std::enable_if_t<std::is_unsigned_v<T>, bool> = true>
    _ALWAYS_INLINE_ constexpr T RoundUpLog2(T p_I, T p_P = 0)
    {
        return (static_cast<T>(1) << p_P) >= p_I ? p_P : RoundUpLog2(p_I, p_P + 1);
    }

    // Split an unsigned integer such that its bits are spaced by 2 zeros.
    // For instance, split_bits(0b00110010) = 0b000000001001000000001000.
    template <typename T, std::enable_if_t<std::is_unsigned_v<T>, bool> = true>
    _ALWAYS_INLINE_ T SplitBits(T p_X)
    {
        constexpr size_t bitCount = sizeof(T) * CHAR_BIT;
        constexpr size_t logBits  = RoundUpLog2(bitCount);

        auto mask                 = static_cast<T>(-1) >> (bitCount / 2);
        p_X                      &= mask;

        for (size_t i = logBits - 1, n = size_t{ 1 } << i; i > 0; --i, n >>= 1)
        {
            mask                  = (mask | (mask << n)) & ~(mask << (n / 2));
            p_X                   = (p_X | (p_X << n)) & mask;
        }
        return p_X;
    }

    // Morton-encode three unsigned integers into one.
    template <typename T, std::enable_if_t<std::is_unsigned_v<T>, bool> = true>
    _ALWAYS_INLINE_ T MortonEncode(T p_X, T p_Y, T p_Z)
    {
        return SplitBits(p_X) | (SplitBits(p_Y) << 1) | (SplitBits(p_Z) << 2);
    }

} // namespace KTN

#define KTN_GLFWLOG "[ GLFW ] - "
#define KTN_GLLOG   "[OPENGL] - "
#define KTN_VKLOG   "[VULKAN] - "
#define KTN_FONTLOG "[ FONT ] - "

#ifdef KTN_WINDOWS
    #define Strncpy(dst, src, n) strncpy_s(dst, src, n - 1); dst[n - 1] = '\0';
    #define Strcpy(dst, src) strcpy_s(dst, src)
    #define SScanf(buf, fmt, ...) sscanf_s(buf, fmt, __VA_ARGS__)
    #define Sprintf(buf, fmt, ...) sprintf_s(buf, fmt, __VA_ARGS__)
#else
    #define Strncpy(dst, src, n) strncpy(dst, src, n - 1); dst[n - 1] = '\0';
    #define Strcpy(dst, src) strcpy(dst, src)
    #define SScanf(buf, fmt, ...) sscanf(buf, fmt, __VA_ARGS__)
    #define Sprintf(buf, fmt, ...) sprintf(buf, fmt, __VA_ARGS__)
#endif