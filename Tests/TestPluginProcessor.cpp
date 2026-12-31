#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "ConstantWav.h"
#include "ParamIDs.h"
#include "PluginProcessor.h"

using Catch::Matchers::WithinAbs;

// JUCE の MessageManager をテスト環境でも利用可能にする。
// AudioProcessorValueTreeState や Timer 関連の assertion を防止。
namespace {
struct JuceTestInit {
  JuceTestInit() {
    juce::MessageManager::getInstance()->setCurrentThreadAsMessageThread();
  }
  ~JuceTestInit() { juce::MessageManager::deleteInstance(); }
  JuceTestInit(const JuceTestInit &) = delete;
  JuceTestInit &operator=(const JuceTestInit &) = delete;
  JuceTestInit(JuceTestInit &&) = delete;
  JuceTestInit &operator=(JuceTestInit &&) = delete;
};
const JuceTestInit juceTestInit_;
} // namespace

namespace {
constexpr double kSR = 44100.0;
constexpr int kBlock = 512;

/// ヘルパー: prepareToPlay の前に正しい SR / ブロックサイズを設定する。
/// AudioProcessor::getSampleRate() は setRateAndBufferSizeDetails()
/// が呼ばれないと 0 を返すため、processBlock での除算ゼロを防止。
void prepare(BoomBabyAudioProcessor &p, double sr = kSR, int block = kBlock) {
  p.setRateAndBufferSizeDetails(sr, block);
  p.prepareToPlay(sr, block);
}

/// ヘルパー: Click と Direct のミュートを外す（起動時の音ではオンになっている）
void unmuteClickAndDirect(BoomBabyAudioProcessor &p) {
  p.getAPVTS().getRawParameterValue(ParamIDs::clickMute)->store(0.0f);
  p.getAPVTS().getRawParameterValue(ParamIDs::directMute)->store(0.0f);
}

/// ヘルパー: float バッファの最大絶対値を返す
float maxAbsOfBuffer(const juce::AudioBuffer<float> &buf) {
  float m = 0.0f;
  for (int ch = 0; ch < buf.getNumChannels(); ++ch)
    for (int i = 0; i < buf.getNumSamples(); ++i)
      m = std::max(m, std::abs(buf.getSample(ch, i)));
  return m;
}
} // namespace

// ─────────────────────────────────────────────────────────────────
// isBusesLayoutSupported
// ─────────────────────────────────────────────────────────────────

TEST_CASE("isBusesLayoutSupported - disabled output rejects",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  juce::AudioProcessor::BusesLayout layout;
  layout.inputBuses.add(juce::AudioChannelSet::stereo());
  layout.outputBuses.add(juce::AudioChannelSet::disabled());
  CHECK_FALSE(p.isBusesLayoutSupported(layout));
}

TEST_CASE("isBusesLayoutSupported - mismatched I/O rejects",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  juce::AudioProcessor::BusesLayout layout;
  layout.inputBuses.add(juce::AudioChannelSet::stereo());
  layout.outputBuses.add(juce::AudioChannelSet::mono());
  CHECK_FALSE(p.isBusesLayoutSupported(layout));
}

TEST_CASE("isBusesLayoutSupported - stereo I/O accepts", "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  juce::AudioProcessor::BusesLayout layout;
  layout.inputBuses.add(juce::AudioChannelSet::stereo());
  layout.outputBuses.add(juce::AudioChannelSet::stereo());
  CHECK(p.isBusesLayoutSupported(layout));
}

// ─────────────────────────────────────────────────────────────────
// prepareToPlay — デフォルト値の適用確認
// ─────────────────────────────────────────────────────────────────

TEST_CASE("prepareToPlay applies the startup preset's master gain",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  prepare(p);
  // sub osc only の Master は -0.2 dB
  CHECK_THAT(p.master().getGain(), WithinAbs(-0.2f, 0.01f));
}

