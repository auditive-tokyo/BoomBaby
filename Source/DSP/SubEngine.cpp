#include "SubEngine.h"
#include <cmath>

void SubEngine::prepareToPlay(double sampleRate, int samplesPerBlock) {
  osc_.prepareToPlay(sampleRate);
  scratchBuffer_.resize(static_cast<size_t>(samplesPerBlock));
  noteTimeSamples_ = 0.0f;
  startOffset_ = 0;
  envLut_.reset();
  freqLut_.reset();
  distLut_.reset();
  mixLut_.reset();
}

void SubEngine::triggerNote(int sampleOffset) {
  osc_.triggerNote();
  noteTimeSamples_ = 0.0f;
  startOffset_ = sampleOffset;
}

auto SubEngine::settings() const -> Settings {
  auto read = [](const EnvelopeLutManager &lut) {
    return Settings::Lut{lut.getActiveLut(), lut.getDurationMs()};
  };
  Settings s;
  s.amp = read(envLut_);
  s.freq = read(freqLut_);
  s.dist = read(distLut_);
  s.mix = read(mixLut_);
  for (int n = 1; n <= SubOscillator::numHarmonics; ++n)
    s.harmonicGains[static_cast<size_t>(n - 1)] = osc_.getHarmonicGain(n);
  s.shape = osc_.getWaveShape();
  s.clipType = osc_.getClipType();
  s.lengthMs = lengthMs_.load();
  return s;
}

void SubEngine::applySettings(const Settings &s) {
  auto write = [](EnvelopeLutManager &lut, const Settings::Lut &src) {
    lut.setDurationMs(src.durationMs);
    lut.bake(src.values.data(), EnvelopeLutManager::lutSize);
  };
  write(envLut_, s.amp);
  write(freqLut_, s.freq);
  write(distLut_, s.dist);
  write(mixLut_, s.mix);
  for (int n = 1; n <= SubOscillator::numHarmonics; ++n)
    osc_.setHarmonicGain(n, s.harmonicGains[static_cast<size_t>(n - 1)]);
  osc_.setWaveShape(s.shape);
  osc_.setClipType(s.clipType);
  lengthMs_.store(s.lengthMs);
}

void SubEngine::render(juce::AudioBuffer<float> &buffer, int numSamples,
                       bool subPass, double sampleRate) {
  if (!osc_.isActive()) {
    std::fill_n(scratchBuffer_.data(), numSamples, 0.0f);
    return;
  }

  const float gain = juce::Decibels::decibelsToGain(gainDb_.load());
  const int numChannels = buffer.getNumChannels();
  const auto &ampLut = envLut_.getActiveLut();
  const float ampDurMs = envLut_.getDurationMs();
  const auto &pLut = freqLut_.getActiveLut();
  const float freqDurMs = freqLut_.getDurationMs();
  const auto &dLut = distLut_.getActiveLut();
  const float distDurMs = distLut_.getDurationMs();
  const auto &bLut = mixLut_.getActiveLut();
  const float mixDurMs = mixLut_.getDurationMs();
  const auto sr = static_cast<float>(sampleRate);

  const float lengthMs = lengthMs_.load();
  constexpr float fadeOutMs = 5.0f;
  const float fadeStartMs = std::max(0.0f, lengthMs - fadeOutMs);

  for (int sample = 0; sample < numSamples; ++sample) {
    if (startOffset_ > 0) {
      --startOffset_;
      scratchBuffer_[static_cast<size_t>(sample)] = 0.0f;
      continue;
    }

    const float noteTimeMs = noteTimeSamples_ * 1000.0f / sr;

    // One-shot: Length 到達で自動停止
    if (noteTimeMs >= lengthMs) {
      osc_.stopNote();
      std::fill_n(scratchBuffer_.data() + sample,
                  static_cast<size_t>(numSamples - sample), 0.0f);
      break;
    }

    // 末尾 fadeout: half-cosine ゲイン (1.0 → 0.0)
    float fadeGain = 1.0f;
    if (noteTimeMs > fadeStartMs && fadeOutMs > 0.0f) {
      const float t = (noteTimeMs - fadeStartMs) / fadeOutMs;
      fadeGain = 0.5f * (1.0f + std::cos(t * juce::MathConstants<float>::pi));
    }

    // Freq LUT → Hz
    const float freqLutPos =
        (freqDurMs > 0.0f)
            ? (noteTimeMs / freqDurMs) *
                  static_cast<float>(EnvelopeLutManager::lutSize - 1)
            : 0.0f;
    const auto freqLutIdx = std::min(static_cast<int>(freqLutPos),
                                     EnvelopeLutManager::lutSize - 1);
    const float freqHz = pLut[static_cast<size_t>(freqLutIdx)];
    osc_.setFrequencyHz(freqHz);

    // Saturate LUT → drive01
    const float distLutPos =
        (distDurMs > 0.0f)
            ? (noteTimeMs / distDurMs) *
                  static_cast<float>(EnvelopeLutManager::lutSize - 1)
            : 0.0f;
    const auto distLutIdx =
        std::min(static_cast<int>(distLutPos), EnvelopeLutManager::lutSize - 1);
    osc_.setDist(dLut[static_cast<size_t>(distLutIdx)]);

    // Mix LUT → mix
    const float mixLutPos =
        (mixDurMs > 0.0f)
            ? (noteTimeMs / mixDurMs) *
                  static_cast<float>(EnvelopeLutManager::lutSize - 1)
            : 0.0f;
    const auto mixLutIdx =
        std::min(static_cast<int>(mixLutPos), EnvelopeLutManager::lutSize - 1);
    osc_.setMix(bLut[static_cast<size_t>(mixLutIdx)]);

    // Gain LUT → エンベロープゲイン
    const float lutPos =
        (ampDurMs > 0.0f)
            ? (noteTimeMs / ampDurMs) *
                  static_cast<float>(EnvelopeLutManager::lutSize - 1)
            : 0.0f;
    const auto lutIndex =
        std::min(static_cast<int>(lutPos), EnvelopeLutManager::lutSize - 1);
    const float envGain = ampLut[static_cast<size_t>(lutIndex)];

    const float oscSample = osc_.getNextSample() * gain * envGain * fadeGain;
    scratchBuffer_[static_cast<size_t>(sample)] = oscSample;
    if (subPass) {
      for (int ch = 0; ch < numChannels; ++ch)
        buffer.addSample(ch, sample, oscSample);
    }
    noteTimeSamples_ += 1.0f;
  }
}
