#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "DSP/ClickEngine.h"
#include "DSP/DirectEngine.h"
#include "GUI/WaveformUtils.h"

#include <array>
#include <cmath>
#include <memory>
#include <vector>

using Catch::Matchers::WithinAbs;
using WaveformUtils::PreviewSettings;

namespace {
constexpr double kHostRate = 48000.0;
constexpr double kFileRate = 44100.0;
constexpr int kBlockSize = 512;
constexpr float kTwoPi = juce::MathConstants<float>::twoPi;

/// L/R で内容の異なるテスト信号（低音 + 倍音、減衰付き）
juce::AudioBuffer<float> makeKick(double seconds) {
  const auto n = static_cast<int>(seconds * kFileRate);
  juce::AudioBuffer<float> buf(2, n);
  for (int i = 0; i < n; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(kFileRate);
    const float env = std::exp(-t * 6.0f);
    const float low = std::sin(kTwoPi * 55.0f * t);
    const float high = std::sin(kTwoPi * 900.0f * t);
    buf.setSample(0, i, 0.8f * env * (0.8f * low + 0.2f * high));
    buf.setSample(1, i, 0.6f * env * (0.6f * low - 0.4f * high));
  }
  return buf;
}

juce::AudioBuffer<float> makeSine(float hz, double seconds) {
  const auto n = static_cast<int>(seconds * kFileRate);
  juce::AudioBuffer<float> buf(2, n);
  for (int ch = 0; ch < 2; ++ch)
    for (int i = 0; i < n; ++i)
      buf.setSample(ch, i,
                    0.1f * std::sin(kTwoPi * hz * static_cast<float>(i) /
                                    static_cast<float>(kFileRate)));
  return buf;
}

/// 32bit float WAV に書き出し、エンジンに読ませる
void loadInto(SamplePlayer &sampler, const juce::AudioBuffer<float> &buf) {
  const juce::TemporaryFile tmp(".wav");
  std::unique_ptr<juce::OutputStream> stream(
      std::make_unique<juce::FileOutputStream>(tmp.getFile()));
  juce::WavAudioFormat wav;
  auto writer = wav.createWriterFor(
      stream, juce::AudioFormatWriterOptions{}
                  .withSampleRate(kFileRate)
                  .withNumChannels(2)
                  .withBitsPerSample(32)
                  .withSampleFormat(juce::AudioFormatWriterOptions::
                                        SampleFormat::floatingPoint));
  REQUIRE(writer != nullptr);
  writer->writeFromAudioSampleBuffer(buf, 0, buf.getNumSamples());
  writer.reset();
  sampler.loadSample(tmp.getFile());
  REQUIRE(sampler.isLoaded());
}

/// エンジンの実出力（scratchData = フィルタ後のモノ）を numBlocks 分集める
template <typename Engine>
std::vector<float> renderEngine(Engine &engine, int numBlocks) {
  std::vector<float> out;
  juce::AudioBuffer<float> buf(2, kBlockSize);
  engine.triggerNote(0);
  for (int b = 0; b < numBlocks; ++b) {
    buf.clear();
    engine.render(buf, kBlockSize, true, kHostRate);
    out.insert(out.end(), engine.scratchData(),
               engine.scratchData() + kBlockSize);
  }
  return out;
}

float maxDifference(const std::vector<float> &a, const std::vector<float> &b) {
  float diff = 0.0f;
  for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i)
    diff = std::max(diff, std::abs(a[i] - b[i]));
  return diff;
}

float peak(const WaveformUtils::RenderedWave &w, float startSec, float endSec) {
  const auto [mn, mx] = w.range(startSec, endSec);
  return std::max(-mn, mx);
}

PreviewSettings makeSettings(int clipType) {
  PreviewSettings s;
  s.sampleRate = kHostRate;
  s.pitchSemitones = -5.0f;
  s.durationMs = 300.0f;
  s.chain.hpf = {60.0f, 0.71f, 2};
  s.chain.lpf = {3000.0f, 1.8f, 1};
  s.chain.driveDb = 6.0f;
  s.chain.clipType = clipType;
  return s;
}