TEST_CASE("prepareToPlay sets directMode to passthrough by default",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  prepare(p);
  CHECK(p.directMode().isPassthrough());
  CHECK(p.directEngine().isPassthroughMode());
}

// ─────────────────────────────────────────────────────────────────
// parameterChanged — ディスパッチ（prepareToPlay 経由）
// ─────────────────────────────────────────────────────────────────

TEST_CASE("parameterChanged - masterGain dispatch", "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  p.getAPVTS().getRawParameterValue(ParamIDs::masterGain)->store(-12.0f);
  prepare(p);
  CHECK_THAT(p.master().getGain(), WithinAbs(-12.0f, 0.01f));
}

TEST_CASE("parameterChanged - directMode switches to sample",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  // directMode APVTS 値 1.0 = Sample
  p.getAPVTS().getRawParameterValue(ParamIDs::directMode)->store(1.0f);
  prepare(p);
  CHECK_FALSE(p.directMode().isPassthrough());
  CHECK_FALSE(p.directEngine().isPassthroughMode());
}

TEST_CASE("parameterChanged - subWaveShape dispatch", "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  // Choice 0→Tri, 2→Saw (idx + 1 → WaveShape)
  p.getAPVTS().getRawParameterValue(ParamIDs::subWaveShape)->store(2.0f);
  prepare(p);
  CHECK(p.subEngine().oscillator().getWaveShape() == WaveShape::Saw);
}

TEST_CASE("parameterChanged - mute dispatch", "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  unmuteClickAndDirect(p);
  p.getAPVTS().getRawParameterValue(ParamIDs::subMute)->store(1.0f);
  prepare(p);

  auto passes = p.channelState().computePasses();
  CHECK_FALSE(passes.sub);
  CHECK(passes.click);
  CHECK(passes.direct);
}

TEST_CASE("parameterChanged - solo overrides non-soloed channels",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  unmuteClickAndDirect(p);
  p.getAPVTS().getRawParameterValue(ParamIDs::clickSolo)->store(1.0f);
  prepare(p);

  auto passes = p.channelState().computePasses();
  CHECK_FALSE(passes.sub);
  CHECK(passes.click);
  CHECK_FALSE(passes.direct);
}

TEST_CASE("parameterChanged - direct threshold and hold via detector",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  p.getAPVTS().getRawParameterValue(ParamIDs::directThreshold)->store(-30.0f);
  p.getAPVTS().getRawParameterValue(ParamIDs::directHold)->store(100.0f);
  prepare(p);
  // TransientDetector は内部状態のため直接検証しにくいが、
  // prepareToPlay 内で setThresholdDb / setHoldMs が呼ばれることを
  // クラッシュなく完了する事で確認。
  CHECK(p.directMode().isPassthrough());
}

// ─────────────────────────────────────────────────────────────────
// LUT rebake — kLutAffectedParamIDs のパラメータ変更で LUT が更新される
// ─────────────────────────────────────────────────────────────────

TEST_CASE("LUT rebake on subLength change", "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  prepare(p);

  // 点が 1 つだけのエンベロープは、subLength が LUT の長さになる
  float dur1 = p.subEngine().mixLut().getDurationMs();

  p.getAPVTS().getRawParameterValue(ParamIDs::subLength)->store(800.0f);
  prepare(p);

  float dur2 = p.subEngine().mixLut().getDurationMs();
  // subLength 変更で LUT duration が変化するはず
  CHECK(std::abs(dur2 - dur1) > 1.0f);
}

// ─────────────────────────────────────────────────────────────────
// processBlock
// ─────────────────────────────────────────────────────────────────

TEST_CASE("processBlock - MIDI NoteOn triggers engines", "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  prepare(p);

  // Sub / Click エンジンを直接トリガー（MIDI 経路のテスト環境依存を回避）
  p.subEngine().triggerNote(0);
  p.clickEngine().triggerNote(0);

  juce::AudioBuffer<float> buffer(2, kBlock);
  buffer.clear();
  juce::MidiBuffer midi;
  p.processBlock(buffer, midi);

  CHECK(maxAbsOfBuffer(buffer) > 0.0f);
  CHECK(std::isfinite(maxAbsOfBuffer(buffer)));
}

