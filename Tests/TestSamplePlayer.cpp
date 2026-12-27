#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "DSP/SamplePlayer.h"
#include <cmath>
#include <memory>
#include <vector>

using Catch::Matchers::WithinAbs;

constexpr double kSampleRate = 44100.0;
constexpr int kTestLen = 256;

/// prepare 済みの SamplePlayer を返すヘルパー
static std::unique_ptr<SamplePlayer> makePrepared() {
  auto sp = std::make_unique<SamplePlayer>();
  sp->prepare();
  return sp;
}

/// 一時ファイルの場所。テストを並列に動かしてもぶつからないよう、毎回別の名前にする
static juce::File uniqueWavFile() {
  return juce::File::getSpecialLocation(juce::File::tempDirectory)
      .getChildFile("boombaby_test_" + juce::Uuid().toString() + ".wav");
}

/// テスト用 WAV ファイルを一時ディレクトリに書き出すヘルパー。
/// numSamples サンプル・1ch のサイン波（440Hz）を生成。
static juce::File writeTestWav(int numSamples, double sr = kSampleRate) {
  juce::AudioBuffer<float> buf(1, numSamples);
  for (int i = 0; i < numSamples; ++i)
    buf.setSample(
        0, i,
        static_cast<float>(std::sin(2.0 * juce::MathConstants<double>::pi *
                                    440.0 * static_cast<double>(i) / sr)));

  auto file = uniqueWavFile();

  // WAV 16bit で書き出し
  juce::WavAudioFormat wav;
  std::unique_ptr<juce::OutputStream> stream(std::make_unique<juce::FileOutputStream>(file));
  auto writer = wav.createWriterFor(stream,
      juce::AudioFormatWriterOptions{}.withSampleRate(sr).withNumChannels(1).withBitsPerSample(16));
  REQUIRE(writer != nullptr);
  writer->writeFromAudioSampleBuffer(buf, 0, numSamples);
  writer.reset(); // flush

  return file;
}

/// テスト用ステレオ WAV を書き出すヘルパー（モノ化テスト用）
static juce::File writeStereoTestWav(int numSamples, double sr = kSampleRate) {
  juce::AudioBuffer<float> buf(2, numSamples);
  for (int i = 0; i < numSamples; ++i) {
    const auto t = static_cast<float>(i) / static_cast<float>(numSamples);
    buf.setSample(0, i, t);  // L: ramp 0→1
    buf.setSample(1, i, -t); // R: ramp 0→-1
  }

  auto file = uniqueWavFile();

  juce::WavAudioFormat wav;
  std::unique_ptr<juce::OutputStream> stream(std::make_unique<juce::FileOutputStream>(file));
  auto writer = wav.createWriterFor(stream,
      juce::AudioFormatWriterOptions{}.withSampleRate(sr).withNumChannels(2).withBitsPerSample(16));
  REQUIRE(writer != nullptr);
  writer->writeFromAudioSampleBuffer(buf, 0, numSamples);
  writer.reset();

  return file;
}

// ─── 初期状態 ──────────────────────────────────────────────────

// prepare 後、サンプル未ロード状態では isLoaded() == false であることを確認する
TEST_CASE("SamplePlayer: initial state is not loaded", "[sample_player]") {
  auto sp = makePrepared();
  REQUIRE_FALSE(sp->isLoaded());
  REQUIRE(sp->durationSec() == 0.0);
}

// ─── loadSample / unloadSample ─────────────────────────────────

// 存在しないファイルを loadSample
// しても安全に失敗（クラッシュしない）することを確認する
TEST_CASE("SamplePlayer: loadSample with non-existent file does not crash",
          "[sample_player]") {
  auto sp = makePrepared();
  auto bogusFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
                       .getChildFile("does_not_exist_12345.wav");
  sp->loadSample(bogusFile);
  REQUIRE_FALSE(sp->isLoaded());
}

// WAV ファイルをロード後、isLoaded()==true かつ durationSec
// が正値になることを確認する
TEST_CASE("SamplePlayer: loadSample loads valid WAV", "[sample_player]") {
  auto sp = makePrepared();
  auto file = writeTestWav(kTestLen);
  sp->loadSample(file);

  REQUIRE(sp->isLoaded());
  REQUIRE(sp->durationSec() > 0.0);
  REQUIRE_THAT(sp->sampleRate(), WithinAbs(kSampleRate, 1.0));

  file.deleteFile();
}

// unloadSample 後に isLoaded()==false に戻ることを確認する
TEST_CASE("SamplePlayer: unloadSample resets state", "[sample_player]") {
  auto sp = makePrepared();
  auto file = writeTestWav(kTestLen);
  sp->loadSample(file);
  REQUIRE(sp->isLoaded());

  sp->unloadSample();
  REQUIRE_FALSE(sp->isLoaded());
  REQUIRE(sp->durationSec() == 0.0);

  file.deleteFile();
}