template <typename Engine>
void applySettings(Engine &e, const PreviewSettings &s) {
  e.setGainDb(0.0f);
  e.setPitchSemitones(s.pitchSemitones);
  e.sampler().setStartMs(s.startMs);
  e.setDriveDb(s.chain.driveDb);
  e.setClipType(s.chain.clipType);
  e.setHpfFreq(s.chain.hpf.freq);
  e.setHpfQ(s.chain.hpf.q);
  e.setHpfSlope(s.chain.hpf.stages * 12);
  e.setLpfFreq(s.chain.lpf.freq);
  e.setLpfQ(s.chain.lpf.q);
  e.setLpfSlope(s.chain.lpf.stages * 12);
}
} // namespace

// ─── DSP との一致 ───────────────────────────────────────────────

// プレビュー波形が DirectEngine の実出力と一致することを確認する
TEST_CASE("WaveformUtils: preview matches DirectEngine output",
          "[waveform_utils]") {
  const auto source = makeKick(1.0);
  for (int i = 0; i < 9; ++i) {
    constexpr std::array drives{0.0f, 2.0f, 12.0f}; // バイパス / 混合 / 全体
    auto settings = makeSettings(i % 3);
    settings.chain.driveDb = drives[static_cast<std::size_t>(i / 3)];
    settings.startMs = static_cast<float>(i % 2) * 7.3f; // 頭から / 途中から
    DirectEngine engine;
    engine.prepareToPlay(kHostRate, kBlockSize);
    engine.setMaxDurationMs(settings.durationMs);
    applySettings(engine, settings);
    loadInto(engine.sampler(), source);

    // 末尾 5ms のフェードに入る前（約 245ms）まで比較
    const auto actual = renderEngine(engine, 23);
    const auto preview =
        WaveformUtils::renderSample(source, kFileRate, settings);
    REQUIRE(preview.samples.size() > actual.size());
    CHECK(maxDifference(preview.samples, actual) < 1e-3f);
  }
}

// プレビュー波形が ClickEngine（Sample モード）の実出力と一致することを確認する
TEST_CASE("WaveformUtils: preview matches ClickEngine output",
          "[waveform_utils]") {
  const auto source = makeKick(1.0);
  auto settings = makeSettings(0);
  settings.startMs = 7.3f;
  ClickEngine engine;
  engine.prepareToPlay(kHostRate, kBlockSize);
  engine.setMode(2);
  engine.setSampleDecayMs(settings.durationMs);
  applySettings(engine, settings);
  loadInto(engine.sampler(), source);

  const auto actual = renderEngine(engine, 23);
  const auto preview = WaveformUtils::renderSample(source, kFileRate, settings);
  REQUIRE(preview.samples.size() > actual.size());
  CHECK(maxDifference(preview.samples, actual) < 1e-3f);
}

// ─── フィルタの効き ─────────────────────────────────────────────

// 表示上のフィルタの効きが、サンプルの長さに左右されないことを確認する
// （旧実装は min/max に掛けており、長いサンプルほど効かなかった）
TEST_CASE("WaveformUtils: filters act on real frequencies",
          "[waveform_utils]") {
  PreviewSettings bypass;
  PreviewSettings hpf;
  hpf.chain.hpf = {240.0f, 0.707f, 1}; // 60Hz の 2 オクターブ上 → 約 -24dB
  PreviewSettings lpf;
  lpf.chain.lpf = {240.0f, 0.707f, 1};

  for (const double seconds : {0.5, 10.0}) {
    const auto source = makeSine(60.0f, seconds);
    auto level = [&source](const PreviewSettings &s) {
      const auto w = WaveformUtils::renderSample(source, kFileRate, s);
      return peak(w, 0.15f, 0.25f); // 立ち上がりの過渡を避けて測る
    };
    const float dry = level(bypass);
    CHECK_THAT(dry, WithinAbs(0.1f, 0.002f));
    CHECK_THAT(level(hpf) / dry, WithinAbs(1.0f / 16.0f, 0.005f));
    CHECK_THAT(level(lpf) / dry, WithinAbs(1.0f, 0.02f));
  }
}

