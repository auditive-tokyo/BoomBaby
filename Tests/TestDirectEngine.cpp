#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "ConstantWav.h"
#include "DSP/DirectEngine.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using namespace Catch::Matchers;

namespace {
constexpr double kSampleRate = 44100.0;
constexpr int kBlockSize = 512;

/// prepare 済みの DirectEngine をパススルーモードで返すヘルパー
std::unique_ptr<DirectEngine> makePassthroughEngine() {
  auto e = std::make_unique<DirectEngine>();
  e->prepareToPlay(kSampleRate, kBlockSize);
  e->setPassthroughMode(true);
  e->setGainDb(0.0f);
  e->setDriveDb(0.0f);
  e->setClipType(0);       // Soft
  e->setHpfFreq(20.0f);    // bypass
  e->setLpfFreq(20000.0f); // bypass
  e->setMaxDurationMs(300.0f);
  return e;
}

/// scratchBuffer の先頭 numSamples のエネルギー（二乗和）
float energy(const DirectEngine &e, int numSamples) {
  const float *data = e.scratchData();
  float sum = 0.0f;
  for (int i = 0; i < numSamples; ++i)
    sum += data[i] * data[i];
  return sum;
}

/// 一定振幅のモノラル入力を生成
std::vector<float> makeConstInput(int length, float value) {
  return std::vector<float>(static_cast<std::size_t>(length), value);
}

/// DC バイアスの最大絶対値を取得
float maxAbsScratch(const DirectEngine &e, int numSamples) {
  const float *data = e.scratchData();
  float mx = 0.0f;
  for (int i = 0; i < numSamples; ++i)
    mx = std::max(mx, std::abs(data[i]));
  return mx;
}
} // namespace

// ─── 非アクティブ時は render 出力ゼロ ──────────────────────────

// triggerNote() を呼ばずに render しても
// scratchBuffer・出力バッファ共にゼロであることを確認する
TEST_CASE("DirectEngine: inactive render produces silence", "[direct_engine]") {
  auto engine = std::make_unique<DirectEngine>();
  engine->prepareToPlay(kSampleRate, kBlockSize);
  engine->setPassthroughMode(false);
  engine->setGainDb(0.0f);

  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();

  // triggerNote を呼ばずに render
  engine->render(buf, kBlockSize, true, kSampleRate);

  REQUIRE(energy(*engine, kBlockSize) == 0.0f);
  for (int ch = 0; ch < 2; ++ch)
    for (int i = 0; i < kBlockSize; ++i)
      REQUIRE(buf.getSample(ch, i) == 0.0f);
}

// ─── 非アクティブ時は renderPassthrough 出力ゼロ ────────────────

// triggerNote() なしで renderPassthrough しても amp=0
// のため全出力がゼロであることを確認する
TEST_CASE("DirectEngine: inactive passthrough produces silence",
          "[direct_engine]") {
  auto engine = makePassthroughEngine();

  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();
  auto input = makeConstInput(kBlockSize, 0.5f);

  // triggerNote を呼ばずに renderPassthrough
  engine->renderPassthrough(buf, input, input, kBlockSize, kSampleRate);

  // active でないので amp=0 → 全出力ゼロ
  REQUIRE(energy(*engine, kBlockSize) == 0.0f);
}

// ─── Tube バイアスリーク回帰テスト（amp==0） ────────────────────

// 非アクティブ（amp==0）のとき Tube ClipType の DC
// バイアスが出力に漏れないことを確認する
TEST_CASE("DirectEngine: Tube clipType does not leak DC when inactive (amp==0)",
          "[direct_engine]") {
  auto engine = makePassthroughEngine();
  engine->setClipType(2); // Tube
  engine->setDriveDb(12.0f);

  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();
  auto input = makeConstInput(kBlockSize, 0.8f);

  // active でない → amp==0 → Tube パスを通らないはず
  engine->renderPassthrough(buf, input, input, kBlockSize, kSampleRate);

  REQUIRE(maxAbsScratch(*engine, kBlockSize) == 0.0f);
}

// ─── Tube バイアスリーク回帰テスト（input==0） ──────────────────

