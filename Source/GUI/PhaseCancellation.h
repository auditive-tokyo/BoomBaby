#pragma once

#include "../DSP/EnvelopeLutManager.h"
#include "WaveformUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <functional>
#include <juce_dsp/juce_dsp.h>
#include <memory>
#include <numeric>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

// ────────────────────────────────────────────────────────────────
// PhaseCancellation
//   Sub と Direct の低音が打ち消し合っている場所と強さを調べる
//   （メッセージスレッド専用）。
//
//   低域だけを残した Sub / Direct / 合計の、瞬間ごとのエネルギーを比べる。
//     g = 10 * log10(合計のエネルギー / (Sub + Direct のエネルギー))
//   同じ大きさ・同じ音程なら、同相で +3dB、90° ずれで 0dB、逆相で -∞。
//
//   エネルギーは解析信号（ヒルベルト変換）の絶対値から求める。
//   ※ 波形の 2 乗を短い窓で平均する方法は使わない。窓が波の周期より
//     短いと値が波打ち、低い音ほど打ち消しでない場所を誤って検知する。
// ────────────────────────────────────────────────────────────────
namespace PhaseCancellation {

/// 時間ごとの打ち消しの強さ（0 = なし、1 = 最も強い）
struct Map {
  std::vector<float> strength;
  double stepSec = 0.0; ///< strength の 1 要素あたりの時間

  /// 区間 [startSec, endSec] で最も強い値（範囲の外は 0）
  float peak(float startSec, float endSec) const {
    if (strength.empty() || stepSec <= 0.0 || endSec < 0.0f)
      return 0.0f;
    const auto toIndex = [this](float sec) {
      return static_cast<std::size_t>(
          std::max(0.0, std::round(static_cast<double>(sec) / stepSec)));
    };
    const auto first = toIndex(startSec);
    const auto last = std::min(toIndex(endSec) + 1, strength.size());
    if (first >= last)
      return 0.0f;
    return std::ranges::max(std::span{strength}.subspan(first, last - first));
  }
};

/// 打ち消しの計算。FFT の準備を使い回すため、インスタンスを持ち続けること
class Analyser {
public:
  /// sub と direct は、実際に鳴る音量（Amp とフェーダーを掛けた後）で渡す
  Map analyse(std::span<const float> sub, std::span<const float> direct,
              double sampleRate) {
    Map map;
    if (sub.empty() || direct.empty() || sampleRate <= 0.0)
      return map;

    // 低域しか見ないので、先に約 4kHz まで間引いて計算を軽くする
    const auto factor = static_cast<std::size_t>(
        std::max(1.0, std::round(sampleRate / kAnalysisRate)));
    const double rate = sampleRate / static_cast<double>(factor);
    const auto numSteps = std::min(
        (std::max(sub.size(), direct.size()) + factor - 1) / factor, kMaxSteps);

    lowBand(sub, factor, rate, subLow_);
    lowBand(direct, factor, rate, directLow_);

    const auto kernel = smoothingKernel(rate);
    const auto subEnergy = smoothedEnergy(
        kernel, numSteps, [this](std::size_t k) { return subLow_[k]; });
    const auto directEnergy = smoothedEnergy(
        kernel, numSteps, [this](std::size_t k) { return directLow_[k]; });
    const auto summed = smoothedEnergy(kernel, numSteps, [this](std::size_t k) {
      return subLow_[k] + directLow_[k];
    });
    std::vector<float> separate(numSteps);
    std::ranges::transform(subEnergy, directEnergy, separate.begin(),
                           std::plus{});

    // 音量の基準は低域の最大値。低域がほとんどない音では、フィルタに残った
    // わずかな成分を基準にしないよう、全帯域の最大値から下限を決める
    const float reference =
        std::max(std::ranges::max(separate),
                 kMinLowShare * std::max(peakEnergy(sub, factor),
                                         peakEnergy(direct, factor)));
    map.stepSec = 1.0 / rate;
    map.strength.resize(numSteps);
    if (reference <= 0.0f)
      return map;
    for (std::size_t i = 0; i < numSteps; ++i)
      if (overlapOf(subEnergy[i], directEnergy[i]) > kMinOverlap)
        map.strength[i] = strengthOf(toDb(summed[i] / separate[i]),
                                     toDb(separate[i] / reference));
    return map;
  }

