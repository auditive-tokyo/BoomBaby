#pragma once

#include <algorithm>
#include <cmath>
#include <juce_core/juce_core.h>

/// Sub / Click / Direct 共通の Saturator（Drive + ClipType）
/// ヘッダオンリー。
namespace Saturator {

/// ClipType 定数
enum class ClipType { Soft = 0, Hard = 1, Tube = 2 };

/// この Drive (dB) までは、原音から歪んだ音へ少しずつ混ぜる
inline constexpr float blendRangeDb = 6.0f;

/// safetyLimit() が抑え始めるレベル
inline constexpr float safetyThreshold = 0.8f;

/// Drive (dB) → 線形ゲイン変換
inline float driveGainFromDb(float db) noexcept {
  return std::pow(10.0f, db / 20.0f);
}

/// フィルタの共振で膨らんだ音を ±1.0 以内に収める安全用リミット。
/// ±safetyThreshold まではそのまま通す。Drive / ClipType には左右されない。
inline float safetyLimit(float s) noexcept {
  const float level = std::abs(s);
  if (level <= safetyThreshold)
    return s;
  constexpr float room = 1.0f - safetyThreshold;
  return std::copysign(
      safetyThreshold + room * std::tanh((level - safetyThreshold) / room), s);
}

/// Drive + ClipType を 1ch 分処理する。
///   - Drive 0dB は ClipType によらず完全なバイパス
///   - 入力 ±1.0 が出力 ±1.0 になるよう揃えてあり、入力が ±1.0 以内なら
///     Drive を上げても音量は下がらず、出力も ±1.0 を超えない
///   - Tube は直流成分を抜くための状態を持つので、チャンネルごとに用意する
class Drive {
public:
  void prepare(double sampleRate) noexcept {
    // Tube の偶数次成分の平均（= 直流成分）を追う速さ
    constexpr double dcCutoffHz = 10.0;
    dcCoeff_ = static_cast<float>(
        1.0 - std::exp(-juce::MathConstants<double>::twoPi * dcCutoffHz /
                       sampleRate));
    reset();
  }

  void reset() noexcept { dcMean_ = 0.0f; }

  /// @param s        入力サンプル
  /// @param driveDb  Drive 量 (0–24 dB)
  /// @param clipType 0=Soft, 1=Hard, 2=Tube
  float process(float s, float driveDb, int clipType) noexcept {
    if (driveDb <= 0.0f)
      return s;
    updateGain(driveDb);

    switch (clipType) {
    case 1: // Hard: ±1.0 以内なら Drive 0dB で原音と一致するので混ぜない。
            // 超えた分だけは、バイパスと滑らかにつながるよう薄めていく
      return clip(gain_ * s) + (1.0f - blend_) * (s - clip(s));
    case 2:
      return std::lerp(s, tube(s), blend_);
    default: // Soft (tanh)
      return std::lerp(s, std::tanh(gain_ * s) / softPeak_, blend_);
    }
  }

private:
  static float clip(float s) noexcept { return juce::jlimit(-1.0f, 1.0f, s); }

  /// 非対称ソフトクリップ（入力 0 で出力 0）→ 偶数倍音（温かみ）
  static float tubeCurve(float s) noexcept {
    constexpr float bias = 0.1f;
    constexpr float atZero = bias / (1.0f + bias);
    return (s + bias) / (1.0f + std::abs(s + bias)) - atZero;
  }

  float tube(float s) noexcept {
    // 奇数次と偶数次に分け、偶数次からだけ直流を抜く。
    // 全体にハイパスを掛けると、低音の位相がずれてしまう
    const float pos = tubeCurve(gain_ * s);
    const float neg = tubeCurve(-gain_ * s);
    const float odd = 0.5f * (pos - neg);
    const float even = 0.5f * (pos + neg);
    dcMean_ += dcCoeff_ * (even - dcMean_);
    return clip((odd + even - dcMean_) / tubePeak_);
  }

  void updateGain(float driveDb) noexcept {
    if (juce::exactlyEqual(driveDb, driveDb_))
      return;
    driveDb_ = driveDb;
    gain_ = driveGainFromDb(driveDb);
    blend_ = std::min(driveDb / blendRangeDb, 1.0f);
    softPeak_ = std::tanh(gain_);
    tubePeak_ = 0.5f * (tubeCurve(gain_) - tubeCurve(-gain_));
  }

  float dcCoeff_ = 0.0f;
  float dcMean_ = 0.0f;

  // driveDb_ から求めた値（Drive が変わったときだけ計算し直す）
  float driveDb_ = 0.0f;
  float gain_ = 1.0f;
  float blend_ = 0.0f;
  float softPeak_ = 1.0f;
  float tubePeak_ = 1.0f;
};

} // namespace Saturator
