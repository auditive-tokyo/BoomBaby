#pragma once

#include "EnvelopeLutManager.h"
#include "SubOscillator.h"
#include <array>
#include <atomic>
#include <juce_audio_basics/juce_audio_basics.h>
#include <tuple>
#include <vector>

/// Sub チャンネルの DSP を一括管理するエンジン。
/// PluginProcessor から renderSub / 関連フィールドを分離し、
/// メソッド数を削減するためのヘルパークラス。
class SubEngine {
public:
  // ── lifecycle ──
  void prepareToPlay(double sampleRate, int samplesPerBlock);

  /// MIDI NoteOn / トランジェント検出時のトリガー
  /// @param sampleOffset ブロック内の開始サンプル位置（0 = 即座）
  void triggerNote(int sampleOffset = 0);

  /// 1 ブロック分をレンダリングし、buffer に加算する。
  /// @param subPass  false のときは scratchBuffer のみ書き込み（Mute 時）
  void render(juce::AudioBuffer<float> &buffer, int numSamples, bool subPass,
              double sampleRate);

  // ── UI→DSP setter（スレッドセーフ） ──
  void setGainDb(float db) { gainDb_.store(db); }
  void setLengthMs(float ms) { lengthMs_.store(ms); }
  /// 開始位相（0〜360°）。次の発音から効く
  void setStartPhaseDeg(float deg) { startPhaseDeg_.store(deg); }

  // ── 設定の複製（波形プレビュー用） ──
  /// 音色を決める設定一式。フェーダーのゲインは含まない。
  /// 音に影響する設定を足したら、ここにも足すこと。
  struct Settings {
    struct Lut {
      std::array<float, EnvelopeLutManager::lutSize> values{};
      float durationMs = 0.0f;
      bool operator==(const Lut &o) const {
        return std::tie(values, durationMs) ==
               std::tie(o.values, o.durationMs);
      }
    };
    Lut amp;
    Lut freq;
    Lut dist;
    Lut mix;
    std::array<float, SubOscillator::numHarmonics> harmonicGains{};
    WaveShape shape = WaveShape::Sine;
    int clipType = 0;
    float lengthMs = 300.0f;
    float startPhaseDeg = 0.0f;
    bool operator==(const Settings &o) const {
      return std::tie(amp, freq, dist, mix, harmonicGains, shape, clipType,
                      lengthMs, startPhaseDeg) ==
             std::tie(o.amp, o.freq, o.dist, o.mix, o.harmonicGains, o.shape,
                      o.clipType, o.lengthMs, o.startPhaseDeg);
    }
  };
  Settings settings() const;
  void applySettings(const Settings &s);

  // ── 委譲先アクセサ ──
  EnvelopeLutManager &envLut() noexcept { return envLut_; }
  EnvelopeLutManager &freqLut() noexcept { return freqLut_; }
  EnvelopeLutManager &distLut() noexcept { return distLut_; }
  EnvelopeLutManager &mixLut() noexcept { return mixLut_; }
  SubOscillator &oscillator() noexcept { return osc_; }

  /// レベル計測用 scratchBuffer の先頭ポインタ
  const float *scratchData() const noexcept { return scratchBuffer_.data(); }

private:
  SubOscillator osc_;
  EnvelopeLutManager envLut_;
  EnvelopeLutManager freqLut_;
  EnvelopeLutManager distLut_;
  EnvelopeLutManager mixLut_;

  std::vector<float> scratchBuffer_;
  float noteTimeSamples_{0.0f};
  int startOffset_{0};
  bool fadeIn_{false}; ///< 途中の位相から始めたノートだけ true

  std::atomic<float> gainDb_{0.0f};
  std::atomic<float> lengthMs_{300.0f};
  std::atomic<float> startPhaseDeg_{0.0f};
};
