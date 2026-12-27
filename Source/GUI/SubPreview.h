#pragma once

#include "../DSP/SubEngine.h"
#include "WaveformUtils.h"

#include <algorithm>
#include <cmath>
#include <memory>

/// Sub の波形プレビュー（メッセージスレッド専用）。
/// 表示用の SubEngine を別に持ち、再生中のエンジンと同じ設定で 1 ノート分を
/// オフラインで鳴らす。DSP の計算を描画側に書き写さないための仕組み。
class SubPreview {
public:
  /// live と同じ設定で鳴らした波形を返す。フェーダーのゲインは含まない。
  /// 設定とサンプルレートが前回と同じなら再計算しない
  std::shared_ptr<const WaveformUtils::RenderedWave> get(const SubEngine &live,
                                                         double sampleRate) {
    const auto settings = live.settings();
    const bool rateChanged =
        wave_ == nullptr || !juce::exactlyEqual(wave_->sampleRate, sampleRate);
    if (!rateChanged && settings == settings_)
      return wave_;

    if (rateChanged)
      engine_.prepareToPlay(sampleRate, kBlockSize); // テーブル構築を伴う
    settings_ = settings;
    engine_.applySettings(settings);
    wave_ = render(sampleRate);
    return wave_;
  }

private:
  static constexpr int kBlockSize = 512;

  std::shared_ptr<const WaveformUtils::RenderedWave> render(double sampleRate) {
    auto wave = std::make_shared<WaveformUtils::RenderedWave>();
    wave->sampleRate = sampleRate;
    wave->samples.resize(static_cast<std::size_t>(std::ceil(
        static_cast<double>(settings_.lengthMs) * 0.001 * sampleRate)));

    juce::AudioBuffer<float> unused; // subPass=false なので書き込まれない
    engine_.triggerNote();
    const auto total = static_cast<int>(wave->samples.size());
    for (int pos = 0; pos < total; pos += kBlockSize) {
      const int n = std::min(kBlockSize, total - pos);
      engine_.render(unused, n, false, sampleRate);
      std::copy_n(engine_.scratchData(), n, wave->samples.begin() + pos);
    }
    return wave;
  }

  SubEngine engine_;
  SubEngine::Settings settings_;
  std::shared_ptr<const WaveformUtils::RenderedWave> wave_;
};
