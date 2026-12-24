#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "DSP/ClickEngine.h"
#include <cmath>
#include <memory>

using namespace Catch::Matchers;

namespace {
constexpr double kSampleRate = 44100.0;
constexpr int kBlockSize = 512;

/// prepare → パラメータ設定済みの ClickEngine を返すヘルパー
std::unique_ptr<ClickEngine> makeEngine() {
  auto e = std::make_unique<ClickEngine>();
  e->prepareToPlay(kSampleRate, kBlockSize);
  e->setMode(1); // Noise
  e->setGainDb(0.0f);
  e->setDecayMs(30.0f);
  e->setFreq1(5000.0f);
  e->setFocus1(0.71f);
  e->setDriveDb(0.0f);
  e->setClipType(0);       // Soft
  e->setHpfFreq(20.0f);    // bypass
  e->setLpfFreq(20000.0f); // bypass
  return e;
}

/// scratchBuffer の先頭 numSamples を合計二乗する（エネルギー計測）
float energy(const ClickEngine &e, int numSamples) {
  const float *data = e.scratchData();
  float sum = 0.0f;
  for (int i = 0; i < numSamples; ++i)
    sum += data[i] * data[i];
  return sum;
}
} // namespace

// ─── 非アクティブ時は出力ゼロ ─────────────────────────────────

// triggerNote() を呼ばずに render しても、scratchBuffer・出力バッファ共にゼロであることを確認する
TEST_CASE("ClickEngine: inactive produces silence", "[click_engine]") {
  auto engine = makeEngine();
  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();

  // triggerNote を呼ばずに render
  engine->render(buf, kBlockSize, true, kSampleRate);

  REQUIRE(energy(*engine, kBlockSize) == 0.0f);
  // buffer にも何も加算されていない
  for (int ch = 0; ch < 2; ++ch)
    for (int i = 0; i < kBlockSize; ++i)
      REQUIRE(buf.getSample(ch, i) == 0.0f);
}

// ─── triggerNote 後は出力が非ゼロ ──────────────────────────────

// triggerNote() 後に render すると Noise モードで音が出ること（エネルギー > 0）を確認する
TEST_CASE("ClickEngine: Noise mode produces output after trigger",
          "[click_engine]") {
  auto engine = makeEngine();
  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();

  engine->triggerNote(0);
  engine->render(buf, kBlockSize, true, kSampleRate);

  // エネルギーがゼロでないこと（Noise が出ている）
  REQUIRE(energy(*engine, kBlockSize) > 0.0f);
}

// ─── 出力値が有限（NaN / Inf でない）──────────────────────────

// 最大 drive・Tube クリップ・高 Q フィルターなど負荷の高い設定でも NaN/Inf が出ないことを確認する
TEST_CASE("ClickEngine: output is finite", "[click_engine]") {
  auto engine = makeEngine();
  engine->setDriveDb(24.0f); // 最大 drive
  engine->setClipType(2);    // Tube
  engine->setFocus1(20.0f);  // 高 Q → 共振強め
  engine->setBpf1Slope(48);  // 48dB/oct

  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();

  engine->triggerNote(0);
  engine->render(buf, kBlockSize, true, kSampleRate);

  const float *data = engine->scratchData();
  for (int i = 0; i < kBlockSize; ++i)
    REQUIRE(std::isfinite(data[i]));
}

// ─── decay 後にエンジンが非アクティブになる ────────────────────

// setDecayMs(5ms) の長さを超えて複数ブロック回した後、出力がゼロに戻ることを確認する
TEST_CASE("ClickEngine: deactivates after decay", "[click_engine]") {
  auto engine = makeEngine();
  engine->setDecayMs(5.0f); // 5ms → ~220 samples

  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();

  engine->triggerNote(0);

  // 複数ブロック回して decay を超過させる
  for (int block = 0; block < 10; ++block) {
    buf.clear();
    engine->render(buf, kBlockSize, true, kSampleRate);
  }

  // 最後のブロックの scratchBuffer はゼロのはず
  REQUIRE(energy(*engine, kBlockSize) == 0.0f);
}

// ─── triggerNote でフィルター状態がリセットされる ───────────────

// 同じ設定で triggerNote() を2回呼んで render した結果が完全一致することを確認する（再現性・リセット検証）
TEST_CASE("ClickEngine: triggerNote resets state (deterministic output)",
          "[click_engine]") {
  auto engine = makeEngine();
  juce::AudioBuffer<float> buf1(2, kBlockSize);
  juce::AudioBuffer<float> buf2(2, kBlockSize);

  // 1回目のトリガー → render
  engine->triggerNote(0);
  buf1.clear();
  engine->render(buf1, kBlockSize, true, kSampleRate);

  // 2回目のトリガー → render（RNG + フィルターがリセットされているはず）
  engine->triggerNote(0);
  buf2.clear();
  engine->render(buf2, kBlockSize, true, kSampleRate);

  // 決定論的: 同じ seed + リセット済みフィルター → 同じ出力
  const float *d1 = buf1.getReadPointer(0);
  const float *d2 = buf2.getReadPointer(0);
  for (int i = 0; i < kBlockSize; ++i)
    REQUIRE(d1[i] == d2[i]);
}

// ─── clickPass=false だと buffer に加算されない ────────────────

