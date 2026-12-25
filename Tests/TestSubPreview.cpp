#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "GUI/SubPreview.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace {
constexpr double kRate = 48000.0;
constexpr int kBlock = 480; // SubPreview 内部と違うブロック長で比べる
constexpr int kLut = EnvelopeLutManager::lutSize;

/// 始点から終点へ直線で変化する LUT を書き込む
void bakeRamp(EnvelopeLutManager &lut, float from, float to, float durationMs) {
  std::array<float, kLut> buf{};
  for (int i = 0; i < kLut; ++i)
    buf[static_cast<std::size_t>(i)] =
        std::lerp(from, to, static_cast<float>(i) / (kLut - 1));
  lut.setDurationMs(durationMs);
  lut.bake(buf.data(), kLut);
}

/// すべての設定を既定値から変えたエンジンを用意する
void configure(SubEngine &e, WaveShape shape, int clipType, float mixTo) {
  e.prepareToPlay(kRate, kBlock);
  bakeRamp(e.envLut(), 1.3f, 0.2f, 180.0f);
  bakeRamp(e.freqLut(), 900.0f, 45.0f, 60.0f);
  bakeRamp(e.distLut(), 0.6f, 0.1f, 120.0f);
  bakeRamp(e.mixLut(), 0.0f, mixTo, 90.0f);
  for (int n = 1; n <= SubOscillator::numHarmonics; ++n)
    e.oscillator().setHarmonicGain(n, 0.15f * static_cast<float>(n));
  e.oscillator().setWaveShape(shape);
  e.oscillator().setClipType(clipType);
  e.setLengthMs(200.0f);
  e.setStartPhaseDeg(225.0f);
}

std::vector<float> play(SubEngine &e, int numSamples) {
  std::vector<float> out;
  juce::AudioBuffer<float> buf(2, kBlock);
  e.triggerNote(0);
  while (static_cast<int>(out.size()) < numSamples) {
    buf.clear();
    e.render(buf, kBlock, true, kRate);
    out.insert(out.end(), e.scratchData(), e.scratchData() + kBlock);
  }
  return out;
}

float maxDifference(const std::vector<float> &a, const std::vector<float> &b) {
  float diff = 0.0f;
  for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i)
    diff = std::max(diff, std::abs(a[i] - b[i]));
  return diff;
}
} // namespace

// 全波形 × 全 ClipType × Mix の両側で、表示用の波形が
// 再生中のエンジンの出力と一致することを確認する
TEST_CASE("SubPreview: matches SubEngine output", "[sub_preview]") {
  using enum WaveShape;
  SubPreview preview;
  SubEngine live;
  for (const auto shape : {Sine, Tri, Square, Saw})
    for (int clipType = 0; clipType < 3; ++clipType)
      for (const float mixTo : {-1.0f, 1.0f}) {
        configure(live, shape, clipType, mixTo);
        const auto wave = preview.get(live, kRate);
        REQUIRE(wave->samples.size() == 9600); // 200ms
        const auto actual = play(live, 9600);
        CHECK(*std::ranges::max_element(actual) > 0.3f);
        CHECK(maxDifference(wave->samples, actual) < 2e-3f);
      }
}

// Sub の length より後ろは無音として描かれることを確認する
TEST_CASE("SubPreview: silent after the note length", "[sub_preview]") {
  SubEngine live;
  configure(live, WaveShape::Tri, 2, -1.0f);
  live.setLengthMs(100.0f);
  SubPreview preview;
  const auto wave = preview.get(live, kRate);
  CHECK(wave->samples.size() == 4800);
  CHECK_THAT(wave->samples.back(), WithinAbs(0.0f, 1e-3f));
  CHECK(wave->range(0.11f, 0.2f) == std::pair{0.0f, 0.0f});
}

// フェーダーは表示に影響せず、音色の設定が変わったときだけ作り直すことを確認する
TEST_CASE("SubPreview: caches until the sound changes", "[sub_preview]") {
  SubEngine live;
  configure(live, WaveShape::Tri, 0, -1.0f);
  SubPreview preview;
  auto last = preview.get(live, kRate);
  CHECK(preview.get(live, kRate) == last);
  live.setGainDb(-12.0f);
  CHECK(preview.get(live, kRate) == last);

  auto expectRebuilt = [&](const char *what, double rate) {
    INFO(what);
    const auto now = preview.get(live, rate);
    CHECK(now != last);
    last = now;
  };
  live.oscillator().setWaveShape(WaveShape::Saw);
  expectRebuilt("shape", kRate);
  live.oscillator().setClipType(1);
  expectRebuilt("clip type", kRate);
  live.oscillator().setHarmonicGain(3, 0.9f);
  expectRebuilt("harmonic gain", kRate);
  live.setLengthMs(150.0f);
  expectRebuilt("length", kRate);
  live.setStartPhaseDeg(90.0f);
  expectRebuilt("start phase", kRate);
  bakeRamp(live.envLut(), 0.5f, 0.0f, 150.0f);
  expectRebuilt("amp", kRate);
  bakeRamp(live.freqLut(), 80.0f, 40.0f, 150.0f);
  expectRebuilt("freq", kRate);
  bakeRamp(live.distLut(), 0.0f, 0.0f, 150.0f);
  expectRebuilt("dist", kRate);
  bakeRamp(live.mixLut(), 0.5f, 0.0f, 150.0f);
  expectRebuilt("mix", kRate);
  expectRebuilt("sample rate", 96000.0);
  CHECK(last->samples.size() == 14400);
}
