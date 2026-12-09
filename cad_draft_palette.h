#ifndef FORGECAD_DRAFT_PALETTE_H
#define FORGECAD_DRAFT_PALETTE_H

#include <array>

namespace ForgeCad::DraftColors {

inline constexpr std::array<float, 3> positive{0.15f, 0.75f, 0.32f};
inline constexpr std::array<float, 3> negative{0.18f, 0.48f, 0.95f};
inline constexpr std::array<float, 3> neutral{0.98f, 0.82f, 0.12f};
inline constexpr std::array<float, 3> insufficient{1.0f, 0.45f, 0.08f};
inline constexpr std::array<float, 3> undercut{0.88f, 0.15f, 0.20f};
inline constexpr std::array<float, 3> unknown{0.50f, 0.50f, 0.50f};

}

#endif
