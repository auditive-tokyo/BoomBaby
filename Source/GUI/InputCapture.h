#pragma once

#include "WaveformUtils.h"

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

/// パススルーの入力から、直近の 1 ノート分を切り出して保持する
/// （メッセージスレッド専用）。
/// ノートの先頭（トリガーの位置）が 0ms になるので、Sub
/// の波形と時間を比べられる。
class InputCapture {
public:
  /// ホストのサンプルレートを知らせる。変わったら録ったものを捨てる
  void setSampleRate(double sampleRate) {
    if (juce::exactlyEqual(sampleRate, sampleRate_))
      return;
    sampleRate_ = sampleRate;
    clear();
  }

  /// 入力を 1 サンプルずつ、時間順に渡す。
  /// noteLength に届くか、次のトリガーが来たところで 1 ノートが完成する
  /// @param isTrigger   このサンプルでノートが始まったか
  /// @param noteLength  1 ノートの長さ（サンプル数）
  void push(float sample, bool isTrigger, std::size_t noteLength) {
    if (isTrigger) {
      finishNote();
      recording_ = true;
    }
    if (!recording_)
      return;
    current_.push_back(sample);
    if (current_.size() >= noteLength)
      finishNote();
  }

  void clear() {
    current_.clear();
    note_.clear();
    wave_ = nullptr;
    recording_ = false;
  }

  /// 直近の完成したノートを、DSP と同じフィルタに通した波形（なければ
  /// nullptr）。 ノートと設定が前回と同じなら再計算しない
  std::shared_ptr<const WaveformUtils::RenderedWave>
  get(const WaveformUtils::ChainSettings &settings) {
    if (!note_.empty() && (wave_ == nullptr || !(settings == settings_))) {
      settings_ = settings;
      wave_ = render();
    }
    return wave_;
  }

private:
  void finishNote() {
    if (!recording_)
      return;
    recording_ = false;
    std::swap(note_, current_);
    current_.clear();
    wave_ = nullptr;
  }

  std::shared_ptr<const WaveformUtils::RenderedWave> render() const {
    WaveformUtils::FilterChain chain;
    chain.prepare(sampleRate_);
    chain.setSettings(settings_);

    auto wave = std::make_shared<WaveformUtils::RenderedWave>();
    wave->sampleRate = sampleRate_;
    wave->samples.reserve(note_.size());
    // 無音は DSP（renderPassthrough）と同じくフィルタを通さず 0 とする
    for (const float s : note_)
      wave->samples.push_back(
          juce::exactlyEqual(s, 0.0f) ? 0.0f : chain.process(0, s));
    return wave;
  }

  double sampleRate_ = 44100.0;
  bool recording_ = false;
  std::vector<float> current_; ///< 録っている途中のノート
  std::vector<float> note_;    ///< 直近の完成したノート
  WaveformUtils::ChainSettings settings_;
  std::shared_ptr<const WaveformUtils::RenderedWave> wave_;
};
