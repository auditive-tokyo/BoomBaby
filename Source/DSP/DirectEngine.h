#pragma once

#include "EnvelopeLutManager.h"
#include "SamplePlayer.h"
#include "Saturator.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <span>
#include <vector>

/// サンプル再生エンジン（Direct チャンネル / Sample モード）
/// - Click sampler と同一の LUT エンベロープ方式
/// - ピッチ: セミトーン単位の線形補間再生
/// - Saturator (Soft/Hard/Tube) + ポスト HPF / LPF カスケードフィルター
class DirectEngine {
public:
  // ── lifecycle ──
  void prepareToPlay(double sampleRate, int samplesPerBlock);

  /// MIDI NoteOn / トランジェント検出時のトリガー
  /// @param sampleOffset ブロック内の開始サンプル位置（0 = 即座）
  void triggerNote(int sampleOffset = 0);

  /// 1 ブロック分レンダリング。directPass=true のときのみ buffer に加算。
  void render(juce::AudioBuffer<float> &buffer, int numSamples, bool directPass,
              double sampleRate);

  /// パススルーモード時の入力処理（フィルター/Drive/Amp を入力信号に適用）
  void renderPassthrough(juce::AudioBuffer<float> &buffer,
                         std::span<const float> inputL,
                         std::span<const float> inputR, int numSamples,
                         double sampleRate);

  /// 内部 SamplePlayer への参照（UI からのロード / 波形プレビュー用）
  SamplePlayer &sampler() noexcept { return sampler_; }
  const SamplePlayer &sampler() const noexcept { return sampler_; }

  /// Direct Amp 用 LUT（UI から bakeLut で書き込み）
  EnvelopeLutManager &directAmpLut() noexcept { return directAmpLut_; }

  // ── UI→DSP setter（スレッドセーフ） ──
  void setGainDb(float db) { gainDb_.store(db); }
  void setPitchSemitones(float st) { pitchSemitones_.store(st); }
  /// 停止判定用最大再生時間（LUT 期間とは独立）
  void setMaxDurationMs(float ms) { maxDurationMs_.store(ms); }
  void setDriveDb(float db) { driveDb_.store(db); }
  void setClipType(int t) { clipType_.store(t); }

  /// パススルーモードフラグ（PluginProcessor がモード切り替え時に設定）
  void setPassthroughMode(bool b) noexcept { passthroughMode_.store(b); }
  bool isPassthroughMode() const noexcept { return passthroughMode_.load(); }

  void setHpfFreq(float hz) { hpfParams_.freq.store(hz); }
  void setHpfQ(float q) { hpfParams_.q.store(q); }
  void setHpfSlope(int dboct) {
    int s = 1;
    if (dboct >= 48) {
      s = 4;
    } else if (dboct >= 24) {
      s = 2;
    }
    hpfParams_.stages.store(s);
  }
  void setLpfFreq(float hz) { lpfParams_.freq.store(hz); }
  void setLpfQ(float q) { lpfParams_.q.store(q); }
  void setLpfSlope(int dboct) {
    int s = 1;
    if (dboct >= 48) {
      s = 4;
    } else if (dboct >= 24) {
      s = 2;
    }
    lpfParams_.stages.store(s);
  }

  /// レベル計測用スクラッチバッファの先頭ポインタ
  const float *scratchData() const noexcept { return scratchBuffer_.data(); }

private:
  static constexpr int kMaxCascade = 4;

  struct FilterState {
    bool doHpf;
    bool doLpf;
    int hpfStg;
    int lpfStg;
  };

  FilterState prepareFilters(float sr);
  /// フィルタチェーン（Drive→HPF/LPF→安全用リミット）を 1ch 分処理
  float processFilterChain(const FilterState &fs, int ch, float s);
  /// LUT エンベロープ振幅（末尾 half-cosine フェード付き）
  float computeSampleAmp(float noteTimeMs) const;
  /// 停止判定用最大再生時間（サンプル数）
  float computeMaxTimeSamples(float sr, double playRate) const;
  /// パススルーモード時の 1 サンプル分 amp 計算（ネスト削減用）
  float computePassthroughAmp(float sr, float maxTimeSamples);

  struct FilterParams {
    std::atomic<float> freq{0.0f};
    std::atomic<float> q{0.0f};
    std::atomic<int> stages{1};
  };

  /// render 中のみ有効なロックビューキャッシュ
  struct ViewCache {
    const float *data{nullptr};
    const float *dataR{nullptr};
    int length{0};
    void clear() { data = nullptr; dataR = nullptr; length = 0; }
  };

  /// リトリガーランプ状態（エンベロープ不連続防止）
  struct RampState {
    float prevAmp{0.0f};
    int counter{0};
    int length{22};
  };

  SamplePlayer sampler_;
  ViewCache viewCache_;

  // 再生状態
  std::vector<float> scratchBuffer_;
  std::atomic<bool> active_{false};
  float noteTimeSamples_{0.0f};
  int startOffset_{0};

  RampState ramp_;
  float cachedSampleRate_{44100.0f};

  std::array<Saturator::Drive, 2> drives_; ///< L / R

  // フィルター
  std::array<juce::dsp::StateVariableTPTFilter<float>, kMaxCascade> hpfs_;
  std::array<juce::dsp::StateVariableTPTFilter<float>, kMaxCascade> lpfs_;
  FilterParams hpfParams_{};
  FilterParams lpfParams_{};

  // パラメータ
  std::atomic<float> gainDb_{0.0f};
  std::atomic<float> pitchSemitones_{0.0f};
  std::atomic<float> driveDb_{0.0f};
  std::atomic<int> clipType_{0};
  std::atomic<bool> passthroughMode_{false};
  std::atomic<float> maxDurationMs_{300.0f}; // 停止判定用
  EnvelopeLutManager directAmpLut_; // Direct Amp エンベロープ LUT
};
