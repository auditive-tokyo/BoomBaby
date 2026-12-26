#include "SamplePlayer.h"
#include "StartFade.h"
#include <algorithm>

// ────────────────────────────────────────────────────
// lifecycle
// ────────────────────────────────────────────────────

void SamplePlayer::prepare() {
  formatManager_.registerBasicFormats(); // WAV / AIFF
  playheadSamples_ = 0.0;
}

// ────────────────────────────────────────────────────
// サンプルロード（メッセージスレッドから）
// ────────────────────────────────────────────────────

void SamplePlayer::loadSample(const juce::File &file) {
  std::unique_ptr<juce::AudioFormatReader> reader(
      formatManager_.createReaderFor(file));
  if (reader == nullptr)
    return;

  // デコード（最大 30 秒）
  const auto maxSamples = static_cast<int>(
      std::min(reader->lengthInSamples,
               static_cast<juce::int64>(reader->sampleRate * 30.0)));
  juce::AudioBuffer<float> buf(static_cast<int>(reader->numChannels),
                               maxSamples);
  reader->read(&buf, 0, maxSamples, 0, true, true);

  // 常に 2ch（ステレオ）で保持。モノソースは ch0 を ch1 にコピー
  auto stereo = std::make_shared<juce::AudioBuffer<float>>(2, maxSamples);
  stereo->copyFrom(0, 0, buf, 0, 0, maxSamples);
  if (buf.getNumChannels() >= 2)
    stereo->copyFrom(1, 0, buf, 1, 0, maxSamples);
  else
    stereo->copyFrom(1, 0, buf, 0, 0, maxSamples);

  const double fileSr = reader->sampleRate;

  durationSec_.store(static_cast<double>(maxSamples) / fileSr);

  // スピンロックで保護しながらスワップ（旧バッファの解放はロックの外で行う）
  std::shared_ptr<const juce::AudioBuffer<float>> next = std::move(stereo);
  {
    const juce::SpinLock::ScopedLockType lk(sampleLock_);
    buffer_.swap(next);
    sampleSampleRate_ = fileSr;
  }

  loaded_.store(true);
}

void SamplePlayer::unloadSample() {
  std::shared_ptr<const juce::AudioBuffer<float>> old;
  {
    const juce::SpinLock::ScopedLockType lk(sampleLock_);
    buffer_.swap(old);
  }
  durationSec_.store(0.0);
  playheadSamples_ = 0.0;
  loaded_.store(false);
}

// ────────────────────────────────────────────────────
// 読み出し
// ────────────────────────────────────────────────────

SamplePlayer::LockedView SamplePlayer::lock() noexcept {
  LockedView v;
  v.lock = std::make_unique<juce::SpinLock::ScopedTryLockType>(sampleLock_);
  if (v.lock->isLocked() && loaded_.load() && buffer_ != nullptr) {
    v.data = buffer_->getReadPointer(0);
    v.dataR = buffer_->getReadPointer(1); // ロード時に必ず 2ch 化している
    v.length = buffer_->getNumSamples();
  }
  return v;
}

float SamplePlayer::startGain() const noexcept {
  if (startSamples_ <= 0.0)
    return 1.0f;
  return StartFade::gain((playheadSamples_ - startSamples_) * 1000.0 /
                         sampleSampleRate_);
}

float SamplePlayer::readInterpolated(const float *srcData, int srcLen,
                                     double playRate, bool &finished) {
  if (playheadSamples_ >= static_cast<double>(srcLen - 1)) {
    finished = true;
    return 0.0f;
  }
  const auto i0 = static_cast<int>(playheadSamples_);
  const int i1 = juce::jmin(i0 + 1, srcLen - 1);
  const auto frac =
      static_cast<float>(playheadSamples_ - static_cast<double>(i0));
  const float gain = startGain();
  const float s = (srcData[i0] * (1.0f - frac) + srcData[i1] * frac) * gain;
  playheadSamples_ += playRate;
  return s;
}

std::pair<float, float> SamplePlayer::readInterpolatedStereo(const float *srcL,
                                                             const float *srcR,
                                                             int srcLen,
                                                             double playRate,
                                                             bool &finished) {
  if (playheadSamples_ >= static_cast<double>(srcLen - 1)) {
    finished = true;
    return {0.0f, 0.0f};
  }
  const auto i0 = static_cast<int>(playheadSamples_);
  const int i1 = juce::jmin(i0 + 1, srcLen - 1);
  const auto frac =
      static_cast<float>(playheadSamples_ - static_cast<double>(i0));
  const float gain = startGain();
  const float l = (srcL[i0] * (1.0f - frac) + srcL[i1] * frac) * gain;
  const float r = (srcR[i0] * (1.0f - frac) + srcR[i1] * frac) * gain;
  playheadSamples_ += playRate;
  return {l, r};
}

std::pair<float, float> SamplePlayer::readNextStereo(double playRate,
                                                     bool &finished) {
  auto view = lock();
  if (!view) {
    finished = true;
    return {0.0f, 0.0f};
  }
  return readInterpolatedStereo(view.data, view.dataR, view.length, playRate,
                                finished);
}

float SamplePlayer::readNext(double playRate, bool &finished) {
  auto view = lock();
  if (!view) {
    finished = true;
    return 0.0f;
  }
  return readInterpolated(view.data, view.length, playRate, finished);
}
