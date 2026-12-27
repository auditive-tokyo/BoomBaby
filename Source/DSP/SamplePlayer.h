#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <memory>
#include <utility>

/// WAV/AIFF サンプルのロード・再生を管理する共通クラス。
/// Direct / Click の Sample モードで共有する。
/// フィルターやエンベロープは呼び出し側が担当する。
class SamplePlayer {
public:
  // ── lifecycle ──
  void prepare();

  /// サンプルファイルをロード（メッセージスレッドから呼ぶこと）。
  void loadSample(const juce::File &file);

  /// ロード済みサンプルを解放する（メッセージスレッドから呼ぶこと）。
  void unloadSample();

  bool isLoaded() const noexcept { return loaded_.load(); }

  /// サンプルの頭を削る長さ（ms、サンプル上の時間）。次の発音から効く。
  void setStartMs(float ms) noexcept { startMs_.store(ms); }

  /// NoteOn 時にプレイヘッドを開始位置へ戻す。
  void resetPlayhead() noexcept {
    startSamples_ =
        static_cast<double>(startMs_.load()) * 0.001 * sampleSampleRate_;
    playheadSamples_ = startSamples_;
  }

  /// 線形補間で 1 サンプル読み出し、プレイヘッドを playRate だけ進める。
  /// サンプル末端に達したら 0 を返し finished=true をセットする。
  /// ロック取得に失敗した場合も 0 / finished=true。
  float readNext(double playRate, bool &finished);

  /// ロック取得を render ループの先頭で 1 回だけ行う版。
  /// srcData/srcLen が有効な間、readInterpolated を直接呼べる。
  struct LockedView {
    const float *data = nullptr;
    const float *dataR = nullptr;
    int length = 0;
    std::unique_ptr<juce::SpinLock::ScopedTryLockType> lock;
    explicit operator bool() const noexcept { return data != nullptr; }
  };
  LockedView lock() noexcept;

  /// ロック済みバッファに対する線形補間読み出し。プレイヘッドを進める。
  float readInterpolated(const float *srcData, int srcLen, double playRate,
                         bool &finished);

  /// ステレオ版: L/R ペアで線形補間読み出し。
  std::pair<float, float> readInterpolatedStereo(const float *srcL,
                                                 const float *srcR, int srcLen,
                                                 double playRate,
                                                 bool &finished);

  /// ステレオ版: ロック取得 + readInterpolatedStereo。
  std::pair<float, float> readNextStereo(double playRate, bool &finished);

  // ── メタ情報 ──
  double sampleRate() const noexcept { return sampleSampleRate_; }
  double durationSec() const noexcept { return durationSec_.load(); }

  /// 波形プレビュー用: ロード済みサンプル（常に 2ch、未ロード時は nullptr）。
  /// 中身は不変で、差し替え・解放後も保持している間は有効。
  /// メッセージスレッドから呼ぶこと。
  std::shared_ptr<const juce::AudioBuffer<float>> sourceBuffer() const {
    return buffer_;
  }

private:
  /// 途中から始めたときのフェードイン（頭から始めるときは常に 1.0）
  float startGain() const noexcept;

  juce::AudioFormatManager formatManager_;
  juce::SpinLock sampleLock_;
  std::shared_ptr<const juce::AudioBuffer<float>> buffer_;
  std::atomic<bool> loaded_{false};
  double sampleSampleRate_{44100.0};
  double playheadSamples_{0.0};
  double startSamples_{0.0}; ///< 今のノートの開始位置
  std::atomic<float> startMs_{0.0f};
  std::atomic<double> durationSec_{0.0};
};
