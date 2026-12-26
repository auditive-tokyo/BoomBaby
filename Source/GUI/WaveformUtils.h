#pragma once

#include "../DSP/Saturator.h"
#include "../DSP/StartFade.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

// ────────────────────────────────────────────────────────────────
// WaveformUtils
//   波形プレビュー描画用ヘルパー（Click / Direct 共通）。
//   DSP（ClickEngine / DirectEngine）と同じ順序・同じサンプルレートで
//   実サンプルを処理してから、描画時にピクセルごとの min/max を取る。
//   ※ min/max（振れ幅）に対してフィルタを掛けてはいけない。
// ────────────────────────────────────────────────────────────────
namespace WaveformUtils {

/// Drive / ClipType / HPF / LPF の設定値
struct ChainSettings {
  struct Band {
    float freq;
    float q = 0.707f;
    int stages = 1;
    bool operator==(const Band &o) const {
      return std::tie(freq, q, stages) == std::tie(o.freq, o.q, o.stages);
    }
  };
  Band hpf{20.0f};    ///< 20Hz = バイパス
  Band lpf{20000.0f}; ///< 20000Hz = バイパス
  float driveDb = 0.0f;
  int clipType = 0;
  bool operator==(const ChainSettings &o) const {
    return std::tie(hpf, lpf, driveDb, clipType) ==
           std::tie(o.hpf, o.lpf, o.driveDb, o.clipType);
  }
};

/// スロープ (12/24/48 dB/oct) → カスケード段数（DSP の setHpfSlope と同一）
inline int slopeToStages(int dboct) noexcept {
  if (dboct >= 48)
    return 4;
  return dboct >= 24 ? 2 : 1;
}

/// UI ウィジェット（ClickUI / DirectUI 共通形）から設定値を読み取る
inline ChainSettings readChainSettings(const auto &hpf, const auto &lpf,
                                       const auto &saturator) {
  auto readBand = [](const auto &band) {
    return ChainSettings::Band{static_cast<float>(band.slider.getValue()),
                               static_cast<float>(band.qSlider.getValue()),
                               slopeToStages(band.slope.getSlope())};
  };
  return {readBand(hpf), readBand(lpf),
          static_cast<float>(saturator.driveSlider.getValue()),
          saturator.clipType.getSelected()};
}

/// DSP の processFilterChain と同じ処理（Drive → HPF → LPF → 安全用リミット）。
/// フィルタの内部状態を持つので、サンプルは時間順に渡すこと。
class FilterChain {
public:
  void prepare(double sampleRate) {
    using enum juce::dsp::StateVariableTPTFilterType;
    sampleRate_ = sampleRate;
    const juce::dsp::ProcessSpec spec{sampleRate, 1, 2};
    for (auto &f : hpfs_) {
      f.prepare(spec);
      f.setType(highpass);
    }
    for (auto &f : lpfs_) {
      f.prepare(spec);
      f.setType(lowpass);
    }
    for (auto &d : drives_)
      d.prepare(sampleRate);
    applySettings();
  }

  double sampleRate() const noexcept { return sampleRate_; }

  /// 設定を変更する（フィルタの内部状態は維持する）。prepare() の後に呼ぶこと
  void setSettings(const ChainSettings &s) {
    if (s == settings_)
      return;
    settings_ = s;
    applySettings();
  }

  float process(int ch, float s) {
    s = drives_[static_cast<std::size_t>(ch)].process(s, settings_.driveDb,
                                                      settings_.clipType);
    for (int i = 0; i < hpfStages_; ++i)
      s = hpfs_[static_cast<std::size_t>(i)].processSample(ch, s);
    for (int i = 0; i < lpfStages_; ++i)
      s = lpfs_[static_cast<std::size_t>(i)].processSample(ch, s);
    if (hpfStages_ > 0 || lpfStages_ > 0)
      s = Saturator::safetyLimit(s);
    return s;
  }

private:
  static constexpr std::size_t kMaxCascade = 4;
  using Filters =
      std::array<juce::dsp::StateVariableTPTFilter<float>, kMaxCascade>;

  void applySettings() {
    const float maxHz = static_cast<float>(sampleRate_) * 0.49f;
    const float hpfHz = juce::jlimit(20.0f, maxHz, settings_.hpf.freq);
    const float lpfHz = juce::jlimit(20.0f, maxHz, settings_.lpf.freq);
    hpfStages_ = hpfHz > 20.5f ? settings_.hpf.stages : 0;
    lpfStages_ = lpfHz < 19999.5f ? settings_.lpf.stages : 0;
    setBand(hpfs_, hpfHz, settings_.hpf.q);
    setBand(lpfs_, lpfHz, settings_.lpf.q);
  }

  static void setBand(Filters &filters, float hz, float q) {
    for (auto &f : filters) {
      f.setCutoffFrequency(hz);
      f.setResonance(juce::jlimit(0.1f, 30.0f, q));
    }
  }

  std::array<Saturator::Drive, 2> drives_; ///< L / R
  Filters hpfs_;
  Filters lpfs_;
  ChainSettings settings_;
  double sampleRate_ = 44100.0;
  int hpfStages_ = 0;
  int lpfStages_ = 0;
};

/// サンプルプレビューの描画条件。前回と同じなら再計算を省ける。
struct PreviewSettings {
  ChainSettings chain;
  double sampleRate = 44100.0; ///< 出力（ホスト）のサンプルレート
  float pitchSemitones = 0.0f;
  float durationMs = 300.0f; ///< Decay。これより後ろは処理しない
  float startMs = 0.0f;      ///< サンプルの開始位置（頭を削る長さ）
  bool operator==(const PreviewSettings &o) const {
    return std::tie(chain, sampleRate, pitchSemitones, durationMs, startMs) ==
           std::tie(o.chain, o.sampleRate, o.pitchSemitones, o.durationMs,
                    o.startMs);
  }
};

/// オーディオレートで処理済みのプレビュー波形（L/R 平均）
struct RenderedWave {
  std::vector<float> samples;
  double sampleRate = 44100.0;