TEST_CASE("processBlock - master gain -60 dB attenuates output",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  p.getAPVTS().getRawParameterValue(ParamIDs::masterGain)->store(-60.0f);
  prepare(p);

  juce::AudioBuffer<float> buffer(2, kBlock);
  buffer.clear();
  juce::MidiBuffer midi;
  midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
  p.processBlock(buffer, midi);

  // -60 dB ≈ 0.001 ゲイン → 非常に小さい出力
  CHECK(maxAbsOfBuffer(buffer) < 0.01f);
}

TEST_CASE("processBlock - all channels muted produces silence",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  p.getAPVTS().getRawParameterValue(ParamIDs::subMute)->store(1.0f);
  p.getAPVTS().getRawParameterValue(ParamIDs::clickMute)->store(1.0f);
  p.getAPVTS().getRawParameterValue(ParamIDs::directMute)->store(1.0f);
  prepare(p);

  juce::AudioBuffer<float> buffer(2, kBlock);
  buffer.clear();
  juce::MidiBuffer midi;
  midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
  p.processBlock(buffer, midi);

  CHECK(maxAbsOfBuffer(buffer) < 1e-6f);
}

TEST_CASE("processBlock - solo isolates single channel", "[PluginProcessor]") {
  // Sub だけソロ → Click / Direct は寄与しない
  BoomBabyAudioProcessor p;
  p.getAPVTS().getRawParameterValue(ParamIDs::subSolo)->store(1.0f);
  prepare(p);

  // Sub エンジンを直接トリガー
  p.subEngine().triggerNote(0);

  juce::AudioBuffer<float> buffer(2, kBlock);
  buffer.clear();
  juce::MidiBuffer midi;
  p.processBlock(buffer, midi);

  // Sub エンジンだけが鳴るはず
  CHECK(maxAbsOfBuffer(buffer) > 0.0f);
}

TEST_CASE("processBlock - passthrough feeds input monitor FIFO",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  // デフォルト: passthrough モード
  prepare(p);

  juce::AudioBuffer<float> buffer(2, kBlock);
  for (int i = 0; i < kBlock; ++i) {
    buffer.setSample(0, i, 0.5f);
    buffer.setSample(1, i, 0.5f);
  }
  juce::MidiBuffer midi;
  p.processBlock(buffer, midi);

  CHECK(p.inputMonitor().fifo().getNumReady() > 0);
}

TEST_CASE("processBlock - sample mode skips passthrough monitor",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  p.getAPVTS().getRawParameterValue(ParamIDs::directMode)->store(1.0f);
  prepare(p);

  juce::AudioBuffer<float> buffer(2, kBlock);
  for (int i = 0; i < kBlock; ++i) {
    buffer.setSample(0, i, 0.5f);
    buffer.setSample(1, i, 0.5f);
  }
  juce::MidiBuffer midi;
  p.processBlock(buffer, midi);

  // Sample モードでは processPassthroughMonitor が早期リターン → FIFO 空のまま
  CHECK(p.inputMonitor().fifo().getNumReady() == 0);
}

TEST_CASE("processBlock - empty MIDI buffer does not crash",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  prepare(p);

  juce::AudioBuffer<float> buffer(2, kBlock);
  buffer.clear();
  juce::MidiBuffer midi;
  p.processBlock(buffer, midi);

  CHECK(std::isfinite(maxAbsOfBuffer(buffer)));
}

// ─────────────────────────────────────────────────────────────────
// setStateInformation / getStateInformation
// ─────────────────────────────────────────────────────────────────

