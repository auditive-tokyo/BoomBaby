#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "GUI/PhaseCancellation.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using Catch::Matchers::WithinAbs;
using PhaseCancellation::Analyser;
using PhaseCancellation::Map;
using PhaseCancellation::Preview;
using WaveformUtils::RenderedWave;

namespace {
constexpr double kRate = 48000.0;
constexpr double kTwoPi = juce::MathConstants<double>::twoPi;

/// 前後 10ms をなめらかにした正弦波
std::vector<float> tone(double hz, double phaseDeg, float gain = 0.5f,
                        double seconds = 0.4, double rate = kRate) {
  std::vector<float> out(static_cast<std::size_t>(seconds * rate));
  for (std::size_t i = 0; i < out.size(); ++i) {
    const double t = static_cast<double>(i) / rate;
    const double edge = std::min({1.0, t / 0.01, (seconds - t) / 0.01});
    out[i] = gain * static_cast<float>(
                        edge * std::sin(kTwoPi * (hz * t + phaseDeg / 360.0)));
  }
  return out;
}

/// 区間 [from, to] 秒の {最小, 最大} の濃さ
std::pair<float, float> extent(const Map &map, double from, double to) {
  const auto at = [&map](double sec) {
    return map.strength.begin() +
           static_cast<std::ptrdiff_t>(std::round(sec / map.stepSec));
  };
  const auto [mn, mx] = std::minmax_element(at(from), at(to));
  return {*mn, *mx};
}

std::shared_ptr<const RenderedWave> wave(std::vector<float> samples) {
  return std::make_shared<const RenderedWave>(
      RenderedWave{std::move(samples), kRate});
}

Preview::Settings flatSettings() {
  Preview::Settings s;
  s.directAmp.fill(1.0f);
  s.directDurationMs = 400.0f;
  return s;
}
} // namespace

// 低い音でも高い音でも、位相差だけで結果が決まることを確認する
TEST_CASE("PhaseCancellation: depends on phase, not on pitch",
          "[phase_cancellation]") {
  Analyser analyser;
  for (const double hz : {25.0, 30.0, 40.0, 50.0, 80.0}) {
    INFO(hz << " Hz");
    const auto sub = tone(hz, 0.0);
    const auto strength = [&](double phaseDeg) {
      return extent(analyser.analyse(sub, tone(hz, phaseDeg), kRate), 0.1, 0.3);
    };
    CHECK(strength(0.0).second == 0.0f);
    CHECK(strength(90.0).second == 0.0f); // 増減なし
    CHECK(strength(180.0).first == 1.0f);
    // 120° ずれ = -3.01dB → (3.01 - 2) / 4
    const auto [mn, mx] = strength(120.0);
    CHECK_THAT(mn, WithinAbs(0.2526f, 0.03f));
    CHECK_THAT(mx, WithinAbs(0.2526f, 0.03f));
  }
}

// 途中から逆相になるとき、その場所だけが赤くなることを確認する
TEST_CASE("PhaseCancellation: marks only the cancelled part",
          "[phase_cancellation]") {
  const auto sub = tone(50.0, 0.0);
  auto direct = tone(50.0, 0.0);
  for (std::size_t i = direct.size() / 2; i < direct.size(); ++i)
    direct[i] = -direct[i];
  const auto map = Analyser{}.analyse(sub, direct, kRate);
  CHECK(extent(map, 0.0, 0.18).second == 0.0f);
  CHECK(extent(map, 0.22, 0.38).first == 1.0f);
}

TEST_CASE("PhaseCancellation: same result at any sample rate and level",
          "[phase_cancellation]") {
  Analyser analyser;
  for (const double rate : {44100.0, 48000.0, 96000.0, 192000.0})
    for (const float gain : {0.5f, 0.005f}) {
      INFO(rate << " Hz, gain " << gain);
      const auto map =
          analyser.analyse(tone(40.0, 0.0, gain, 0.4, rate),
                           tone(40.0, 120.0, gain, 0.4, rate), rate);
      CHECK_THAT(map.peak(0.2f, 0.2f), WithinAbs(0.2526f, 0.03f));
    }
}

