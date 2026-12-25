#pragma once

#include <cmath>
#include <numbers>

/// 波形の途中から鳴らし始めるときの短いフェードイン。
/// 途中の値から急に始まると「プチッ」というノイズになるのを防ぐ。
/// Sub の開始位相とサンプルの開始位置で共用する。0 から始めるときは使わない
namespace StartFade {

inline constexpr double lengthMs = 1.0;

/// 鳴り始めからの時間 → ゲイン（half-cosine、0.0 → 1.0）
inline float gain(double elapsedMs) noexcept {
  if (elapsedMs >= lengthMs)
    return 1.0f;
  return static_cast<float>(
      0.5 - 0.5 * std::cos(std::numbers::pi * elapsedMs / lengthMs));
}

} // namespace StartFade
