#pragma once

#include <cstdint>

namespace batteur::ui::theme {

// Exact color palette from web/site/style.css
inline constexpr uint32_t kBack = 0xff12263a;
inline constexpr uint32_t kRaised = 0xff23415c;
inline constexpr uint32_t kEdge = 0xff5b7590;
inline constexpr uint32_t kGroove = 0xff32506c;
inline constexpr uint32_t kSoft = 0xffa3b7ca;
inline constexpr uint32_t kText = 0xffeef3f7;
inline constexpr uint32_t kMainPressed = 0xffc9d6e2;

// Dial ring colors
inline constexpr uint32_t kBand = 0xff1a3148;
inline constexpr uint32_t kCymbals = 0xfff2c14e;
inline constexpr uint32_t kHats = 0xff8ab8ff;
inline constexpr uint32_t kToms = 0xff6fc3b2;
inline constexpr uint32_t kSnare = 0xffffffff;
inline constexpr uint32_t kKick = 0xffff7a59;

// Error banner colors
inline constexpr uint32_t kErrorBg = 0xffffe3dc;
inline constexpr uint32_t kErrorText = 0xff8a1f08;

// Modal backdrop
inline constexpr uint32_t kBackdrop = 0xb3060f18;

inline constexpr uint32_t withAlpha(uint32_t argb, float alpha) noexcept
{
    const float clamped = alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha);
    const uint32_t a = static_cast<uint32_t>(clamped * 255.0f + 0.5f);
    return (a << 24) | (argb & 0x00ffffffu);
}

inline constexpr uint32_t holdTierColor(int tier) noexcept
{
    return (tier <= 1 || tier % 2 == 1) ? kCymbals : kToms;
}

} // namespace batteur::ui::theme