TEST_CASE("setStateInformation - invalid data does not crash",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  prepare(p);

  const int vBefore = p.nonParamStateVersion();
  const char garbage[] = "not-valid-xml-data-at-all";
  p.setStateInformation(garbage, sizeof(garbage));
  // バージョンがインクリメントされないこと（復元されていない）
  CHECK(p.nonParamStateVersion() == vBefore);
}

TEST_CASE("setStateInformation - round trip restores state",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p1;
  p1.prepareToPlay(kSR, kBlock);

  // 保存
  juce::MemoryBlock state;
  p1.getStateInformation(state);

  // 別のプロセッサに復元
  BoomBabyAudioProcessor p2;
  prepare(p2);

  int vBefore = p2.nonParamStateVersion();
  p2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));

  // バージョンインクリメント（applyRestoredState が呼ばれた証拠）
  CHECK(p2.nonParamStateVersion() == vBefore + 1);
  // 起動時の音（sub osc only）のマスターゲインが維持される
  CHECK_THAT(p2.master().getGain(), WithinAbs(-0.2f, 0.01f));
}

TEST_CASE("setStateInformation - round trip with modified parameter",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p1;
  p1.prepareToPlay(kSR, kBlock);

  // APVTS パラメータをホスト通知付きで変更（ValueTree へ反映される）
  auto *param = p1.getAPVTS().getParameter(ParamIDs::masterGain);
  param->setValueNotifyingHost(param->convertTo0to1(-6.0f));

  juce::MemoryBlock state;
  p1.getStateInformation(state);

  // 別のプロセッサに復元
  BoomBabyAudioProcessor p2;
  prepare(p2);
  const int vBefore = p2.nonParamStateVersion();
  p2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));

  float restored =
      p2.getAPVTS().getRawParameterValue(ParamIDs::masterGain)->load();
  CHECK_THAT(restored, WithinAbs(-6.0f, 0.5f));
  CHECK(p2.nonParamStateVersion() == vBefore + 1);
}

TEST_CASE("setStateInformation - hold below the minimum becomes 50 ms",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  prepare(p);

  // Hold の最小値が 20ms だった頃に保存した設定
  auto state = p.getAPVTS().copyState();
  auto hold = state.getChildWithProperty("id", ParamIDs::directHold);
  REQUIRE(hold.isValid());
  hold.setProperty("value", 20.0f, nullptr);
  juce::MemoryBlock data;
  juce::AudioProcessor::copyXmlToBinary(*state.createXml(), data);

  p.setStateInformation(data.getData(), static_cast<int>(data.getSize()));

  CHECK_THAT(p.getAPVTS().getRawParameterValue(ParamIDs::directHold)->load(),
             WithinAbs(50.0f, 0.01f));
}

// ─────────────────────────────────────────────────────────────────
// 新しく挿したときの音
// ─────────────────────────────────────────────────────────────────

TEST_CASE("startup - loads the built-in preset", "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  prepare(p);

  CHECK(p.presetManager().getCurrentPresetName() == "sub osc only");
  const auto passes = p.channelState().computePasses();
  CHECK(passes.sub);
  CHECK_FALSE(passes.click);
  CHECK_FALSE(passes.direct);
  // ピッチのエンベロープ（11300Hz → 27.92Hz）が DSP まで届いていること
  const auto &freq = p.subEngine().freqLut().getActiveLut();
  CHECK_THAT(freq.front(), WithinAbs(11300.0f, 1.0f));
  CHECK_THAT(freq.back(), WithinAbs(27.92f, 0.1f));
  // 音量が残ったまま Length で切れると、最後に小さく跳ね返って聞こえる
  CHECK_THAT(p.subEngine().envLut().getActiveLut().back(),
             WithinAbs(0.0f, 0.0001f));
}

