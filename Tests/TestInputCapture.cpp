#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "GUI/InputCapture.h"
#include "ParamIDs.h"
#include "PluginProcessor.h"

#include <array>
#include <cmath>
#include <numbers>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace {
constexpr double kSampleRate = 48000.0;
constexpr int kBlock = 256;

void feed(InputCapture &capture, const std::vector<float> &samples,
          std::size_t triggerAt, std::size_t noteLength) {
  for (std::size_t i = 0; i < samples.size(); ++i)
    capture.push(samples[i], i == triggerAt, noteLength);
}

/// 60Hz のキックのような減衰音。start より前は無音
float kick(int i, int start) {
  if (i < start)
    return 0.0f;
  const double t = (i - start) / kSampleRate;
  return static_cast<float>(0.8 * std::exp(-t * 12.0) *
                            std::cos(2.0 * std::numbers::pi * 60.0 * t));
}
} // namespace

TEST_CASE("InputCapture: note starts at the trigger", "[InputCapture]") {
  InputCapture capture;
  feed(capture, {0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f}, 2, 3);

  const auto wave = capture.get({});
  REQUIRE(wave != nullptr);
  REQUIRE(wave->samples.size() == 3);
  CHECK_THAT(wave->samples[0], WithinAbs(0.3f, 1e-6f));
  CHECK_THAT(wave->samples[2], WithinAbs(0.5f, 1e-6f));
}

TEST_CASE("InputCapture: nothing to show until a note is complete",
          "[InputCapture]") {
  InputCapture capture;
  capture.push(0.5f, false, 4); // トリガーなし
  CHECK(capture.get({}) == nullptr);
  capture.push(0.5f, true, 4); // 録っている途中
  CHECK(capture.get({}) == nullptr);
}

TEST_CASE("InputCapture: retrigger ends the previous note", "[InputCapture]") {
  InputCapture capture;
  capture.push(0.1f, true, 100);
  capture.push(0.2f, false, 100);
  capture.push(0.7f, true, 100);

  const auto wave = capture.get({});
  REQUIRE(wave != nullptr);
  REQUIRE(wave->samples.size() == 2);
  CHECK_THAT(wave->samples[1], WithinAbs(0.2f, 1e-6f));
}

TEST_CASE("InputCapture: re-renders only when something changed",
          "[InputCapture]") {
  InputCapture capture;
  const std::vector<float> input(64, 0.5f);
  feed(capture, input, 0, 64);

  WaveformUtils::ChainSettings settings;
  const auto first = capture.get(settings);
  CHECK(capture.get(settings) == first);

  settings.hpf.freq = 200.0f; // 鳴らし直さなくても反映される
  const auto filtered = capture.get(settings);
  CHECK(filtered != first);
  CHECK(std::abs(filtered->samples.back()) < 0.5f);

  feed(capture, input, 0, 64);
  CHECK(capture.get(settings) != filtered);
}

TEST_CASE("InputCapture: sample rate change discards the note",
          "[InputCapture]") {
  InputCapture capture;
  feed(capture, {0.1f, 0.2f}, 0, 2);
  capture.setSampleRate(96000.0);
  CHECK(capture.get({}) == nullptr);
}

// 実際のプラグインに入力を流し、録った波形が Direct の出力と
// 同じ位置・同じ形になることを確かめる
TEST_CASE("InputCapture: matches the passthrough output of the processor",
          "[InputCapture]") {
  const bool useMidi = GENERATE(false, true);
  BoomBabyAudioProcessor p;
  auto set = [&p](const char *id, float v) {
    p.getAPVTS().getRawParameterValue(id)->store(v);
  };
  set(ParamIDs::directMode, 0.0f);
  set(ParamIDs::directMute, 0.0f);
  set(ParamIDs::directGain, 0.0f);
  set(ParamIDs::directAmp, 100.0f);
  set(ParamIDs::directDecay, 200.0f);
  set(ParamIDs::directHpfFreq, 80.0f);
  set(ParamIDs::directThreshold, useMidi ? 0.0f : -24.0f);
  set(ParamIDs::subMute, 1.0f);
  set(ParamIDs::clickMute, 1.0f);
  set(ParamIDs::masterGain, 0.0f);
  p.setRateAndBufferSizeDetails(kSampleRate, kBlock);
  p.prepareToPlay(kSampleRate, kBlock);

  WaveformUtils::ChainSettings settings;
  settings.hpf.freq = 80.0f;
  settings.hpf.q =
      p.getAPVTS().getRawParameterValue(ParamIDs::directHpfQ)->load();
  constexpr std::array slopes{12, 24, 48};
  settings.hpf
      .stages = WaveformUtils::slopeToStages(slopes[static_cast<std::size_t>(
      p.getAPVTS().getRawParameterValue(ParamIDs::directHpfSlope)->load())]);

  InputCapture capture;
  capture.setSampleRate(kSampleRate);
  constexpr std::size_t noteLength = 9600; // 200ms
  constexpr int kickStart = 700;           // ブロックの途中
  std::vector<float> output;
  int triggers = 0;
  std::size_t triggerPos = 0;
  std::size_t received = 0;
  for (int block = 0; block < 60; ++block) {
    juce::AudioBuffer<float> buffer(2, kBlock);
    for (int i = 0; i < kBlock; ++i) {
      const float s = kick(block * kBlock + i, kickStart);
      buffer.setSample(0, i, s);
      buffer.setSample(1, i, s);
    }
    juce::MidiBuffer midi;
    if (useMidi && block == kickStart / kBlock)
      midi.addEvent(juce::MidiMessage::noteOn(1, 36, 1.0f), kickStart % kBlock);
    p.processBlock(buffer, midi);
    output.insert(output.end(), buffer.getReadPointer(0),
                  buffer.getReadPointer(0) + kBlock);
    p.inputMonitor().drain([&](const auto &frame) {
      if (frame.isTrigger) {
        ++triggers;
        triggerPos = received;
      }
      ++received;
      capture.push(frame.sample, frame.isTrigger, noteLength);
    });
  }

  REQUIRE(received == output.size());
  REQUIRE(triggers == 1);
  if (useMidi)
    CHECK(triggerPos == static_cast<std::size_t>(kickStart));
  const auto wave = capture.get(settings);
  REQUIRE(wave != nullptr);
  REQUIRE(wave->samples.size() == noteLength);

  // 頭 0.5ms のランプと末尾 5ms のフェードを除いて比べる
  float maxDiff = 0.0f;
  float peak = 0.0f;
  for (std::size_t i = 48; i < noteLength - 300; ++i) {
    maxDiff =
        std::max(maxDiff, std::abs(wave->samples[i] - output[triggerPos + i]));
    peak = std::max(peak, std::abs(output[triggerPos + i]));
  }
  CHECK(peak > 0.05f);
  CHECK(maxDiff < 1e-4f);
}
