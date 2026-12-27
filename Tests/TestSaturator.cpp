#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "DSP/Saturator.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using namespace Catch::Matchers;

namespace {
constexpr double kRate = 48000.0;
constexpr int kPeriod = 960; // 50Hz
constexpr float kTwoPi = juce::MathConstants<float>::twoPi;

/// 位相 0〜1 の関数から 50Hz の波形を 0.5 秒分つくる
std::vector<float> makeWave(const std::function<float(float)> &shape) {
  std::vector<float> out(static_cast<std::size_t>(kPeriod * 25));
  for (std::size_t i = 0; i < out.size(); ++i)
    out[i] = shape(static_cast<float>(i % kPeriod) / kPeriod);
  return out;
}

float sine(float phase) { return std::sin(kTwoPi * phase); }

std::vector<std::pair<std::string, std::vector<float>>> testWaves() {
  return {
      {"sine 1.0", makeWave(sine)},
      {"sine 0.3", makeWave([](float p) { return 0.3f * sine(p); })},
      {"sine 0.05", makeWave([](float p) { return 0.05f * sine(p); })},
      {"saw", makeWave([](float p) { return 2.0f * p - 1.0f; })},
      {"square", makeWave([](float p) { return p < 0.5f ? 1.0f : -1.0f; })},
      {"asymmetric", makeWave([](float p) {
         return 0.6f * sine(p) + 0.4f * std::cos(2.0f * kTwoPi * p);
       })},
  };
}

std::vector<float> drive(const std::vector<float> &in, float driveDb,
                         int clipType) {
  Saturator::Drive d;
  d.prepare(kRate);
  std::vector<float> out;
  out.reserve(in.size());
  for (const float s : in)
    out.push_back(d.process(s, driveDb, clipType));
  return out;
}

struct Level {
  float rms;
  float mean;
};

/// 立ち上がり（直流が抜けるまで）を除いた、整数周期分のレベル
Level measure(const std::vector<float> &v) {
  double square = 0.0;
  double sum = 0.0;
  const std::size_t start = kPeriod * 15;
  for (std::size_t i = start; i < v.size(); ++i) {
    square += static_cast<double>(v[i]) * static_cast<double>(v[i]);
    sum += static_cast<double>(v[i]);
  }
  const auto n = static_cast<double>(v.size() - start);
  return {static_cast<float>(std::sqrt(square / n)),
          static_cast<float>(sum / n)};
}

float absPeak(const std::vector<float> &v) {
  float peak = 0.0f;
  for (const float s : v)
    peak = std::max(peak, std::abs(s));
  return peak;
}
} // namespace

// ─── driveGainFromDb ────────────────────────────────────────

// dB から線形ゲインへの変換が正しいことを確認する
TEST_CASE("Saturator: driveGainFromDb", "[saturator]") {
  CHECK_THAT(Saturator::driveGainFromDb(0.0f), WithinAbs(1.0f, 1e-6f));
  CHECK_THAT(Saturator::driveGainFromDb(20.0f), WithinAbs(10.0f, 1e-4f));
}

// ─── Drive 0dB ──────────────────────────────────────────────

// Drive 0dB は ClipType によらず、±1.0 を超える入力もそのまま通すことを確認する
TEST_CASE("Saturator: zero drive is a true bypass", "[saturator]") {
  Saturator::Drive d;
  d.prepare(kRate);
  for (int type = 0; type <= 2; ++type)
    for (const float s : {-2.5f, -1.0f, -0.3f, 0.0f, 0.001f, 0.7f, 1.0f, 3.0f})
      CHECK(juce::exactlyEqual(d.process(s, 0.0f, type), s));
}

// 0dB からわずかに上げたときに、音量が飛ばないことを確認する
TEST_CASE("Saturator: drive starts smoothly from zero", "[saturator]") {
  Saturator::Drive d;
  d.prepare(kRate);
  for (int type = 0; type <= 2; ++type)
    for (const float s : {-2.5f, -1.0f, -0.3f, 0.0f, 0.7f, 1.0f, 3.0f})
      CHECK_THAT(d.process(s, 0.01f, type), WithinAbs(s, 0.01f));
}

// ─── 音量 ───────────────────────────────────────────────────

// Drive を 0dB から少しずつ上げても、音量が 0dB のときより小さくならず、
// 途中で下がることもなく、±1.0 も超えないことを確認する
TEST_CASE("Saturator: raising drive never lowers the level", "[saturator]") {
  for (const auto &[name, wave] : testWaves())
    for (int type = 0; type <= 2; ++type) {
      INFO(name << ", clip type " << type);
      float previous = measure(wave).rms;
      float largestDrop = 0.0f;
      float peak = 0.0f;
      for (int step = 1; step <= 96; ++step) { // 0.25dB 刻みで 24dB まで
        const auto out = drive(wave, 0.25f * static_cast<float>(step), type);
        const float rms = measure(out).rms;
        largestDrop = std::max(largestDrop, 1.0f - rms / previous);
        peak = std::max(peak, absPeak(out));
        previous = rms;
      }
      CHECK(largestDrop < 1e-4f);
      CHECK(peak <= 1.0f);
    }
}

// 大きすぎる入力でも、十分な Drive では ±1.0 に収まることを確認する
TEST_CASE("Saturator: output is bounded for oversized input", "[saturator]") {
  Saturator::Drive d;
  d.prepare(kRate);
  for (int type = 0; type <= 2; ++type)
    for (const float s : {-100.0f, 100.0f})
      CHECK(std::abs(d.process(s, 24.0f, type)) <= 1.0f + 1e-6f);
}

// ─── Tube ───────────────────────────────────────────────────

// 無音の入力から直流が出ないことを確認する
TEST_CASE("Saturator: silence stays silent", "[saturator]") {
  for (int type = 0; type <= 2; ++type)
    for (const float db : {0.0f, 0.5f, 6.0f, 24.0f})
      CHECK(absPeak(drive(std::vector<float>(1000, 0.0f), db, type)) < 1e-6f);
}

// Tube が偶数倍音を加えつつ、鳴っている間も直流を残さないことを確認する
TEST_CASE("Saturator: Tube adds even harmonics without DC", "[saturator]") {
  for (const float db : {2.0f, 6.0f, 12.0f, 24.0f}) {
    INFO("drive " << db);
    const auto out = drive(makeWave(sine), db, 2);
    CHECK_THAT(measure(out).mean, WithinAbs(0.0f, 0.005f));

    float second = 0.0f;
    for (std::size_t i = kPeriod * 15; i < out.size(); ++i)
      second += out[i] * std::cos(2.0f * kTwoPi *
                                  static_cast<float>(i % kPeriod) / kPeriod);
    CHECK(std::abs(second) * 2.0f / static_cast<float>(kPeriod * 10) > 0.005f);
  }
}

// ─── 安全用リミット ─────────────────────────────────────────

// しきい値まではそのまま通し、その先は単調に ±1.0 へ近づくことを確認する
TEST_CASE("Saturator: safetyLimit is transparent, then bounded",
          "[saturator]") {
  using Saturator::safetyLimit;
  for (const float s : {-0.8f, -0.2f, 0.0f, 0.5f, 0.8f})
    CHECK(juce::exactlyEqual(safetyLimit(s), s));

  float previous = 0.0f;
  for (const float s : {0.5f, 0.8f, 0.81f, 0.9f, 1.0f, 1.5f, 10.0f, 1.0e4f}) {
    const float out = safetyLimit(s);
    CHECK(out >= previous);
    CHECK(out <= 1.0f);
    CHECK(juce::exactlyEqual(safetyLimit(-s), -out));
    previous = out;
  }
}
