#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <juce_audio_basics/juce_audio_basics.h>
#include <numbers>
#include <span>

/// 入力信号のトランジェント（過渡成分）を検出し、Sub/Click の
/// 自動トリガーに使用する軽量デテクター（ヘッダオンリー）。
///
/// アルゴリズム: 少し前の最大値との比較
///   1. 入力のエンベロープ（attack 0.2ms / release 10ms）を、全帯域と
///      高めの帯域（300Hz 以上）の 2 つで求める
///   2. それぞれを、8〜35ms 前の最大値と比べる。低い音でも波の山が 1 つは
///      入るので、鳴り続けている音の波の山を立ち上がりと間違えない。
///      これより長くすると、速い連打で前のキックが入り、次を見逃す
///   3. 全帯域が threshold を超えていて、どちらかの帯域が急に大きくなったら
///      TRIGGER。低音が伸びている最中の次のキックは、高めの帯域で見つける
///   4. Hold time（デフォルト 50ms）で多重発火防止
class TransientDetector {
public:
  /// オーディオスレッド開始前に呼ぶ
  void prepare(double sampleRate) noexcept {
    sr_ = sampleRate;
    updateCoeffs();
    reset();
  }

  void reset() noexcept {
    full_.reset();
    high_.reset();
    lowState_ = {};
    holdCounter_ = 0;
  }

  /// 検出閾値を dBFS で設定（例: -24.0f）
  void setThresholdDb(float db) noexcept {
    threshLin_ = juce::Decibels::decibelsToGain(db);
  }

  /// トリガー後の最小間隔（ms）
  void setHoldMs(float ms) noexcept {
    holdSamples_ = static_cast<int>(ms * 0.001f * static_cast<float>(sr_));
  }

  /// 有効／無効
  void setEnabled(bool on) noexcept { enabled_.store(on); }
  bool isEnabled() const noexcept { return enabled_.load(); }

  /// 1 ブロック分を解析し、トランジェントのサンプル位置を返す。
  /// @param input  モノ入力（呼び出し側でステレオから合成しておく）
  /// @return 検出位置（0〜N-1）。未検出時は -1。
  int process(std::span<const float> input) noexcept {
    if (!enabled_.load())
      return -1;

    int triggerPos = -1;
    int idx = 0;

    for (const float x : input) {
      const bool fullRose = full_.process(x, coeffs_) > kFullRatio;
      const bool highRose = high_.process(highPass(x), coeffs_) > kHighRatio &&
                            high_.level() > threshLin_ * kHighMinLevel;

      if (full_.level() > threshLin_ && (fullRose || highRose) &&
          holdCounter_ <= 0) {
        triggerPos = idx;
        holdCounter_ = holdSamples_;
      }

      if (holdCounter_ > 0)
        --holdCounter_;

      ++idx;
    }

    return triggerPos;
  }

private:
  struct Coeffs {
    float attack = 0.0f;
    float release = 0.0f;
    float lowPass = 0.0f; ///< 高めの帯域を取り出すための 1 次 LPF
    int samplesPerMs = 1;
  };

  /// 1 つの帯域のエンベロープと、その少し前の最大値
  class Band {
  public:
    void reset() noexcept { *this = {}; }
    float level() const noexcept { return env_; }

    /// @return 少し前の最大値に対する、今のエンベロープの倍率
    float process(float x, const Coeffs &c) noexcept {
      const float level = std::abs(x);
      env_ += (level > env_ ? c.attack : c.release) * (level - env_);
      const float ratio = env_ / std::max(recentMax_, kSilence);
      remember(c.samplesPerMs);
      return ratio;
    }

  private:
    static constexpr std::size_t kSkipMs = 8; ///< 今の立ち上がり自身を除く
    static constexpr std::size_t kWindowMs = 35;
    static constexpr float kSilence = 1.0e-6f;

    /// 1ms ごとの最大値を記録し、8〜35ms 前の最大値を更新する
    void remember(int samplesPerMs) noexcept {
      currentMax_ = std::max(currentMax_, env_);
      if (++count_ < samplesPerMs)
        return;
      maxPerMs_[pos_] = currentMax_;
      pos_ = (pos_ + 1) % kWindowMs; // 最も古い位置
      currentMax_ = 0.0f;
      count_ = 0;

      recentMax_ = 0.0f;
      for (std::size_t i = 0; i < kWindowMs - kSkipMs; ++i)
        recentMax_ = std::max(recentMax_, maxPerMs_[(pos_ + i) % kWindowMs]);
    }

    std::array<float, kWindowMs> maxPerMs_{};
    std::size_t pos_ = 0;
    int count_ = 0;
    float env_ = 0.0f;
    float currentMax_ = 0.0f;
    float recentMax_ = 0.0f;
  };

  void updateCoeffs() noexcept {
    // alpha = 1 − exp(−1 / (tau × fs))
    auto alpha = [this](double tauSec) {
      return static_cast<float>(1.0 - std::exp(-1.0 / (tauSec * sr_)));
    };
    coeffs_.attack = alpha(0.0002);
    coeffs_.release = alpha(0.010);
    coeffs_.lowPass = alpha(1.0 / (2.0 * std::numbers::pi * kHighBandHz));
    coeffs_.samplesPerMs = std::max(1, static_cast<int>(sr_ / 1000.0));
  }

  /// 1 次 HPF を 2 回
  float highPass(float x) noexcept {
    for (float &low : lowState_) {
      low += coeffs_.lowPass * (x - low);
      x -= low;
    }
    return x;
  }

  // しきい値はキックと 808 のサンプル約 300 本（単発・連打・強弱）で決めた。
  // 変えるときは、1 つの音だけに合わせない
  static constexpr double kHighBandHz = 300.0;
  static constexpr float kFullRatio = 1.8f;
  static constexpr float kHighRatio = 2.2f;
  static constexpr float kHighMinLevel = 0.3f; ///< threshold に対する割合

  double sr_ = 44100.0;
  Coeffs coeffs_;
  Band full_;
  Band high_;
  std::array<float, 2> lowState_{};
  float threshLin_ = 0.063f; // ≈ −24 dBFS
  int holdSamples_ = 2205;   // ≈ 50ms @ 44.1kHz
  int holdCounter_ = 0;
  std::atomic<bool> enabled_{false};
};