  /// 時刻 sec の値（線形補間、波形の外は 0）
  float valueAt(float sec) const {
    return at(static_cast<double>(sec) * sampleRate);
  }

  /// 区間 [startSec, endSec] の {min, max}。
  /// 区間がサンプル間隔より短くても途切れないよう、両端は線形補間で読む。
  std::pair<float, float> extent(float startSec, float endSec) const {
    const double p0 = static_cast<double>(startSec) * sampleRate;
    const double p1 = static_cast<double>(endSec) * sampleRate;
    auto [mn, mx] = std::minmax({at(p0), at(p1)});
    const auto last = std::min(static_cast<double>(samples.size()), p1);
    for (auto i = static_cast<std::size_t>(std::max(0.0, std::ceil(p0)));
         static_cast<double>(i) < last; ++i) {
      mn = std::min(mn, samples[i]);
      mx = std::max(mx, samples[i]);
    }
    return {mn, mx};
  }

  /// extent() を、中央線からの塗り用に 0 を必ず含むよう広げたもの
  std::pair<float, float> range(float startSec, float endSec) const {
    const auto [mn, mx] = extent(startSec, endSec);
    return {std::min(0.0f, mn), std::max(0.0f, mx)};
  }

private:
  float at(double pos) const {
    if (pos < 0.0 || pos >= static_cast<double>(samples.size()))
      return 0.0f;
    const auto i = static_cast<std::size_t>(pos);
    const float next = i + 1 < samples.size() ? samples[i + 1] : 0.0f;
    return std::lerp(samples[i], next,
                     static_cast<float>(pos - static_cast<double>(i)));
  }
};

/// サンプルを DSP と同じ手順で処理する
/// （開始位置 → ピッチ → Drive → HPF → LPF → 安全用リミット）。
/// Amp エンベロープとフェードアウトは含まない（描画側で掛ける）。
inline RenderedWave renderSample(const juce::AudioBuffer<float> &source,
                                 double sourceRate,
                                 const PreviewSettings &settings) {
  RenderedWave wave;
  wave.sampleRate = settings.sampleRate;
  const int srcLen = source.getNumSamples();
  if (srcLen < 2 || source.getNumChannels() < 2 || sourceRate <= 0.0)
    return wave;

  const double playRate =
      std::pow(2.0, static_cast<double>(settings.pitchSemitones) / 12.0) *
      sourceRate / settings.sampleRate;
  const double length =
      std::min(static_cast<double>(settings.durationMs) * 0.001 *
                   settings.sampleRate,
               static_cast<double>(srcLen) / playRate);
  wave.samples.resize(static_cast<std::size_t>(std::ceil(length)));

  FilterChain chain;
  chain.prepare(settings.sampleRate);
  chain.setSettings(settings.chain);

  const float *srcL = source.getReadPointer(0);
  const float *srcR = source.getReadPointer(1);
  const double start =
      static_cast<double>(settings.startMs) * 0.001 * sourceRate;
  double playhead = start;
  for (auto &out : wave.samples) {
    float l = 0.0f;
    float r = 0.0f;
    if (playhead < static_cast<double>(srcLen - 1)) {
      const auto i = static_cast<int>(playhead);
      const auto frac = static_cast<float>(playhead - static_cast<double>(i));
      const float gain =
          start > 0.0
              ? StartFade::gain((playhead - start) * 1000.0 / sourceRate)
              : 1.0f;
      l = std::lerp(srcL[i], srcL[i + 1], frac) * gain;
      r = std::lerp(srcR[i], srcR[i + 1], frac) * gain;
      playhead += playRate;
    }
    out = (chain.process(0, l) + chain.process(1, r)) * 0.5f;
  }
  return wave;
}

/// 末尾 5ms の half-cosine フェードアウト（EnvelopeLutManager::computeAmp
/// と同一）
inline float fadeOutGain(float timeMs, float durationMs) noexcept {
  constexpr float fadeOutMs = 5.0f;
  const float fadeStartMs = std::max(0.0f, durationMs - fadeOutMs);
  if (timeMs <= fadeStartMs)
    return 1.0f;
  const float t = std::min((timeMs - fadeStartMs) / fadeOutMs, 1.0f);
  return 0.5f * (1.0f + std::cos(t * juce::MathConstants<float>::pi));
}

/// ロード済みサンプルと、直近に計算したプレビュー波形を保持する
/// （メッセージスレッド専用）
class SamplePreview {
public:
  using Source = std::shared_ptr<const juce::AudioBuffer<float>>;

  void setSource(Source source, double sourceRate) {
    source_ = std::move(source);
    sourceRate_ = sourceRate;
    wave_ = nullptr;
  }
  void clear() { setSource(nullptr, 0.0); }
  bool hasSource() const noexcept { return source_ != nullptr; }

  /// settings に対応する波形を返す。サンプルと設定が前回と同じなら再計算しない
  std::shared_ptr<const RenderedWave> get(const PreviewSettings &settings) {
    if (source_ != nullptr && (wave_ == nullptr || !(settings == settings_))) {
      settings_ = settings;
      wave_ = std::make_shared<const RenderedWave>(
          renderSample(*source_, sourceRate_, settings));
    }
    return wave_;
  }

private:
  Source source_;
  double sourceRate_ = 0.0;
  PreviewSettings settings_;
  std::shared_ptr<const RenderedWave> wave_;
};

} // namespace WaveformUtils
