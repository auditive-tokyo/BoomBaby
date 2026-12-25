#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "DSP/SubEngine.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using namespace Catch::Matchers;

namespace {
constexpr double kSampleRate = 44100.0;
constexpr int kBlockSize = 512;
constexpr float kDefaultFreqHz = 200.0f;

/// freqLut に定数周波数を設定するヘルパー
void setConstantFreqLut(SubEngine &eng, float hz = kDefaultFreqHz) {
  std::array<float, EnvelopeLutManager::lutSize> buf;
  buf.fill(hz);
  eng.freqLut().bake(buf.data(), EnvelopeLutManager::lutSize);
  eng.freqLut().setDurationMs(300.0f);
}

/// prepare → freq LUT 設定 済みのエンジンを返すヘルパー
std::unique_ptr<SubEngine> makeEngine(float lengthMs = 300.0f,
                                      float gainDb = 0.0f) {
  auto eng = std::make_unique<SubEngine>();
  eng->prepareToPlay(kSampleRate, kBlockSize);
  setConstantFreqLut(*eng);

  // dist/mix LUT はリセット後 1.0f 埋め → drive 24dB / mix=additive になるので
  // テスト用にゼロ（クリーン／Sine）へ上書きする
  std::array<float, EnvelopeLutManager::lutSize> zeros{};
  eng->distLut().bake(zeros.data(), EnvelopeLutManager::lutSize);
  eng->distLut().setDurationMs(300.0f);
  eng->mixLut().bake(zeros.data(), EnvelopeLutManager::lutSize);
  eng->mixLut().setDurationMs(300.0f);

  eng->setLengthMs(lengthMs);
  eng->setGainDb(gainDb);
  return eng;
}

/// render 1 block のヘルパー
std::vector<float> renderOneBlock(SubEngine &eng, int numSamples = kBlockSize,
                                  bool subPass = true) {
  juce::AudioBuffer<float> buf(1, numSamples);
  buf.clear();
  eng.render(buf, numSamples, subPass, kSampleRate);
  auto *ch = buf.getReadPointer(0);
  return {ch, ch + numSamples};
}

float absPeak(const std::vector<float> &v) {
  float p = 0.0f;
  for (float s : v)
    p = std::max(p, std::abs(s));
  return p;
}
} // namespace

// ── prepareToPlay ───────────────────────────────────

// prepareToPlay() を呼んでもクラッシュしないことを確認する（基本的な初期化テスト）
TEST_CASE("SubEngine: prepareToPlay does not crash", "[sub_engine]") {
  SubEngine eng;
  eng.prepareToPlay(kSampleRate, kBlockSize);
  SUCCEED();
}

// ── triggerNote + render ────────────────────────────

// triggerNote() を呼ぶ前は render が無音（ゼロ）を出力することを確認する
TEST_CASE("SubEngine: render produces silence before trigger", "[sub_engine]") {
  auto eng = makeEngine();

  auto samples = renderOneBlock(*eng);
  CHECK(absPeak(samples) < 1e-6f);
}

// triggerNote() 後に render が無音以外の値を出力することを確認する（発音テスト）
TEST_CASE("SubEngine: render produces output after trigger", "[sub_engine]") {
  auto eng = makeEngine();
  eng->triggerNote();

  auto samples = renderOneBlock(*eng);
  CHECK(absPeak(samples) > 1e-6f);
}

// ── 出力値域 ────────────────────────────────────────

// 20 ブロック分レンダリングして、全サンプルが ±2.0f 以内に収まることを確認する（クリップ・発散防止）
TEST_CASE("SubEngine: output stays within reasonable range", "[sub_engine]") {
  auto eng = makeEngine(500.0f);
  eng->triggerNote();

  for (int blk = 0; blk < 20; ++blk) {
    auto samples = renderOneBlock(*eng);
    for (float s : samples)
      CHECK(std::abs(s) <= 2.0f);
  }
}

// ── gainDb ──────────────────────────────────────────

// setGainDb(0dB) の出力が setGainDb(-12dB) より大きくなることを確認する（ゲイン制御テスト）
TEST_CASE("SubEngine: setGainDb affects output level", "[sub_engine]") {
  auto peakOf = [](float gainDb) {
    auto eng = makeEngine(300.0f, gainDb);
    eng->triggerNote();

    float peak = 0.0f;
    for (int blk = 0; blk < 5; ++blk) {
      auto samples = renderOneBlock(*eng);
      peak = std::max(peak, absPeak(samples));
    }
    return peak;
  };

  CHECK(peakOf(0.0f) > peakOf(-12.0f));
}

