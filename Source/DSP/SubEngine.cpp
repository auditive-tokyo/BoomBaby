#include "SubEngine.h"
#include "StartFade.h"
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
  const float startPhase = startPhaseDeg_.load() / 360.0f;
  osc_.triggerNote(startPhase);
  fadeIn_ = startPhase > 0.0f && startPhase < 1.0f;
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
  s.startPhaseDeg = startPhaseDeg_.load();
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
  startPhaseDeg_.store(s.startPhaseDeg);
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

    if (fadeIn_)
      fadeGain *= StartFade::gain(static_cast<double>(noteTimeMs));

    // 各エンベロープの、この時刻での値
    osc_.setFrequencyHz(
        EnvelopeLutManager::valueAt(pLut, freqDurMs, noteTimeMs));
    osc_.setDist(EnvelopeLutManager::valueAt(dLut, distDurMs, noteTimeMs));
    osc_.setMix(EnvelopeLutManager::valueAt(bLut, mixDurMs, noteTimeMs));
    const float envGain =
        EnvelopeLutManager::valueAt(ampLut, ampDurMs, noteTimeMs);

    const float oscSample = osc_.getNextSample() * gain * envGain * fadeGain;
    scratchBuffer_[static_cast<size_t>(sample)] = oscSample;
    if (subPass) {
      for (int ch = 0; ch < numChannels; ++ch)
        buffer.addSample(ch, sample, oscSample);
    }
    noteTimeSamples_ += 1.0f;
  }
}