// 入力がゼロのとき Tube ClipType の DC バイアスが出力に漏れないことを確認する
TEST_CASE("DirectEngine: Tube clipType does not leak DC when input is zero",
          "[direct_engine]") {
  auto engine = makePassthroughEngine();
  engine->setClipType(2); // Tube
  engine->setDriveDb(12.0f);

  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();
  auto input = makeConstInput(kBlockSize, 0.0f);

  engine->triggerNote(0);
  engine->renderPassthrough(buf, input, input, kBlockSize, kSampleRate);

  // 入力ゼロなら Tube bias が出力に漏れないこと
  REQUIRE(maxAbsScratch(*engine, kBlockSize) == 0.0f);
}

// ─── パススルーモード: triggerNote 後に入力信号が出力される ──────

// triggerNote() 後に renderPassthrough
// すると入力信号がそのまま出力されることを確認する
TEST_CASE("DirectEngine: passthrough outputs signal after trigger",
          "[direct_engine]") {
  auto engine = makePassthroughEngine();

  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();
  auto input = makeConstInput(kBlockSize, 0.5f);

  engine->triggerNote(0);
  engine->renderPassthrough(buf, input, input, kBlockSize, kSampleRate);

  // エネルギーが非ゼロ＝信号が出力されている
  REQUIRE(energy(*engine, kBlockSize) > 0.0f);
}

// ─── パススルー: ゼロ入力は全ClipTypeで出力ゼロ ─────────────────

// Soft/Hard/Tube の全 ClipType で入力ゼロなら出力もゼロであることを確認する
TEST_CASE("DirectEngine: zero input passthrough is silent for all clip types",
          "[direct_engine]") {
  for (int ct = 0; ct <= 2; ++ct) {
    SECTION("ClipType " + std::to_string(ct)) {
      auto engine = makePassthroughEngine();
      engine->setClipType(ct);
      engine->setDriveDb(6.0f);

      juce::AudioBuffer<float> buf(2, kBlockSize);
      buf.clear();
      auto input = makeConstInput(kBlockSize, 0.0f);

      engine->triggerNote(0);
      engine->renderPassthrough(buf, input, input, kBlockSize, kSampleRate);

      REQUIRE(maxAbsScratch(*engine, kBlockSize) == 0.0f);
    }
  }
}

// ─── triggerNote のフィルターリセット ────────────────────────────

// triggerNote() でフィルター状態がリセットされ、同じ入力に対して 2
// 回目も同一出力になることを確認する
TEST_CASE("DirectEngine: triggerNote resets filters", "[direct_engine]") {
  auto engine = makePassthroughEngine();
  engine->setHpfFreq(1000.0f);
  engine->setHpfSlope(12);

  juce::AudioBuffer<float> buf(2, kBlockSize);
  auto input = makeConstInput(kBlockSize, 0.5f);

  // 1st trigger + render → フィルター状態が蓄積
  engine->triggerNote(0);
  buf.clear();
  engine->renderPassthrough(buf, input, input, kBlockSize, kSampleRate);
  float e1 = energy(*engine, kBlockSize);

  // 2nd trigger → フィルターリセットされるので同一入力で同一出力
  engine->triggerNote(0);
  buf.clear();
  engine->renderPassthrough(buf, input, input, kBlockSize, kSampleRate);
  float e2 = energy(*engine, kBlockSize);

  REQUIRE_THAT(static_cast<double>(e2),
               WithinRel(static_cast<double>(e1), 1e-4));
}

// ─── Drive がゲインを増加させる ─────────────────────────────────

// Drive 18dB の出力エネルギーが Drive 0dB より大きくなることを確認する
TEST_CASE("DirectEngine: drive increases output level", "[direct_engine]") {
  // Drive = 0 dB
  auto engineA = makePassthroughEngine();
  engineA->setDriveDb(0.0f);
  juce::AudioBuffer<float> bufA(2, kBlockSize);
  bufA.clear();
  auto input = makeConstInput(kBlockSize, 0.3f);
  engineA->triggerNote(0);
  engineA->renderPassthrough(bufA, input, input, kBlockSize, kSampleRate);
  float eA = energy(*engineA, kBlockSize);

  // Drive = 18 dB
  auto engineB = makePassthroughEngine();
  engineB->setDriveDb(18.0f);
  juce::AudioBuffer<float> bufB(2, kBlockSize);
  bufB.clear();
  engineB->triggerNote(0);
  engineB->renderPassthrough(bufB, input, input, kBlockSize, kSampleRate);
  float eB = energy(*engineB, kBlockSize);

  REQUIRE(eB > eA);
}