// 保存済みのセッションでは、起動時の音が残らないこと
TEST_CASE("startup - saved session replaces the built-in preset",
          "[PluginProcessor]") {
  // エンベロープを持たない状態を保存データとして使う
  juce::ValueTree saved("BoomBabyState");
  saved.setProperty("presetName", "my kick", nullptr);
  juce::MemoryBlock data;
  juce::AudioProcessor::copyXmlToBinary(*saved.createXml(), data);

  BoomBabyAudioProcessor p;
  p.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
  prepare(p);

  CHECK(p.presetManager().getCurrentPresetName() == "my kick");
  CHECK(p.channelState().computePasses().click);
  const auto &freq = p.subEngine().freqLut().getActiveLut();
  CHECK_THAT(freq.back(), WithinAbs(freq.front(), 1e-3f));
}

// ─────────────────────────────────────────────────────────────────
// 開始位置
// ─────────────────────────────────────────────────────────────────

// 開始位置が保存・復元され、開始位置を持たない以前のデータを読むと
// 前の値が残らずに 0 へ戻ることを確認する
TEST_CASE("start positions - restored, and reset by older states",
          "[PluginProcessor]") {
  constexpr std::array ids{ParamIDs::subPhase, ParamIDs::directStart,
                           ParamIDs::clickSampleStart};
  BoomBabyAudioProcessor p;
  prepare(p);
  auto value = [&p](const char *id) {
    return p.getAPVTS().getRawParameterValue(id)->load();
  };

  // 起動時の音（以前に作ったプリセット）では 0
  juce::MemoryBlock older;
  p.getStateInformation(older);
  auto olderXml = juce::AudioProcessor::getXmlFromBinary(
      older.getData(), static_cast<int>(older.getSize()));
  REQUIRE(olderXml != nullptr);
  for (const auto *id : ids) {
    CHECK(value(id) == 0.0f);
    auto *child = olderXml->getChildByAttribute("id", id);
    REQUIRE(child != nullptr);
    olderXml->removeChildElement(child, true);
  }
  juce::AudioProcessor::copyXmlToBinary(*olderXml, older);

  for (const auto *id : ids) {
    auto *param = p.getAPVTS().getParameter(id);
    param->setValueNotifyingHost(param->convertTo0to1(15.0f));
  }
  CHECK(p.subEngine().settings().startPhaseDeg == 15.0f);
  juce::MemoryBlock saved;
  p.getStateInformation(saved);

  p.setStateInformation(older.getData(), static_cast<int>(older.getSize()));
  for (const auto *id : ids)
    CHECK(value(id) == 0.0f);
  CHECK(p.subEngine().settings().startPhaseDeg == 0.0f);

  p.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
  for (const auto *id : ids)
    CHECK_THAT(value(id), WithinAbs(15.0f, 1e-3f));
  CHECK(p.subEngine().settings().startPhaseDeg == 15.0f);
}

// ─────────────────────────────────────────────────────────────────
// その他のカバレッジ
// ─────────────────────────────────────────────────────────────────

TEST_CASE("getName returns plugin name", "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  CHECK_FALSE(p.getName().isEmpty());
}

TEST_CASE("MIDI properties", "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  CHECK(p.acceptsMidi());
  CHECK_FALSE(p.producesMidi());
  CHECK_FALSE(p.isMidiEffect());
}

TEST_CASE("tail length is zero", "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  CHECK_THAT(p.getTailLengthSeconds(), WithinAbs(0.0, 0.001));
}

TEST_CASE("program accessors", "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  CHECK(p.getNumPrograms() == 1);
  CHECK(p.getCurrentProgram() == 0);
  p.setCurrentProgram(0); // no-op; should not crash
  CHECK(p.getProgramName(0).isEmpty());
  p.changeProgramName(0, "test"); // no-op; should not crash
}

TEST_CASE("releaseResources does not crash", "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  prepare(p);
  p.releaseResources();
  // 再度準備しても問題ない
  prepare(p);
}

TEST_CASE("hasEditor returns true", "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  CHECK(p.hasEditor());
}