// 打ち消しと呼べない場合に赤くならないことを確認する
TEST_CASE("PhaseCancellation: ignores harmless cases", "[phase_cancellation]") {
  Analyser analyser;
  const auto sub = tone(50.0, 0.0);
  const auto highest = [&](const std::vector<float> &a,
                           const std::vector<float> &b) {
    const auto map = analyser.analyse(a, b, kRate);
    return std::ranges::max(map.strength);
  };
  // Direct がずっと小さい（-20dB）
  CHECK(highest(sub, tone(50.0, 180.0, 0.05f)) == 0.0f);
  // 低音ではなく高い音だけの打ち消し
  CHECK(highest(tone(2000.0, 0.0), tone(2000.0, 180.0)) < 0.01f);
  // 片方、または両方が無音
  const std::vector<float> silence(sub.size());
  CHECK(highest(sub, silence) == 0.0f);
  CHECK(highest(silence, silence) == 0.0f);
  CHECK(analyser.analyse({}, sub, kRate).strength.empty());
}

TEST_CASE("PhaseCancellation: strength follows depth and loudness",
          "[phase_cancellation]") {
  CHECK(Analyser::strengthOf(-2.0f, 0.0f) == 0.0f);
  CHECK_THAT(Analyser::strengthOf(-4.0f, 0.0f), WithinAbs(0.5f, 1e-6f));
  CHECK(Analyser::strengthOf(-20.0f, -18.0f) == 1.0f);
  CHECK_THAT(Analyser::strengthOf(-20.0f, -24.0f), WithinAbs(0.5f, 1e-6f));
  CHECK(Analyser::strengthOf(-20.0f, -30.0f) == 0.0f);
}

TEST_CASE("PhaseCancellation: Map peak", "[phase_cancellation]") {
  const Map map{{0.0f, 0.2f, 0.9f, 0.1f}, 0.001};
  CHECK(map.peak(0.0f, 0.001f) == 0.2f);
  CHECK(map.peak(0.0f, 0.01f) == 0.9f);
  CHECK(map.peak(0.003f, 0.003f) == 0.1f);
  CHECK(map.peak(0.01f, 0.02f) == 0.0f);
  CHECK(Map{}.peak(0.0f, 1.0f) == 0.0f);
}

// フェーダーと Direct の Amp が反映され、変わったときだけ計算し直すこと
TEST_CASE("PhaseCancellation: Preview applies levels and caches",
          "[phase_cancellation]") {
  Preview preview;
  const auto sub = wave(tone(50.0, 0.0));
  const auto direct = wave(tone(50.0, 180.0));
  auto settings = flatSettings();
  CHECK(preview.get(sub, nullptr, settings) == nullptr);
  CHECK(preview.get(nullptr, direct, settings) == nullptr);

  const auto first = preview.get(sub, direct, settings);
  CHECK(first->peak(0.2f, 0.2f) == 1.0f);
  CHECK(preview.get(sub, direct, settings) == first);

  settings.directGainDb = -30.0f;
  const auto quiet = preview.get(sub, direct, settings);
  CHECK(quiet != first);
  CHECK(quiet->peak(0.2f, 0.2f) == 0.0f);

  // 両方を同じだけ下げても、打ち消し方は変わらない
  settings.subGainDb = -30.0f;
  CHECK(preview.get(sub, direct, settings)->peak(0.2f, 0.2f) == 1.0f);

  settings = flatSettings();
  settings.directAmp.fill(0.0f);
  CHECK(preview.get(sub, direct, settings)->peak(0.2f, 0.2f) == 0.0f);

  settings = flatSettings();
  settings.directDurationMs = 100.0f; // Decay の後ろは鳴らない
  const auto shortDirect = preview.get(sub, direct, settings);
  CHECK(shortDirect->peak(0.05f, 0.05f) == 1.0f);
  CHECK(shortDirect->peak(0.2f, 0.2f) == 0.0f);
}