// ─── maxDuration 超過で出力停止 ─────────────────────────────────

// setMaxDurationMs(5ms) を超えたブロック後半で scratchBuffer
// がゼロに戻ることを確認する
TEST_CASE("DirectEngine: passthrough stops after maxDuration",
          "[direct_engine]") {
  auto engine = makePassthroughEngine();
  // 5ms = ~220 samples @ 44100
  engine->setMaxDurationMs(5.0f);

  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();
  auto input = makeConstInput(kBlockSize, 0.5f);

  engine->triggerNote(0);
  engine->renderPassthrough(buf, input, input, kBlockSize, kSampleRate);

  // ブロック後半（5ms 以降）は出力ゼロのはず
  const float *scratch = engine->scratchData();
  int silentCount = 0;
  for (int i = kBlockSize / 2; i < kBlockSize; ++i) {
    if (scratch[i] == 0.0f)
      ++silentCount;
  }
  // 後半 256 サンプルのうち大半がゼロ（5ms ≈ 220 samples なのでほぼ全部ゼロ）
  REQUIRE(silentCount > (kBlockSize / 2) - 10);
}

// ─── Drive 0 / 共振の保護 ───────────────────────────────────────

namespace {
/// 200Hz → 50Hz に下がるキック風の信号（ピーク約 1.0）
std::vector<float> makeKickInput(int numSamples) {
  std::vector<float> out(static_cast<std::size_t>(numSamples));
  float phase = 0.0f;
  for (std::size_t i = 0; i < out.size(); ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
    phase += juce::MathConstants<float>::twoPi *
             (50.0f + 150.0f * std::exp(-t / 0.03f)) /
             static_cast<float>(kSampleRate);
    out[i] = std::sin(phase) * std::exp(-t / 0.25f);
  }
  return out;
}

/// 入力を通しで処理し、モノの出力を返す
std::vector<float> renderAll(DirectEngine &e, const std::vector<float> &input) {
  std::vector<float> out;
  juce::AudioBuffer<float> buf(2, kBlockSize);
  e.triggerNote(0);
  for (std::size_t pos = 0; pos + kBlockSize <= input.size();
       pos += kBlockSize) {
    buf.clear();
    const std::span<const float> block(input.data() + pos, kBlockSize);
    e.renderPassthrough(buf, block, block, kBlockSize, kSampleRate);
    out.insert(out.end(), e.scratchData(), e.scratchData() + kBlockSize);
  }
  return out;
}
} // namespace

// Drive 0・フィルタなしなら、ClipType によらず入力がそのまま出ることを確認する
TEST_CASE("DirectEngine: zero drive without filters passes input unchanged",
          "[direct_engine]") {
  const auto input = makeKickInput(kBlockSize * 8);
  for (int clipType = 0; clipType <= 2; ++clipType) {
    auto engine = makePassthroughEngine();
    engine->setClipType(clipType);
    engine->setDriveDb(0.0f);
    const auto out = renderAll(*engine, input);
    float diff = 0.0f;
    for (std::size_t i = 0; i < out.size(); ++i)
      diff = std::max(diff, std::abs(out[i] - input[i]));
    CHECK(diff < 1e-4f);
  }
}

// 48dB/oct・最大 Q でも、Drive と ClipType によらず 0dBFS を超えないことを確認する
TEST_CASE("DirectEngine: filter resonance never exceeds full scale",
          "[direct_engine]") {
  const auto input = makeKickInput(kBlockSize * 20);
  for (int clipType = 0; clipType <= 2; ++clipType)
    for (const float driveDb : {0.0f, 0.5f, 24.0f})
      for (const bool useHpf : {true, false}) {
        INFO("clip " << clipType << " drive " << driveDb << " hpf " << useHpf);
        auto engine = makePassthroughEngine();
        engine->setClipType(clipType);
        engine->setDriveDb(driveDb);
        if (useHpf) {
          engine->setHpfFreq(60.0f);
          engine->setHpfQ(18.0f);
          engine->setHpfSlope(48);
        } else {
          engine->setLpfFreq(200.0f);
          engine->setLpfQ(18.0f);
          engine->setLpfSlope(48);
        }
        float peak = 0.0f;
        for (const float s : renderAll(*engine, input))
          peak = std::max(peak, std::abs(s));
        CHECK(peak > 0.9f); // 実際に共振している
        CHECK(peak <= 1.0f);
      }
}