// ─── ステレオ → モノ化 ──────────────────────────────────────────

// ステレオ WAV をロードした場合、内部バッファがモノ（L+R
// 平均）になることを確認する
TEST_CASE("SamplePlayer: stereo file is stored as 2ch", "[sample_player]") {
  auto sp = makePrepared();
  auto file = writeStereoTestWav(kTestLen);
  sp->loadSample(file);
  REQUIRE(sp->isLoaded());

  auto view = sp->lock();
  REQUIRE(static_cast<bool>(view));
  REQUIRE(view.dataR != nullptr);

  // L=ramp 0→1, R=-ramp 0→-1 がそれぞれ保存されていることを確認
  const int mid = view.length / 2;
  REQUIRE(view.data[mid] > 0.0f);  // L: 正のランプ
  REQUIRE(view.dataR[mid] < 0.0f); // R: 負のランプ

  // L+R の平均は 0 に近い（元のダウンミックス検証と同等）
  float maxAbsMix = 0.0f;
  for (int i = 0; i < view.length; ++i)
    maxAbsMix = std::max(maxAbsMix, std::abs(view.data[i] + view.dataR[i]));
  REQUIRE(maxAbsMix < 0.01f);

  file.deleteFile();
}

// ─── sourceBuffer ───────────────────────────────────────────────

// 未ロード時 sourceBuffer が nullptr を返すことを確認する
TEST_CASE("SamplePlayer: sourceBuffer is null when not loaded",
          "[sample_player]") {
  auto sp = makePrepared();
  REQUIRE(sp->sourceBuffer() == nullptr);
}

// ロード後は 2ch の実サンプルを返し、unload 後も保持中は有効なことを確認する
TEST_CASE("SamplePlayer: sourceBuffer outlives unload", "[sample_player]") {
  auto sp = makePrepared();
  auto file = writeTestWav(4096);
  sp->loadSample(file);

  const auto source = sp->sourceBuffer();
  REQUIRE(source != nullptr);
  REQUIRE(source->getNumChannels() == 2);
  REQUIRE(source->getNumSamples() == 4096);

  sp->unloadSample();
  REQUIRE(sp->sourceBuffer() == nullptr);
  REQUIRE_FALSE(static_cast<bool>(sp->lock()));
  REQUIRE(source->getNumSamples() == 4096);
  REQUIRE(source->getMagnitude(0, 4096) > 0.9f);

  file.deleteFile();
}

// ─── readInterpolated / readNext ────────────────────────────────

// playRate=1.0 で先頭から読むと finished==false
// のサンプルが得られることを確認する
TEST_CASE("SamplePlayer: readNext returns samples at playRate 1.0",
          "[sample_player]") {
  auto sp = makePrepared();
  auto file = writeTestWav(kTestLen);
  sp->loadSample(file);

  sp->resetPlayhead();
  bool finished = false;
  float first = sp->readNext(1.0, finished);
  // 440Hz サイン波の先頭サンプルは sin(0) == 0
  REQUIRE_THAT(first, WithinAbs(0.0f, 0.01f));
  REQUIRE_FALSE(finished);

  file.deleteFile();
}

// 全サンプルを読み終えると finished==true になることを確認する
TEST_CASE("SamplePlayer: readNext sets finished at end of buffer",
          "[sample_player]") {
  auto sp = makePrepared();
  auto file = writeTestWav(kTestLen);
  sp->loadSample(file);

  sp->resetPlayhead();
  bool finished = false;
  for (int i = 0; i < kTestLen + 10; ++i) {
    sp->readNext(1.0, finished);
    if (finished)
      break;
  }
  REQUIRE(finished);

  file.deleteFile();
}

// 未ロード状態で readNext を呼ぶと即 finished==true かつ 0.0f
// を返すことを確認する
TEST_CASE("SamplePlayer: readNext on unloaded returns 0 and finished",
          "[sample_player]") {
  auto sp = makePrepared();
  bool finished = false;
  float val = sp->readNext(1.0, finished);
  REQUIRE(finished);
  REQUIRE(val == 0.0f);
}

// ─── resetPlayhead ──────────────────────────────────────────────

// resetPlayhead 後に再び先頭から読めることを確認する
TEST_CASE("SamplePlayer: resetPlayhead allows re-read from start",
          "[sample_player]") {
  auto sp = makePrepared();
  auto file = writeTestWav(kTestLen);
  sp->loadSample(file);

  // 途中まで進める
  sp->resetPlayhead();
  bool finished = false;
  for (int i = 0; i < kTestLen / 2; ++i)
    sp->readNext(1.0, finished);

  // リセットして再読
  sp->resetPlayhead();
  finished = false;
  float first = sp->readNext(1.0, finished);
  REQUIRE_THAT(first, WithinAbs(0.0f, 0.01f));
  REQUIRE_FALSE(finished);

  file.deleteFile();
}