  /// 増減 gainDb と、その場所の音量 levelDb（最大値との差）から濃さを決める
  static float strengthOf(float gainDb, float levelDb) noexcept {
    const float depth =
        std::clamp((kFaintDb - gainDb) / (kFaintDb - kStrongDb), 0.0f, 1.0f);
    const float loudness = std::clamp(
        (levelDb - kSilentDb) / (kAudibleDb - kSilentDb), 0.0f, 1.0f);
    return depth * loudness;
  }

private:
  using Complex = std::complex<float>;

  static constexpr double kAnalysisRate = 4000.0;
  static constexpr double kLowBandHz = 150.0; ///< これより下だけを比べる
  static constexpr double kSmoothingSec = 0.020;
  static constexpr float kFaintDb = -2.0f;     ///< ここから赤くなり始める
  static constexpr float kStrongDb = -6.0f;    ///< ここで最も濃くなる
  static constexpr float kAudibleDb = -18.0f;  ///< これより大きい音はそのまま
  static constexpr float kSilentDb = -30.0f;   ///< これより小さい音は無視する
  static constexpr float kMinOverlap = 0.063f; ///< 音量差 30dB で約 0.063
  static constexpr float kMinLowShare = 0.1f;

  static constexpr int kFftOrder = 14;
  static constexpr std::size_t kFftSize = std::size_t{1} << kFftOrder;
  /// 前後に無音を置き、FFT の端がつながる影響を避ける
  static constexpr std::size_t kPadding = kFftSize / 8;
  static constexpr std::size_t kMaxSteps = kFftSize - 2 * kPadding;

  static float toDb(float energyRatio) noexcept {
    return 10.0f * std::log10(std::max(energyRatio, 1.0e-12f));
  }

  /// 2 つの大きさがどれだけ近いか（1 = 同じ、0 = 片方だけ）
  static float overlapOf(float a, float b) noexcept {
    return a + b > 0.0f ? 2.0f * std::sqrt(a) * std::sqrt(b) / (a + b) : 0.0f;
  }

  static float peakEnergy(std::span<const float> x, std::size_t factor) {
    float peak = 0.0f;
    for (std::size_t pos = 0; pos < x.size(); pos += factor) {
      const auto block = x.subspan(pos, std::min(factor, x.size() - pos));
      const float sum =
          std::transform_reduce(block.begin(), block.end(), 0.0f, std::plus{},
                                [](float v) { return v * v; });
      peak = std::max(peak, sum / static_cast<float>(factor));
    }
    return peak;
  }

  /// 三角形の重みで間引く（折り返しは低域に入る前に十分小さくなる）
  static float decimated(std::span<const float> x, std::size_t factor,
                         std::size_t step) {
    const auto centre = static_cast<std::ptrdiff_t>(step * factor);
    const auto width = static_cast<std::ptrdiff_t>(factor);
    const auto size = static_cast<std::ptrdiff_t>(x.size());
    float sum = 0.0f;
    for (auto k = 1 - width; k < width; ++k)
      if (const auto i = centre + k; i >= 0 && i < size)
        sum += x[static_cast<std::size_t>(i)] *
               static_cast<float>(width - std::abs(k));
    return sum / static_cast<float>(width * width);
  }

  /// 低域だけを残した解析信号を out に書く。
  /// 振幅特性は 4 次 Butterworth。位相は変えないので、時刻はずれない
  void lowBand(std::span<const float> x, std::size_t factor, double rate,
               std::vector<Complex> &out) {
    std::ranges::fill(work_, Complex{});
    const auto steps = std::min((x.size() + factor - 1) / factor, kMaxSteps);
    for (std::size_t i = 0; i < steps; ++i)
      work_[kPadding + i] = decimated(x, factor, i);

    out.resize(kFftSize);
    fft_.perform(work_.data(), out.data(), false);
    for (std::size_t k = 0; k < kFftSize; ++k) {
      if (k > kFftSize / 2) { // 負の周波数を捨てると解析信号になる
        out[k] = {};
        continue;
      }
      const double ratio = static_cast<double>(k) * rate /
                           (static_cast<double>(kFftSize) * kLowBandHz);
      const double ratio4 = ratio * ratio * ratio * ratio;
      const bool oneSided = k > 0 && k < kFftSize / 2;
      out[k] *= static_cast<float>((oneSided ? 2.0 : 1.0) /
                                   std::sqrt(1.0 + ratio4 * ratio4));
    }
    std::ranges::copy(out, work_.begin());
    fft_.perform(work_.data(), out.data(), true);
  }