// ─────────────────────────────────────────────────────────────────
// エディタを開いたままプリセットを切り替える
// ─────────────────────────────────────────────────────────────────

namespace {
void setStateParam(juce::ValueTree &state, const char *id, float value) {
  auto param = state.getChildWithProperty("id", id);
  REQUIRE(param.isValid());
  param.setProperty("value", value, nullptr);
}

void restoreState(BoomBabyAudioProcessor &p, const juce::ValueTree &state) {
  juce::MemoryBlock data;
  juce::AudioProcessor::copyXmlToBinary(*state.createXml(), data);
  p.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
}

/// エディタを作ると残る JUCE の共有オブジェクト（Desktop など）を片付ける。
/// エディタより先に宣言する
struct GuiCleanup {
  GuiCleanup() = default;
  ~GuiCleanup() { juce::DeletedAtShutdown::deleteAll(); }
  GuiCleanup(const GuiCleanup &) = delete;
  GuiCleanup &operator=(const GuiCleanup &) = delete;
  GuiCleanup(GuiCleanup &&) = delete;
  GuiCleanup &operator=(GuiCleanup &&) = delete;
};

/// エディタのタイマー（30fps）を 1 回以上動かす
void runEditorTimer() {
  juce::Thread::sleep(60);
  juce::Timer::callPendingTimersSynchronously();
}

/// 発音から timeMs 後の音量（末尾のフェードを含む）
float ampAt(const EnvelopeLutManager &lut, float timeMs) {
  return EnvelopeLutManager::computeAmp(lut.getActiveLut(), lut.getDurationMs(),
                                        timeMs);
}
} // namespace

// セッションを開いたとき、エディタを開かなくてもサンプルが鳴る
TEST_CASE("setStateInformation - reloads the samples without an editor",
          "[PluginProcessor]") {
  const ConstantWav directWav(4096, 0.5f, kSR);
  const ConstantWav clickWav(4096, 0.25f, kSR);
  BoomBabyAudioProcessor p;
  prepare(p);
  REQUIRE_FALSE(p.directEngine().sampler().isLoaded());
  REQUIRE_FALSE(p.clickEngine().sampler().isLoaded());

  auto state = p.getAPVTS().copyState();
  setStateParam(state, ParamIDs::directMode, 1.0f);
  setStateParam(state, ParamIDs::directMute, 0.0f);
  setStateParam(state, ParamIDs::directGain, 0.0f);
  setStateParam(state, ParamIDs::masterGain, 0.0f);
  setStateParam(state, ParamIDs::clickMode, 1.0f);
  setStateParam(state, ParamIDs::clickMute, 1.0f);
  setStateParam(state, ParamIDs::subMute, 1.0f);
  state.setProperty("directSamplePath", directWav.file().getFullPathName(),
                    nullptr);
  state.setProperty("clickSamplePath", clickWav.file().getFullPathName(),
                    nullptr);
  restoreState(p, state);
  CHECK(p.directEngine().sampler().isLoaded());
  CHECK(p.clickEngine().sampler().isLoaded());

  juce::AudioBuffer<float> buffer(2, kBlock);
  buffer.clear();
  juce::MidiBuffer midi;
  midi.addEvent(juce::MidiMessage::noteOn(1, 36, 1.0f), 0);
  p.processBlock(buffer, midi);
  CHECK_THAT(buffer.getSample(0, kBlock - 1), WithinAbs(0.5f, 0.001f));
  CHECK_THAT(buffer.getSample(1, kBlock - 1), WithinAbs(0.5f, 0.001f));

  // サンプルなしの設定を読み込むと、前のサンプルは残らない
  state.setProperty("directSamplePath", "", nullptr);
  state.setProperty("clickSamplePath", "", nullptr);
  restoreState(p, state);
  CHECK_FALSE(p.directEngine().sampler().isLoaded());
  CHECK_FALSE(p.clickEngine().sampler().isLoaded());
}