// ─── readInterpolated 補間 ──────────────────────────────────────

// playRate=0.5 のとき実サンプル間を線形補間していることを確認する
TEST_CASE("SamplePlayer: readInterpolated does linear interpolation",
          "[sample_player]") {
  auto sp = makePrepared();
  auto file = writeTestWav(kTestLen);
  sp->loadSample(file);

  sp->resetPlayhead();
  auto view = sp->lock();
  REQUIRE(static_cast<bool>(view));

  // playRate=0.5 で 2 サンプル読む → s[0] と lerp(s[0], s[1], 0.5)
  bool fin = false;
  float v0 = sp->readInterpolated(view.data, view.length, 0.5, fin);
  REQUIRE_FALSE(fin);
  REQUIRE_THAT(v0,
               WithinAbs(view.data[0], 1e-5f)); // first call returns data[0]
  float v1 = sp->readInterpolated(view.data, view.length, 0.5, fin);
  REQUIRE_FALSE(fin);

  // second call returns the midpoint interpolation between the first two
  // samples
  float expected = view.data[0] * 0.5f + view.data[1] * 0.5f;
  REQUIRE_THAT(v1, WithinAbs(expected, 1e-5f));

  file.deleteFile();
}

// ─── lock() ─────────────────────────────────────────────────────

// 未ロード時に lock() が無効な LockedView を返すことを確認する
TEST_CASE("SamplePlayer: lock returns invalid view when not loaded",
          "[sample_player]") {
  auto sp = makePrepared();
  auto view = sp->lock();
  REQUIRE_FALSE(static_cast<bool>(view));
  REQUIRE(view.data == nullptr);
  REQUIRE(view.length == 0);
}

// ロード後に lock() が有効なビューを返し、長さが一致することを確認する
TEST_CASE("SamplePlayer: lock returns valid view after load",
          "[sample_player]") {
  auto sp = makePrepared();
  auto file = writeTestWav(kTestLen);
  sp->loadSample(file);

  auto view = sp->lock();
  REQUIRE(static_cast<bool>(view));
  REQUIRE(view.data != nullptr);
  REQUIRE(view.length == kTestLen);

  file.deleteFile();
}

// ─── 30 秒制限 ─────────────────────────────────────────────────

// 30 秒を超えるサンプルをロードした場合 30 秒に切り詰められることを確認する
TEST_CASE("SamplePlayer: samples longer than 30s are truncated",
          "[sample_player]") {
  auto sp = makePrepared();
  const auto longLen = static_cast<int>(kSampleRate * 35.0); // 35 秒
  auto file = writeTestWav(longLen);
  sp->loadSample(file);
  REQUIRE(sp->isLoaded());

  auto view = sp->lock();
  REQUIRE(static_cast<bool>(view));
  const auto expected30s = static_cast<int>(kSampleRate * 30.0);
  REQUIRE(view.length == expected30s);
  REQUIRE_THAT(sp->durationSec(), WithinAbs(30.0, 0.1));

  file.deleteFile();
}

// ─── 開始位置 ──────────────────────────────────────────────────

// 指定した長さだけ頭を削って再生し、鳴り始めは無音からフェードインすることを確認する
TEST_CASE("SamplePlayer: start position skips the beginning",
          "[sample_player]") {
  auto sp = makePrepared();
  auto file = writeTestWav(2000);
  sp->loadSample(file);
  file.deleteFile();

  auto play = [&sp](float startMs) {
    sp->setStartMs(startMs);
    sp->resetPlayhead();
    std::vector<float> out(500);
    bool finished = false;
    for (auto &s : out)
      s = sp->readNextStereo(1.0, finished).first;
    REQUIRE_FALSE(finished);
    return out;
  };
  const auto base = play(0.0f);
  const auto started = play(5.0f); // 220.5 サンプル
  CHECK(started.front() == 0.0f);
  for (std::size_t i = 45; i < 250; ++i) // 1ms のフェードの後
    CHECK_THAT(started[i],
               WithinAbs(0.5f * (base[i + 220] + base[i + 221]), 1e-4f));
  // 0 に戻せば元と完全に同じ
  CHECK(play(0.0f) == base);
}

// 開始位置がサンプルより後ろでも、無音で終わることを確認する
TEST_CASE("SamplePlayer: start position beyond the end is silent",
          "[sample_player]") {
  auto sp = makePrepared();
  auto file = writeTestWav(kTestLen); // 約 5.8ms
  sp->loadSample(file);
  file.deleteFile();
  sp->setStartMs(20.0f);
  sp->resetPlayhead();
  bool finished = false;
  CHECK(sp->readNext(1.0, finished) == 0.0f);
  CHECK(finished);
}