// ── lengthMs（One-shot 長さ）────────────────────────

// setLengthMs(10ms) で設定した長さを超えたあとに出力が無音に戻ることを確認する（One-shot 終端テスト）
TEST_CASE("SubEngine: stops after lengthMs", "[sub_engine]") {
  auto eng = makeEngine(10.0f);
  eng->triggerNote();

  for (int blk = 0; blk < 10; ++blk)
    renderOneBlock(*eng);

  auto tail = renderOneBlock(*eng);
  CHECK(absPeak(tail) < 1e-6f);
}

// ── subPass=false（Mute 時: buffer に加算しない）────

// subPass=false のとき、出力バッファは無音のまま、scratchBuffer にのみデータが書かれることを確認する
TEST_CASE("SubEngine: subPass=false writes scratchBuffer only",
          "[sub_engine]") {
  auto eng = makeEngine();
  eng->triggerNote();

  juce::AudioBuffer<float> buf(1, kBlockSize);
  buf.clear();
  eng->render(buf, kBlockSize, false, kSampleRate);

  // buffer は無音のまま
  const float *ch = buf.getReadPointer(0);
  float bufPeak = 0.0f;
  for (int i = 0; i < kBlockSize; ++i)
    bufPeak = std::max(bufPeak, std::abs(ch[i]));
  CHECK(bufPeak < 1e-6f);

  // scratchBuffer にはデータがある
  const float *scratch = eng->scratchData();
  float scrPeak = 0.0f;
  for (int i = 0; i < kBlockSize; ++i)
    scrPeak = std::max(scrPeak, std::abs(scratch[i]));
  CHECK(scrPeak > 1e-6f);
}

// ── triggerNote offset ──────────────────────────────

// triggerNote(100) でサンプルオフセットを渡した場合、先頭 100 サンプルが無音で、以降に音が出ることを確認する
TEST_CASE("SubEngine: triggerNote offset delays start", "[sub_engine]") {
  auto eng = makeEngine();
  eng->triggerNote(100); // 100 サンプル遅延

  auto samples = renderOneBlock(*eng);

  // 先頭 100 サンプルは無音
  for (int i = 0; i < 100; ++i)
    CHECK(std::abs(samples[static_cast<std::size_t>(i)]) < 1e-6f);

  // 100 以降にはデータがある
  float tail = 0.0f;
  for (std::size_t i = 100; i < samples.size(); ++i)
    tail = std::max(tail, std::abs(samples[i]));
  CHECK(tail > 1e-6f);
}

// ── stereo render ───────────────────────────────────

// ステレオバッファで render したとき、L チャンネルと R チャンネルが完全に一致することを確認する（モノ信号の検証）
TEST_CASE("SubEngine: renders identical L/R in stereo", "[sub_engine]") {
  auto eng = makeEngine();
  eng->triggerNote();

  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();
  eng->render(buf, kBlockSize, true, kSampleRate);

  const float *left = buf.getReadPointer(0);
  const float *right = buf.getReadPointer(1);
  for (int i = 0; i < kBlockSize; ++i)
    CHECK_THAT(static_cast<double>(left[i]),
               WithinAbs(static_cast<double>(right[i]), 1e-6));
}

// ── Drive 0 / 音量 ──────────────────────────────────

namespace {
/// Drive と Mix を一定にして、200Hz を鳴らした最初の 1 ブロックを返す
std::vector<float> renderWithDrive(float drive01, int clipType, float mix) {
  auto eng = makeEngine(300.0f);
  std::array<float, EnvelopeLutManager::lutSize> buf{};
  buf.fill(drive01);
  eng->distLut().bake(buf.data(), EnvelopeLutManager::lutSize);
  buf.fill(mix);
  eng->mixLut().bake(buf.data(), EnvelopeLutManager::lutSize);
  eng->oscillator().setClipType(clipType);
  for (int n = 1; n <= SubOscillator::numHarmonics; ++n)
    eng->oscillator().setHarmonicGain(n, 1.0f);
  eng->triggerNote(0);
  return renderOneBlock(*eng, kBlockSize);
}

float rms(const std::vector<float> &v) {
  float sum = 0.0f;
  for (const float s : v)
    sum += s * s;
  return std::sqrt(sum / static_cast<float>(v.size()));
}
} // namespace