  static std::vector<float> smoothingKernel(double rate) {
    const auto half =
        static_cast<std::size_t>(std::round(kSmoothingSec * rate * 0.5));
    std::vector<float> kernel(2 * half + 1);
    for (std::size_t i = 0; i < kernel.size(); ++i)
      kernel[i] = 0.5f - 0.5f * std::cos(juce::MathConstants<float>::twoPi *
                                         static_cast<float>(i + 1) /
                                         static_cast<float>(kernel.size() + 1));
    const float total = std::reduce(kernel.begin(), kernel.end());
    for (auto &w : kernel)
      w /= total;
    return kernel;
  }

  /// 解析信号のエネルギーを求め、前後 10ms をなめらかにする。
  /// signal には FFT 上の位置を渡す
  static std::vector<float> smoothedEnergy(const std::vector<float> &kernel,
                                           std::size_t numSteps,
                                           const auto &signal) {
    const std::size_t first = kPadding - kernel.size() / 2;
    std::vector<float> energy(numSteps + kernel.size() - 1);
    for (std::size_t i = 0; i < energy.size(); ++i)
      energy[i] = std::norm(signal(first + i));

    std::vector<float> out(numSteps);
    for (std::size_t i = 0; i < numSteps; ++i)
      out[i] = std::inner_product(
          kernel.begin(), kernel.end(),
          energy.begin() + static_cast<std::ptrdiff_t>(i), 0.0f);
    return out;
  }

  juce::dsp::FFT fft_{kFftOrder};
  std::vector<Complex> work_ = std::vector<Complex>(kFftSize);
  std::vector<Complex> subLow_;
  std::vector<Complex> directLow_;
};

/// 表示中の波形から打ち消しを求め、直近の結果を保持する
class Preview {
public:
  using Wave = std::shared_ptr<const WaveformUtils::RenderedWave>;
  using Lut = std::array<float, EnvelopeLutManager::lutSize>;

  /// 波形と一緒に、実際に鳴る音量を決める値
  struct Settings {
    float subGainDb = 0.0f;
    float directGainDb = 0.0f;
    Lut directAmp{}; ///< Direct の Amp（波形には含まれていない）
    float directDurationMs = 300.0f;
    bool operator==(const Settings &o) const {
      return std::tie(subGainDb, directGainDb, directAmp, directDurationMs) ==
             std::tie(o.subGainDb, o.directGainDb, o.directAmp,
                      o.directDurationMs);
    }
  };

  /// sub か direct がなければ nullptr。前回と同じ条件なら再計算しない
  std::shared_ptr<const Map> get(const Wave &sub, const Wave &direct,
                                 const Settings &settings) {
    if (sub == nullptr || direct == nullptr)
      return nullptr;
    if (map_ != nullptr && sub == sub_ && direct == direct_ &&
        settings == settings_)
      return map_;

    sub_ = sub;
    direct_ = direct;
    settings_ = settings;

    std::vector<float> subOut(sub->samples);
    const float subGain = juce::Decibels::decibelsToGain(settings.subGainDb);
    for (auto &v : subOut)
      v *= subGain;

    std::vector<float> directOut(direct->samples);
    const float directGain =
        juce::Decibels::decibelsToGain(settings.directGainDb);
    const auto msPerSample = static_cast<float>(1000.0 / direct->sampleRate);
    for (std::size_t i = 0; i < directOut.size(); ++i)
      directOut[i] *=
          directGain * EnvelopeLutManager::computeAmp(
                           settings.directAmp, settings.directDurationMs,
                           static_cast<float>(i) * msPerSample);

    map_ = std::make_shared<const Map>(
        analyser_.analyse(subOut, directOut, sub->sampleRate));
    return map_;
  }

private:
  Analyser analyser_;
  Wave sub_;
  Wave direct_;
  Settings settings_;
  std::shared_ptr<const Map> map_;
};

} // namespace PhaseCancellation