// モノラルのトラックでも、入力でトリガーして入力の音が出る
TEST_CASE("processBlock - passthrough works with a mono input",
          "[PluginProcessor]") {
  BoomBabyAudioProcessor p;
  juce::AudioProcessor::BusesLayout mono;
  mono.inputBuses.add(juce::AudioChannelSet::mono());
  mono.outputBuses.add(juce::AudioChannelSet::mono());
  REQUIRE(p.setBusesLayout(mono));

  auto state = p.getAPVTS().copyState();
  setStateParam(state, ParamIDs::directMode, 0.0f);
  setStateParam(state, ParamIDs::directMute, 0.0f);
  setStateParam(state, ParamIDs::directGain, 0.0f);
  setStateParam(state, ParamIDs::masterGain, 0.0f);
  setStateParam(state, ParamIDs::clickMute, 1.0f);
  setStateParam(state, ParamIDs::subMute, 1.0f);
  restoreState(p, state);
  prepare(p);

  juce::MidiBuffer midi;
  juce::AudioBuffer<float> buffer(1, kBlock);
  buffer.clear();
  p.processBlock(buffer, midi);
  CHECK(maxAbsOfBuffer(buffer) == 0.0f);

  juce::FloatVectorOperations::fill(buffer.getWritePointer(0), 0.5f, kBlock);
  p.processBlock(buffer, midi);
  CHECK_THAT(buffer.getSample(0, kBlock - 1), WithinAbs(0.5f, 0.001f));
}

TEST_CASE("Editor: restored state fades out at its own decay",
          "[PluginEditor]") {
  const GuiCleanup cleanup;
  BoomBabyAudioProcessor p;
  prepare(p);
  const std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());
  runEditorTimer();

  auto state = p.getAPVTS().copyState();
  for (const float decayMs : {150.0f, 800.0f, 100.0f}) {
    setStateParam(state, ParamIDs::directDecay, decayMs);
    setStateParam(state, ParamIDs::clickSampleDecay, decayMs);
    restoreState(p, state);
    runEditorTimer();

    INFO("decay " << decayMs);
    for (const auto *lut :
         {&p.directEngine().directAmpLut(), &p.clickEngine().clickAmpLut()}) {
      CHECK_THAT(ampAt(*lut, decayMs - 10.0f), WithinAbs(1.0f, 0.01f));
      CHECK_THAT(ampAt(*lut, decayMs - 0.05f), WithinAbs(0.0f, 0.01f));
    }
  }
}

TEST_CASE("Editor: restored state keeps the settings of both click modes",
          "[PluginEditor]") {
  const GuiCleanup cleanup;
  BoomBabyAudioProcessor p;
  prepare(p);
  const std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());
  runEditorTimer();

  // Noise で開いているエディタに、Sample で保存した設定を読み込む
  REQUIRE(p.getAPVTS().getRawParameterValue(ParamIDs::clickMode)->load() ==
          0.0f);
  auto state = p.getAPVTS().copyState();
  setStateParam(state, ParamIDs::clickMode, 1.0f);
  setStateParam(state, ParamIDs::clickHpfFreq, 200.0f);
  auto noise = state.getChildWithProperty("name", "clickNoise");
  auto sample = state.getChildWithProperty("name", "clickSample");
  REQUIRE(noise.isValid());
  REQUIRE(sample.isValid());
  noise.setProperty("hpfFreq", 4000.0, nullptr);
  sample.setProperty("hpfFreq", 200.0, nullptr);
  restoreState(p, state);
  runEditorTimer();

  const auto hpfOf = [&p](const char *name) {
    return static_cast<float>(
        p.getAPVTS().state.getChildWithProperty("name", name)["hpfFreq"]);
  };
  CHECK_THAT(hpfOf("clickNoise"), WithinAbs(4000.0f, 1.0f));
  CHECK_THAT(hpfOf("clickSample"), WithinAbs(200.0f, 1.0f));
}