// ─── Sample モードの発音位置と停止 ──────────────────────────────

namespace {
constexpr float kSampleValue = 0.5f;

/// 値がずっと 0.5 のサンプルを読み込んだ、Sample モードの DirectEngine
std::unique_ptr<DirectEngine> makeSampleEngine(int sampleLength) {
  auto e = makePassthroughEngine();
  e->setPassthroughMode(false);
  const ConstantWav wav(sampleLength, kSampleValue, kSampleRate);
  e->sampler().loadSample(wav.file());
  REQUIRE(e->sampler().isLoaded());
  return e;
}

/// 1 ブロック鳴らして L を返す（L と R が同じことも確かめる）
std::vector<float> renderSampleBlock(DirectEngine &e) {
  juce::AudioBuffer<float> buf(2, kBlockSize);
  buf.clear();
  e.render(buf, kBlockSize, true, kSampleRate);
  std::vector<float> out(buf.getReadPointer(0),
                         buf.getReadPointer(0) + kBlockSize);
  CHECK(std::equal(out.begin(), out.end(), buf.getReadPointer(1)));
  return out;
}

/// [from, to) がすべて value か
bool allEqual(const std::vector<float> &v, int from, int to, float value) {
  return std::all_of(v.begin() + from, v.begin() + to, [value](float x) {
    return std::abs(x - value) < 1.0e-4f;
  });
}
} // namespace

// ブロックの途中のノートは、その位置ちょうどから鳴る
TEST_CASE("DirectEngine: sample starts at the note position in the block",
          "[direct_engine]") {
  constexpr int noteOn = 100;
  auto engine = makeSampleEngine(4096);
  engine->triggerNote(noteOn);

  const auto out = renderSampleBlock(*engine);
  CHECK(allEqual(out, 0, noteOn, 0.0f));
  CHECK(allEqual(out, noteOn, kBlockSize, kSampleValue));
  // 次のブロックでは、もう待たずに続きが鳴る
  CHECK(allEqual(renderSampleBlock(*engine), 0, kBlockSize, kSampleValue));
}

// サンプルが長くても、Decay の長さで止まり、そのあとは無音のまま
TEST_CASE("DirectEngine: sample stops at the decay time", "[direct_engine]") {
  constexpr int decaySamples = 441; // 10ms
  auto engine = makeSampleEngine(4096);
  engine->setMaxDurationMs(10.0f);
  engine->triggerNote(0);

  const auto out = renderSampleBlock(*engine);
  CHECK(allEqual(out, 0, decaySamples - 1, kSampleValue));
  CHECK(allEqual(out, decaySamples + 1, kBlockSize, 0.0f));
  CHECK(allEqual(renderSampleBlock(*engine), 0, kBlockSize, 0.0f));
}

// サンプルが Decay より短いときは、サンプルの終わりから無音になる。
// 開始位置をずらすと、その分だけ早く終わる
TEST_CASE("DirectEngine: sample shorter than the decay ends in silence",
          "[direct_engine]") {
  constexpr int length = 300;
  constexpr int startSamples = 100;
  auto engine = makeSampleEngine(length);
  engine->sampler().setStartMs(
      static_cast<float>(startSamples * 1000.0 / kSampleRate));
  engine->triggerNote(0);

  const auto out = renderSampleBlock(*engine);
  constexpr int fadeIn = 45; // 途中から始めるときの 1ms のフェードイン
  constexpr int end = length - startSamples;
  CHECK(allEqual(out, fadeIn, end - 2, kSampleValue));
  CHECK(allEqual(out, end + 1, kBlockSize, 0.0f));
  CHECK(allEqual(renderSampleBlock(*engine), 0, kBlockSize, 0.0f));
}