// clickPass=false のとき、scratchBuffer には音があるが出力バッファは無音のままであることを確認する（ミュート動作）
TEST_CASE("ClickEngine: clickPass=false does not add to buffer",
          "[click_engine]") {
  auto engine = makeEngine();
  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();

  engine->triggerNote(0);
  engine->render(buf, kBlockSize, false, kSampleRate);

  // scratchBuffer にはデータがあるが、buffer はゼロのまま
  REQUIRE(energy(*engine, kBlockSize) > 0.0f);
  for (int ch = 0; ch < 2; ++ch)
    for (int i = 0; i < kBlockSize; ++i)
      REQUIRE(buf.getSample(ch, i) == 0.0f);
}

// ─── HPF/LPF スロープ設定がクラッシュしない ────────────────────

// 12/24/48 dB/oct の全スロープ設定で render してもクラッシュせず出力が有限であることを確認する
TEST_CASE("ClickEngine: all filter slopes render without crash",
          "[click_engine]") {
  for (int slope : {12, 24, 48}) {
    auto engine = makeEngine();
    engine->setHpfFreq(200.0f);
    engine->setLpfFreq(8000.0f);
    engine->setHpfSlope(slope);
    engine->setLpfSlope(slope);
    engine->setBpf1Slope(slope);

    juce::AudioBuffer<float> buf(2, kBlockSize);
    buf.clear();

    engine->triggerNote(0);
    engine->render(buf, kBlockSize, true, kSampleRate);

    const float *data = engine->scratchData();
    for (int i = 0; i < kBlockSize; ++i)
      REQUIRE(std::isfinite(data[i]));
  }
}

// ─── 全 ClipType でクラッシュしない ────────────────────────────

// Soft/Hard/Tube の全 ClipType でドライブをかけても NaN/Inf が出ないことを確認する
TEST_CASE("ClickEngine: all ClipTypes produce finite output",
          "[click_engine]") {
  for (int clipType : {0, 1, 2}) {
    auto engine = makeEngine();
    engine->setDriveDb(12.0f);
    engine->setClipType(clipType);

    juce::AudioBuffer<float> buf(2, kBlockSize);
    buf.clear();

    engine->triggerNote(0);
    engine->render(buf, kBlockSize, true, kSampleRate);

    const float *data = engine->scratchData();
    for (int i = 0; i < kBlockSize; ++i)
      REQUIRE(std::isfinite(data[i]));
  }
}

// ─── Sample モード: computeSampleAmp が render() 経由で通る ───────

// mode=2 (Sample) + LUT ベイク済みで render() を回し、
// computeSampleAmp が正常に実行されることを確認する。
// サンプル未ロードのため synthesizeSample は 0 を返すが、
// computeSampleAmp は毎サンプル呼ばれる（amp 計算は synthesize より先）。
TEST_CASE("ClickEngine: Sample mode exercises computeSampleAmp via render",
          "[click_engine]") {
  auto engine = makeEngine();
  engine->setMode(2);            // Sample モード
  engine->setSampleDecayMs(10.0f); // 10ms → ~441 samples で停止

  // フラット LUT をベイク（振幅 1.0）
  const std::array<float, 2> flatData = {1.0f, 1.0f};
  engine->clickAmpLut().setDurationMs(10.0f);
  engine->clickAmpLut().bake(flatData.data(), static_cast<int>(flatData.size()));

  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();

  engine->triggerNote(0);
  engine->render(buf, kBlockSize, true, kSampleRate);

  // クラッシュせず出力が有限であること
  const float *scratch = engine->scratchData();
  for (int i = 0; i < kBlockSize; ++i)
    REQUIRE(std::isfinite(scratch[i]));
}

// ─── Sample モード: decay 経過後にエンジンが停止する ──────────────

// mode=2 で sampleDecayMs を短くし、複数ブロック後にエンジンが
// 非アクティブになることを確認する（computeMaxTimeSamples → 停止判定）
TEST_CASE("ClickEngine: Sample mode deactivates after sampleDecayMs",
          "[click_engine]") {
  auto engine = makeEngine();
  engine->setMode(2);
  engine->setSampleDecayMs(5.0f); // 5ms → ~220 samples

  const std::array<float, 2> flatData = {1.0f, 1.0f};
  engine->clickAmpLut().setDurationMs(5.0f);
  engine->clickAmpLut().bake(flatData.data(), static_cast<int>(flatData.size()));

  juce::AudioBuffer<float> buf(2, kBlockSize);

  engine->triggerNote(0);
  for (int block = 0; block < 5; ++block) {
    buf.clear();
    engine->render(buf, kBlockSize, true, kSampleRate);
  }

  // 停止後は scratchBuffer がゼロ
  REQUIRE(energy(*engine, kBlockSize) == 0.0f);
}

// ─── 共振の保護 ─────────────────────────────────────────────────

// Noise の BPF を 48dB/oct・最大 Q にしても、HPF / LPF や Drive を使わない状態で
// 0dBFS を超えないことを確認する
TEST_CASE("ClickEngine: BPF resonance never exceeds full scale",
          "[click_engine]") {
  for (int clipType = 0; clipType <= 2; ++clipType) {
    auto engine = makeEngine();
    engine->setClipType(clipType);
    engine->setDecayMs(200.0f);
    engine->setFocus1(18.0f);
    engine->setBpf1Slope(48);
    engine->triggerNote(0);
    float peak = 0.0f;
    for (int block = 0; block < 10; ++block) {
      juce::AudioBuffer<float> buf(2, kBlockSize);
      buf.clear();
      engine->render(buf, kBlockSize, true, kSampleRate);
      peak = std::max(peak, buf.getMagnitude(0, kBlockSize));
    }
    CHECK(peak > 0.5f); // 実際に共振している
    CHECK(peak <= 1.0f);
  }
}