// ─── range / 端の処理 ───────────────────────────────────────────

// 区間の min/max が正しく、サンプル間隔より狭い区間でも途切れないことを確認する
TEST_CASE("WaveformUtils: range covers peaks and interpolates",
          "[waveform_utils]") {
  const WaveformUtils::RenderedWave w{{0.0f, 1.0f, -0.5f, 0.5f}, 1000.0};

  const auto [mn, mx] = w.range(0.0f, 0.0029f);
  CHECK_THAT(mx, WithinAbs(1.0f, 1e-6f));
  CHECK_THAT(mn, WithinAbs(-0.5f, 1e-6f));

  const auto narrow = w.range(0.0004f, 0.0005f);
  CHECK_THAT(narrow.second, WithinAbs(0.5f, 1e-4f));

  // 波形の外は無音
  CHECK(w.range(0.01f, 0.02f) == std::pair{0.0f, 0.0f});
  CHECK(w.range(-0.02f, -0.01f) == std::pair{0.0f, 0.0f});
}

// Decay またはサンプル長の短い方で終わることを確認する
TEST_CASE("WaveformUtils: preview length is limited", "[waveform_utils]") {
  PreviewSettings s;
  s.sampleRate = kHostRate;
  s.durationMs = 100.0f;
  const auto longer = makeSine(60.0f, 1.0);
  CHECK(WaveformUtils::renderSample(longer, kFileRate, s).samples.size() ==
        4800);
  const auto shorter = makeSine(60.0f, 0.05);
  CHECK(WaveformUtils::renderSample(shorter, kFileRate, s).samples.size() ==
        2400);

  const juce::AudioBuffer<float> empty;
  CHECK(WaveformUtils::renderSample(empty, kFileRate, s).samples.empty());
}

// 末尾フェードが DSP（computeAmp）と一致することを確認する
TEST_CASE("WaveformUtils: fadeOutGain matches the DSP envelope",
          "[waveform_utils]") {
  std::array<float, EnvelopeLutManager::lutSize> lut{};
  lut.fill(1.0f);
  for (const float ms : {0.0f, 200.0f, 295.0f, 297.5f, 300.0f, 310.0f})
    CHECK_THAT(WaveformUtils::fadeOutGain(ms, 300.0f),
               WithinAbs(EnvelopeLutManager::computeAmp(lut, 300.0f, ms),
                         1e-6f));
}

// ─── キャッシュ ─────────────────────────────────────────────────

// 設定が同じなら再計算せず、設定かサンプルが変われば作り直すことを確認する
TEST_CASE("WaveformUtils: SamplePreview caches by settings",
          "[waveform_utils]") {
  WaveformUtils::SamplePreview preview;
  PreviewSettings s;
  CHECK_FALSE(preview.hasSource());
  CHECK(preview.get(s) == nullptr);

  preview.setSource(
      std::make_shared<juce::AudioBuffer<float>>(makeSine(60.0f, 0.2)),
      kFileRate);
  const auto first = preview.get(s);
  REQUIRE(first != nullptr);
  CHECK(preview.get(s) == first);

  s.chain.hpf.freq = 200.0f;
  const auto second = preview.get(s);
  CHECK(second != first);
  s.startMs = 5.0f;
  CHECK(preview.get(s) != second);

  preview.setSource(
      std::make_shared<juce::AudioBuffer<float>>(makeSine(90.0f, 0.2)),
      kFileRate);
  CHECK(preview.get(s) != second);

  preview.clear();
  CHECK_FALSE(preview.hasSource());
  CHECK(preview.get(s) == nullptr);
}

// スロープと段数の対応が DSP と同じことを確認する
TEST_CASE("WaveformUtils: slopeToStages", "[waveform_utils]") {
  CHECK(WaveformUtils::slopeToStages(12) == 1);
  CHECK(WaveformUtils::slopeToStages(24) == 2);
  CHECK(WaveformUtils::slopeToStages(48) == 4);
}