// Drive 0 のサイン波が、ClipType によらず歪みも音量低下もなく出ることを確認する
TEST_CASE("SubEngine: zero drive outputs a clean full-scale sine",
          "[sub_engine]") {
  for (int clipType = 0; clipType <= 2; ++clipType) {
    const auto out = renderWithDrive(0.0f, clipType, 0.0f);
    float diff = 0.0f;
    for (std::size_t i = 0; i < out.size(); ++i)
      diff = std::max(
          diff, std::abs(out[i] - std::sin(juce::MathConstants<float>::twoPi *
                                           kDefaultFreqHz *
                                           static_cast<float>(i) /
                                           static_cast<float>(kSampleRate))));
    CHECK(diff < 1e-3f);
  }
}

// Tone1〜4 をすべて 100% にしても ±1.0 を超えず、
// Drive を上げたときに Drive 0 より小さくならないことを確認する
TEST_CASE("SubEngine: loud tones stay bounded and do not drop with drive",
          "[sub_engine]") {
  for (int clipType = 0; clipType <= 2; ++clipType) {
    INFO("clip type " << clipType);
    const auto clean = renderWithDrive(0.0f, clipType, 1.0f);
    CHECK(absPeak(clean) <= 1.0f);
    for (const float drive01 : {0.02f, 0.1f, 0.25f, 0.5f, 1.0f}) {
      const auto out = renderWithDrive(drive01, clipType, 1.0f);
      CHECK(absPeak(out) <= 1.0f);
      CHECK(rms(out) >= rms(clean) * 0.999f);
    }
  }
}

// ── エンベロープの読み出し ──────────────────────────

// エンベロープの値が階段状に変わらないこと。振幅がゆっくり下がる間、
// 隣り合うサンプルの比が、傾きから求めた値と合うことを確認する
TEST_CASE("SubEngine: envelope is read without steps", "[sub_engine]") {
  constexpr float lengthMs = 2000.0f; // 1 点が複数サンプルにまたがる長さ
  auto render = [](bool ramp) {
    auto eng = makeEngine(lengthMs);
    std::array<float, EnvelopeLutManager::lutSize> amp{};
    for (int i = 0; i < EnvelopeLutManager::lutSize; ++i)
      amp[static_cast<size_t>(i)] =
          ramp ? 1.0f - static_cast<float>(i) /
                            static_cast<float>(EnvelopeLutManager::lutSize - 1)
               : 1.0f;
    eng->envLut().bake(amp.data(), EnvelopeLutManager::lutSize);
    eng->envLut().setDurationMs(lengthMs);
    eng->triggerNote();
    return renderOneBlock(*eng);
  };
  const auto flat = render(false);
  const auto ramped = render(true);

  for (size_t i = 0; i < flat.size(); ++i) {
    const float ms =
        static_cast<float>(i) * 1000.0f / static_cast<float>(kSampleRate);
    CHECK_THAT(ramped[i], WithinAbs(flat[i] * (1.0f - ms / lengthMs), 2e-6));
  }
}

// ── 開始位相 ────────────────────────────────────────

// 開始位相を変えた波形が、元の波形をその角度だけ先へ進めたものと一致し、
// 発音のタイミングは変わらないことを確認する（倍音もずれないこと）
TEST_CASE("SubEngine: start phase advances the whole waveform",
          "[sub_engine]") {
  constexpr float hz = 220.5f;    // 1 周期 = 200 サンプル
  constexpr int fadeSamples = 45; // 1ms
  std::array<float, EnvelopeLutManager::lutSize> mix{};

  for (const auto shape : {WaveShape::Tri, WaveShape::Square, WaveShape::Saw})
    for (const float mixValue : {-1.0f, 1.0f}) {
      auto render = [&](float deg) {
        auto eng = makeEngine();
        setConstantFreqLut(*eng, hz);
        mix.fill(mixValue);
        eng->mixLut().bake(mix.data(), EnvelopeLutManager::lutSize);
        eng->oscillator().setWaveShape(shape);
        for (int n = 1; n <= SubOscillator::numHarmonics; ++n)
          eng->oscillator().setHarmonicGain(n, 0.1f * static_cast<float>(n));
        eng->setStartPhaseDeg(deg);
        eng->triggerNote(0);
        return renderOneBlock(*eng);
      };
      const auto base = render(0.0f);
      const auto shifted = render(90.0f);
      CHECK_THAT(shifted.front(), WithinAbs(0.0f, 1e-6f));
      float diff = 0.0f;
      for (int i = fadeSamples; i < kBlockSize - 50; ++i)
        diff = std::max(diff, std::abs(shifted[static_cast<std::size_t>(i)] -
                                       base[static_cast<std::size_t>(i + 50)]));
      CHECK(diff < 0.02f);
      // 360° は 0° と同じで、フェードインも掛からない
      CHECK(render(360.0f) == base);
    }
}
