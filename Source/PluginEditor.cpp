#include "PluginEditor.h"
#include "GUI/ClickModeStateUtils.h"
#include "GUI/InfoBoxText.h"
#include "GUI/LutBaker.h"
#include "GUI/WaveformUtils.h"
#include "ParamIDs.h"
#include "PluginProcessor.h"
#include <span>

// ────────────────────────────────────────────────────
// パネルルーティング（Mute/Solo/レベルメーター）
// ────────────────────────────────────────────────────
void BoomBabyAudioProcessorEditor::setupPanelRouting(
    BoomBabyAudioProcessor &p) {
  using enum ChannelState::Channel;
  subPanel.setOnMuteChanged([&p, this](bool m) {
    p.channelState().setMute(sub, m);
    syncParam(ParamIDs::subMute, m ? 1.0f : 0.0f);
    envelopeCurveEditor.setChannelMuted(EnvelopeCurveEditor::Channel::sub, m);
  });
  subPanel.setOnSoloChanged([&p, this](bool s) {
    p.channelState().setSolo(sub, s);
    syncParam(ParamIDs::subSolo, s ? 1.0f : 0.0f);
    envelopeCurveEditor.setChannelSoloed(EnvelopeCurveEditor::Channel::sub, s);
  });
  clickPanel.setOnMuteChanged([&p, this](bool m) {
    p.channelState().setMute(click, m);
    syncParam(ParamIDs::clickMute, m ? 1.0f : 0.0f);
    envelopeCurveEditor.setChannelMuted(EnvelopeCurveEditor::Channel::click, m);
  });
  clickPanel.setOnSoloChanged([&p, this](bool s) {
    p.channelState().setSolo(click, s);
    syncParam(ParamIDs::clickSolo, s ? 1.0f : 0.0f);
    envelopeCurveEditor.setChannelSoloed(EnvelopeCurveEditor::Channel::click,
                                         s);
  });
  directPanel.setOnMuteChanged([&p, this](bool m) {
    p.channelState().setMute(direct, m);
    syncParam(ParamIDs::directMute, m ? 1.0f : 0.0f);
    envelopeCurveEditor.setChannelMuted(EnvelopeCurveEditor::Channel::direct,
                                        m);
  });
  directPanel.setOnSoloChanged([&p, this](bool s) {
    p.channelState().setSolo(direct, s);
    syncParam(ParamIDs::directSolo, s ? 1.0f : 0.0f);
    envelopeCurveEditor.setChannelSoloed(EnvelopeCurveEditor::Channel::direct,
                                         s);
  });

  subPanel.setLevelProvider(
      [&p]() { return p.channelState().getChannelLevelDb(sub); });
  clickPanel.setLevelProvider(
      [&p]() { return p.channelState().getChannelLevelDb(click); });
  directPanel.setLevelProvider(
      [&p]() { return p.channelState().getChannelLevelDb(direct); });

  // Sub フェーダー → ゲインコントロール
  subPanel.getFader().onValueChange = [this] {
    processorRef.subEngine().setGainDb(
        static_cast<float>(subPanel.getFader().getValue()));
    syncParam(ParamIDs::subGain,
              static_cast<float>(subPanel.getFader().getValue()));
  };
  // Click フェーダー → ゲインコントロール
  clickPanel.getFader().onValueChange = [this] {
    processorRef.clickEngine().setGainDb(
        static_cast<float>(clickPanel.getFader().getValue()));
    syncParam(ParamIDs::clickGain,
              static_cast<float>(clickPanel.getFader().getValue()));
  };
  // Direct フェーダー → ゲインコントロール
  directPanel.getFader().onValueChange = [this] {
    processorRef.directEngine().setGainDb(
        static_cast<float>(directPanel.getFader().getValue()));
    syncParam(ParamIDs::directGain,
              static_cast<float>(directPanel.getFader().getValue()));
  };
}

double BoomBabyAudioProcessorEditor::previewSampleRate() const {
  const double sr = processorRef.getSampleRate();
  return sr > 0.0 ? sr : 44100.0;
}

// ────────────────────────────────────────────────────
// 波形表示の長さを全チャンネル最長に合わせる
// ────────────────────────────────────────────────────
void BoomBabyAudioProcessorEditor::updateDisplayDuration() {
  const auto sub = static_cast<float>(subUI.length.slider.getValue());
  const bool isSampleMode = clickUI.modeCombo.getSelectedId() ==
                            std::to_underlying(ClickUI::Mode::Sample);
  const auto clickDecay =
      isSampleMode ? static_cast<float>(clickUI.sample.decay.slider.getValue())
                   : static_cast<float>(clickUI.noise.decaySlider.getValue());
  const auto direct = static_cast<float>(directUI.decay.slider.getValue());
  envelopeCurveEditor.setDisplayDurationMs(std::max({sub, clickDecay, direct}));
}

// ────────────────────────────────────────────────────
// エンベロープ変更時のノブ同期
// ────────────────────────────────────────────────────
void BoomBabyAudioProcessorEditor::onEnvelopeChanged() {
  // スライダー値から直接読むことで、editor 再開時に displayDurationMs が
  // デフォルト (300ms) のまま焼かれるバグを防止。
  const auto subLenMs = static_cast<float>(subUI.length.slider.getValue());
  updateDisplayDuration();
  // Sub LUT: エンベロープ実効区間に全点を集中させる
  bakeLut(envDatas.amp, processorRef.subEngine().envLut(),
          effectiveLutDuration(envDatas.amp, subLenMs));
  bakeLut(envDatas.freq, processorRef.subEngine().freqLut(),
          effectiveLutDuration(envDatas.freq, subLenMs));
  bakeLut(envDatas.dist, processorRef.subEngine().distLut(),
          effectiveLutDuration(envDatas.dist, subLenMs));
  bakeLut(envDatas.mix, processorRef.subEngine().mixLut(),
          effectiveLutDuration(envDatas.mix, subLenMs));
  const auto clickDecayMs =
      static_cast<float>(clickUI.sample.decay.slider.getValue());
  bakeLut(envDatas.clickAmp, processorRef.clickEngine().clickAmpLut(),
          clickDecayMs);
  envelopeCurveEditor.setClickDecayMs(clickDecayMs);
  const auto directDecayMs =
      static_cast<float>(directUI.decay.slider.getValue());
  bakeLut(envDatas.directAmp, processorRef.directEngine().directAmpLut(),
          directDecayMs);
  // 1点=ノブ制御（有効化＋ポイント値をノブに反映）、2点以上=エンベロープ制御（無効化）

  // ValueTree を先に保存しておく。syncParam(silent) → parameterChanged →
  // bakeAllLutsFromState が正しいデータを読めるようにするため。
  saveEnvelopesToState();

  // Amp
  const bool ampCtrl = envDatas.amp.isEnvelopeControlled();
  subUI.knobs[0].setEnabled(!ampCtrl);
  subUI.knobs[0].setTooltip(ampCtrl ? "Click on Amp label to edit envelope"
                                    : "");
  if (!ampCtrl && envDatas.amp.hasPoints()) {
    const float v = envDatas.amp.getPoints()[0].value;
    envDatas.amp.setDefaultValue(v);
    subUI.knobs[0].setValue(v * 100.0, juce::dontSendNotification);
    syncParam(ParamIDs::subAmp, v * 100.0f, true);
  }

  // Freq
  const bool freqCtrl = envDatas.freq.isEnvelopeControlled();
  subUI.knobs[1].setEnabled(!freqCtrl);
  subUI.knobs[1].setTooltip(freqCtrl ? "Click on Freq label to edit envelope"
                                     : "");
  if (!freqCtrl && envDatas.freq.hasPoints()) {
    const float hz = envDatas.freq.getPoints()[0].value;
    envDatas.freq.setDefaultValue(hz);
    subUI.knobs[1].setValue(hz, juce::dontSendNotification);
    syncParam(ParamIDs::subFreq, hz, true);
  }

  // Saturate
  const bool distCtrl = envDatas.dist.isEnvelopeControlled();
  subUI.knobs[3].setEnabled(!distCtrl);
  subUI.knobs[3].setTooltip(
      distCtrl ? "Click on Saturate label to edit envelope" : "");
  if (!distCtrl && envDatas.dist.hasPoints()) {
    const float v = envDatas.dist.getPoints()[0].value;
    envDatas.dist.setDefaultValue(v);
    subUI.knobs[3].setValue(v * 24.0, juce::dontSendNotification);
    syncParam(ParamIDs::subSatDrive, v * 24.0f, true);
  }

  // Mix
  const bool mixCtrl = envDatas.mix.isEnvelopeControlled();
  subUI.knobs[2].setEnabled(!mixCtrl);
  subUI.knobs[2].setTooltip(mixCtrl ? "Click on Mix label to edit envelope"
                                    : "");
  if (!mixCtrl && envDatas.mix.hasPoints()) {
    const float v = envDatas.mix.getPoints()[0].value;
    envDatas.mix.setDefaultValue(v);
    subUI.knobs[2].setValue(v * 100.0, juce::dontSendNotification);
    syncParam(ParamIDs::subMix, v * 100.0f, true);
  }

  // Click Amp
  const bool clickAmpCtrl = envDatas.clickAmp.isEnvelopeControlled();
  clickUI.sample.amp.slider.setEnabled(!clickAmpCtrl);
  clickUI.sample.amp.slider.setTooltip(
      clickAmpCtrl ? "Click on Amp label to edit envelope" : "");
  if (!clickAmpCtrl && envDatas.clickAmp.hasPoints()) {
    const float v = envDatas.clickAmp.getPoints()[0].value;
    envDatas.clickAmp.setDefaultValue(v);
    clickUI.sample.amp.slider.setValue(v * 100.0, juce::dontSendNotification);
    syncParam(ParamIDs::clickSampleAmp, v * 100.0f, true);
  }

  // Direct Amp
  const bool directAmpCtrl = envDatas.directAmp.isEnvelopeControlled();
  directUI.amp.slider.setEnabled(!directAmpCtrl);
  directUI.amp.slider.setTooltip(
      directAmpCtrl ? "Click on Amp label to edit envelope" : "");
  if (!directAmpCtrl && envDatas.directAmp.hasPoints()) {
    const float v = envDatas.directAmp.getPoints()[0].value;
    envDatas.directAmp.setDefaultValue(v);
    directUI.amp.slider.setValue(v * 100.0, juce::dontSendNotification);
    syncParam(ParamIDs::directAmp, v * 100.0f, true);
  }
}

// ────────────────────────────────────────────────────
// エンベロープカーブエディタ内部配線
// ────────────────────────────────────────────────────
void BoomBabyAudioProcessorEditor::setupEnvelopeCurveEditor() {
  envelopeCurveEditor.setOnChange([this] {
    pushEnvUndoIfPending();
    onEnvelopeChanged();
    processorRef.updateHostDisplay(
        juce::AudioProcessor::ChangeDetails().withNonParameterStateChanged(
            true));
  });
  // 初期状態: Amp が選択済み（ラベル色を反映）
  switchEditTarget(EnvelopeCurveEditor::EditTarget::amp);
}

void BoomBabyAudioProcessorEditor::mouseDown(const juce::MouseEvent &e) {
  using enum EnvelopeCurveEditor::EditTarget;
  if (e.eventComponent == &subUI.knobLabels[0])
    switchEditTarget(amp);
  else if (e.eventComponent == &subUI.knobLabels[1])
    switchEditTarget(freq);
  else if (e.eventComponent == &subUI.knobLabels[2])
    switchEditTarget(mix);
  else if (e.eventComponent == &subUI.knobLabels[3])
    switchEditTarget(saturate);
  else if (e.eventComponent == &clickUI.sample.amp.label)
    switchEditTarget(clickAmp);
  else if (e.eventComponent == &directUI.amp.label)
    switchEditTarget(directAmp);
}

namespace {
ParamSnapshot
captureParamSnapshot(const juce::AudioProcessorValueTreeState &apvts) {
  ParamSnapshot snap;
  for (const auto *p : apvts.processor.getParameters())
    if (const auto *rp = dynamic_cast<const juce::RangedAudioParameter *>(p))
      snap.emplace_back(rp->paramID, rp->getValue());
  return snap;
}

void restoreParamSnapshot(const juce::AudioProcessorValueTreeState &apvts,
                          const ParamSnapshot &snap) {
  for (const auto &[id, val] : snap)
    if (auto *p = apvts.getParameter(id))
      if (!juce::approximatelyEqual(p->getValue(), val))
        p->setValueNotifyingHost(val);
}
} // namespace

// ────────────────────────────────────────────────────
// エンベロープ Undo/Redo（プラグイン内部スタック）
// ────────────────────────────────────────────────────
bool BoomBabyAudioProcessorEditor::keyPressed(const juce::KeyPress &key) {
  if (const bool isCmdZ =
          key.getModifiers().isCommandDown() && key.getKeyCode() == 'Z';
      !isCmdZ)
    return false;

  if (key.getModifiers().isShiftDown()) {
    // ── Redo ──
    if (envUndo_.redoStack.empty())
      return false; // スタック空 → ホストに委譲
    auto frame = envUndo_.redoStack.back();
    envUndo_.redoStack.pop_back();
    if (frame.type == EnvUndoState::FrameType::Envelope) {
      envUndo_.undoStack.emplace_back(EnvUndoState::FrameType::Envelope,
                                      envDatas);
      envDatas = frame.snapshot;
      onEnvelopeChanged();
      envelopeCurveEditor.repaint();
      return true;
    } else {
      // Parameter フレーム → 現在値を undo
      // スタックへ保存し、スナップショットから復元
      envUndo_.undoStack.push_back(
          {EnvUndoState::FrameType::Parameter,
           {},
           captureParamSnapshot(processorRef.getAPVTS())});
      restoreParamSnapshot(processorRef.getAPVTS(), frame.paramSnapshot);
      return true;
    }
  } else {
    // ── Undo ──
    if (envUndo_.undoStack.empty())
      return false; // スタック空 → ホストに委譲
    auto frame = envUndo_.undoStack.back();
    envUndo_.undoStack.pop_back();
    if (frame.type == EnvUndoState::FrameType::Envelope) {
      envUndo_.redoStack.emplace_back(EnvUndoState::FrameType::Envelope,
                                      envDatas);
      envDatas = frame.snapshot;
      onEnvelopeChanged();
      envelopeCurveEditor.repaint();
      return true;
    } else {
      // Parameter フレーム → 現在値を redo
      // スタックへ保存し、スナップショットから復元
      envUndo_.redoStack.push_back(
          {EnvUndoState::FrameType::Parameter,
           {},
           captureParamSnapshot(processorRef.getAPVTS())});
      restoreParamSnapshot(processorRef.getAPVTS(), frame.paramSnapshot);
      return true;
    }
  }
}

void BoomBabyAudioProcessorEditor::switchEditTarget(
    EnvelopeCurveEditor::EditTarget t) {
  envelopeCurveEditor.setEditTarget(t);
  using enum EnvelopeCurveEditor::EditTarget;
  const auto kLabel = UIConstants::Colours::labelText;
  subUI.knobLabels[0].setColour(juce::Label::textColourId,
                                t == amp ? UIConstants::Colours::subArc
                                         : kLabel);
  subUI.knobLabels[1].setColour(juce::Label::textColourId,
                                t == freq ? juce::Colours::cyan : kLabel);
  subUI.knobLabels[3].setColour(juce::Label::textColourId,
                                t == saturate ? juce::Colour(0xFFFF9500)
                                              : kLabel);
  subUI.knobLabels[2].setColour(juce::Label::textColourId,
                                t == mix ? juce::Colour(0xFF4CAF50) : kLabel);
  // Click Sample Amp label
  clickUI.sample.amp.label.setColour(
      juce::Label::textColourId,
      t == clickAmp ? UIConstants::Colours::clickArc : kLabel);
  // Direct Amp label
  directUI.amp.label.setColour(juce::Label::textColourId,
                               t == directAmp ? UIConstants::Colours::directArc
                                              : kLabel);
}

// ────────────────────────────────────────────────────
// paint
// ────────────────────────────────────────────────────
BoomBabyAudioProcessorEditor::BoomBabyAudioProcessorEditor(
    BoomBabyAudioProcessor &p)
    : AudioProcessorEditor(&p), processorRef(p), keyboard(p.getKeyboardState()),
      presetBar(p.presetManager()) {
  addAndMakeVisible(presetBar);
  addAndMakeVisible(subPanel);
  addAndMakeVisible(clickPanel);
  addAndMakeVisible(directPanel);
  addAndMakeVisible(keyboard);
  addAndMakeVisible(envelopeCurveEditor);
  addAndMakeVisible(masterSection);
  addAndMakeVisible(infoBox);

  envDatas.freq.setDefaultValue(200.0f);

  // エンベロープ Undo: mouseDown 時に編集前スナップショットを保存
  envUndo_.listener.onMouseDown = [this] {
    envUndo_.pendingPreEdit = envDatas;
    envUndo_.hasPending = true;
  };
  envelopeCurveEditor.addMouseListener(&envUndo_.listener, false);
  envelopeCurveEditor.setWantsKeyboardFocus(true);

  setupPanelRouting(p);
  setupEnvelopeCurveEditor();
  setupClickParams();
  // repaintOrRefreshFn: Noise → 再描画、Sample → プレビュー更新
  clickUI.repaintOrRefreshFn = [this] {
    if (clickUI.modeCombo.getSelectedId() ==
        std::to_underlying(ClickUI::Mode::Sample))
      refreshClickSampleProvider();
    else
      envelopeCurveEditor.repaint();
  };
  setupDirectParams();
  setupSubKnobsRow();
  setupWaveShapeCombo();
  setupLengthBox();

  // マスターフェーダー配線
  masterSection.setOnValueChange([this](float db) {
    processorRef.master().setGain(db);
    syncParam(ParamIDs::masterGain, db);
  });
  masterSection.setLevelProvider(0, [this]() {
    return processorRef.master().getLevelDb(0); // L
  });
  masterSection.setLevelProvider(1, [this]() {
    return processorRef.master().getLevelDb(1); // R
  });
  InfoBox::setInfo(masterSection, InfoText::masterGain);

  setSize(UIConstants::windowWidth,
          UIConstants::presetBarHeight + UIConstants::panelGap +
              UIConstants::windowHeight + UIConstants::expandedAreaHeight +
              UIConstants::panelGap);

  // 入力波形 Timer 開始（30fps）
  waveDisplay_.buf.assign(static_cast<std::size_t>(kWaveDisplayCapacity), 0.0f);
  waveDisplay_.chain.prepare(previewSampleRate());

  // APVTS 状態から UI ウィジェットを復元（DAW が保存した値を反映）
  syncUIFromState();
  waveDisplay_.lastSeenStateVersion = processorRef.nonParamStateVersion();

  startTimerHz(30);
}

BoomBabyAudioProcessorEditor::~BoomBabyAudioProcessorEditor() {
  envelopeCurveEditor.removeMouseListener(&envUndo_.listener);
  stopTimer();
  subUI.wave.combo.setLookAndFeel(nullptr);
  clickUI.modeCombo.setLookAndFeel(nullptr);
  directUI.modeCombo.setLookAndFeel(nullptr);
  directUI.hold.slider.setLookAndFeel(nullptr);
}

// ────────────────────────────────────────────────────
// APVTS ↔ UI 同期ヘルパー
// ────────────────────────────────────────────────────
void BoomBabyAudioProcessorEditor::syncParam(const char *id, float value,
                                             bool silent) {
  auto *p = processorRef.getAPVTS().getParameter(id);
  if (p == nullptr)
    return;
  if (!silent &&
      (envUndo_.undoStack.empty() ||
       envUndo_.undoStack.back().type != EnvUndoState::FrameType::Parameter)) {
    envUndo_.redoStack.clear();
    envUndo_.undoStack.push_back(
        {EnvUndoState::FrameType::Parameter,
         {},
         captureParamSnapshot(processorRef.getAPVTS())});
    if (static_cast<int>(envUndo_.undoStack.size()) > kMaxEnvUndoSteps)
      envUndo_.undoStack.erase(envUndo_.undoStack.begin());
  }
  p->setValueNotifyingHost(p->convertTo0to1(value));
}

void BoomBabyAudioProcessorEditor::pushEnvUndoIfPending() {
  if (envUndo_.hasPending) {
    envUndo_.redoStack.clear();
    envUndo_.undoStack.emplace_back(EnvUndoState::FrameType::Envelope,
                                    envUndo_.pendingPreEdit);
    if (static_cast<int>(envUndo_.undoStack.size()) > kMaxEnvUndoSteps)
      envUndo_.undoStack.erase(envUndo_.undoStack.begin());
    envUndo_.hasPending = false;
  } else {
    // ホイール操作など onDragStart なしで onValueChange が呼ばれた場合:
    // 連続変更を 1 つの Envelope フレームにまとめる（直前が Envelope なら
    // skip）
    if (envUndo_.undoStack.empty() ||
        envUndo_.undoStack.back().type != EnvUndoState::FrameType::Envelope) {
      envUndo_.redoStack.clear();
      envUndo_.undoStack.emplace_back(EnvUndoState::FrameType::Envelope,
                                      envDatas);
      if (static_cast<int>(envUndo_.undoStack.size()) > kMaxEnvUndoSteps)
        envUndo_.undoStack.erase(envUndo_.undoStack.begin());
    }
  }
}

void BoomBabyAudioProcessorEditor::syncUIFromState() {
  const auto &apvts = processorRef.getAPVTS();
  auto load = [&](const char *id) {
    return apvts.getRawParameterValue(id)->load();
  };

  // dontSendNotification で onValueChange を発火させない。
  // prepareToPlay() で DSP は初期化済みなので、ここでは表示のみ更新。
  constexpr auto notify = juce::dontSendNotification;

  // ── Sub ──
  // Length を先に復元（bakeLut が表示期間に依存するため）
  subUI.length.slider.setValue(load(ParamIDs::subLength), notify);
  subUI.wave.combo.setSelectedId(
      static_cast<int>(load(ParamIDs::subWaveShape)) + 1, notify);
  subUI.knobs[0].setValue(load(ParamIDs::subAmp), notify);
  subUI.knobs[1].setValue(load(ParamIDs::subFreq), notify);
  subUI.phase.slider.setValue(load(ParamIDs::subPhase), notify);
  subUI.knobs[2].setValue(load(ParamIDs::subMix), notify);
  subUI.knobs[3].setValue(load(ParamIDs::subSatDrive), notify);
  subUI.saturateClipType.setSelected(
      static_cast<int>(load(ParamIDs::subSatClipType)), false);
  subUI.knobs[4].setValue(load(ParamIDs::subTone1), notify);
  subUI.knobs[5].setValue(load(ParamIDs::subTone2), notify);
  subUI.knobs[6].setValue(load(ParamIDs::subTone3), notify);
  subUI.knobs[7].setValue(load(ParamIDs::subTone4), notify);
  subPanel.getFader().setValue(load(ParamIDs::subGain), notify);
  subPanel.setMuteState(load(ParamIDs::subMute) >= 0.5f);
  subPanel.setSoloState(load(ParamIDs::subSolo) >= 0.5f);

  // ── Click ──
  const auto clickModeIdx = static_cast<int>(load(ParamIDs::clickMode));
  clickUI.modeCombo.setSelectedId(clickModeIdx + 1, notify);
  clickUI.noise.decaySlider.setValue(load(ParamIDs::clickNoiseDecay), notify);
  clickUI.noise.bpf1.freqSlider.setValue(load(ParamIDs::clickBpf1Freq), notify);
  clickUI.noise.bpf1.qSlider.setValue(load(ParamIDs::clickBpf1Q), notify);
  {
    constexpr std::array kSlopes = {12, 24, 48};
    clickUI.noise.bpf1.slopeSelector.setSlope(kSlopes[static_cast<std::size_t>(
        static_cast<int>(load(ParamIDs::clickBpf1Slope)))]);
    clickUI.hpf.slope.setSlope(kSlopes[static_cast<std::size_t>(
        static_cast<int>(load(ParamIDs::clickHpfSlope)))]);
    clickUI.lpf.slope.setSlope(kSlopes[static_cast<std::size_t>(
        static_cast<int>(load(ParamIDs::clickLpfSlope)))]);
  }
  clickUI.sample.pitch.slider.setValue(load(ParamIDs::clickSamplePitch),
                                       notify);
  clickUI.sample.start.slider.setValue(load(ParamIDs::clickSampleStart),
                                       notify);
  clickUI.sample.amp.slider.setValue(load(ParamIDs::clickSampleAmp), notify);
  clickUI.sample.decay.slider.setValue(load(ParamIDs::clickSampleDecay),
                                       notify);
  clickUI.noise.saturator.driveSlider.setValue(load(ParamIDs::clickDrive),
                                               notify);
  clickUI.noise.saturator.clipType.setSelected(
      static_cast<int>(load(ParamIDs::clickClipType)), false);
  clickUI.hpf.slider.setValue(load(ParamIDs::clickHpfFreq), notify);
  clickUI.hpf.qSlider.setValue(load(ParamIDs::clickHpfQ), notify);
  clickUI.lpf.slider.setValue(load(ParamIDs::clickLpfFreq), notify);
  clickUI.lpf.qSlider.setValue(load(ParamIDs::clickLpfQ), notify);
  clickPanel.getFader().setValue(load(ParamIDs::clickGain), notify);
  clickPanel.setMuteState(load(ParamIDs::clickMute) >= 0.5f);
  clickPanel.setSoloState(load(ParamIDs::clickSolo) >= 0.5f);

  // Mode → 表示切替のみ（DSP は prepareToPlay で初期化済み）
  clickUI.setModeVisible(clickModeIdx == 1);

  // ── Direct ──
  const auto directModeIdx = static_cast<int>(load(ParamIDs::directMode));
  directUI.modeCombo.setSelectedId(directModeIdx + 1, notify);
  directUI.pitch.slider.setValue(load(ParamIDs::directPitch), notify);
  directUI.sample.start.slider.setValue(load(ParamIDs::directStart), notify);
  directUI.amp.slider.setValue(load(ParamIDs::directAmp), notify);
  directUI.saturator.driveSlider.setValue(load(ParamIDs::directDrive), notify);
  directUI.saturator.clipType.setSelected(
      static_cast<int>(load(ParamIDs::directClipType)), false);
  directUI.decay.slider.setValue(load(ParamIDs::directDecay), notify);
  directUI.hpf.slider.setValue(load(ParamIDs::directHpfFreq), notify);
  directUI.hpf.qSlider.setValue(load(ParamIDs::directHpfQ), notify);
  {
    constexpr std::array kSlopes = {12, 24, 48};
    directUI.hpf.slope.setSlope(kSlopes[static_cast<std::size_t>(
        static_cast<int>(load(ParamIDs::directHpfSlope)))]);
    directUI.lpf.slope.setSlope(kSlopes[static_cast<std::size_t>(
        static_cast<int>(load(ParamIDs::directLpfSlope)))]);
  }
  directUI.lpf.slider.setValue(load(ParamIDs::directLpfFreq), notify);
  directUI.lpf.qSlider.setValue(load(ParamIDs::directLpfQ), notify);
  directUI.threshold.slider.setValue(load(ParamIDs::directThreshold), notify);
  directUI.hold.slider.setValue(load(ParamIDs::directHold), notify);
  directPanel.getFader().setValue(load(ParamIDs::directGain), notify);
  directPanel.setMuteState(load(ParamIDs::directMute) >= 0.5f);
  directPanel.setSoloState(load(ParamIDs::directSolo) >= 0.5f);

  // Mode → 表示切替のみ（DSP は prepareToPlay で初期化済み）
  const bool isSample = directModeIdx == 1;
  directUI.sample.loadButton.setVisible(isSample);
  {
    const bool isPt = processorRef.directMode().isPassthrough();
    directUI.applyPassthroughVisibility(isPt);
    processorRef.directMode().detector().setEnabled(isPt);
  }

  // ── Master ──
  masterSection.setValueDb(load(ParamIDs::masterGain));

  // ── Mute/Solo: envelopeCurveEditor 同期 ──
  using EC = EnvelopeCurveEditor::Channel;
  envelopeCurveEditor.setChannelMuted(EC::sub, load(ParamIDs::subMute) >= 0.5f);
  envelopeCurveEditor.setChannelSoloed(EC::sub,
                                       load(ParamIDs::subSolo) >= 0.5f);
  envelopeCurveEditor.setChannelMuted(EC::click,
                                      load(ParamIDs::clickMute) >= 0.5f);
  envelopeCurveEditor.setChannelSoloed(EC::click,
                                       load(ParamIDs::clickSolo) >= 0.5f);
  envelopeCurveEditor.setChannelMuted(EC::direct,
                                      load(ParamIDs::directMute) >= 0.5f);
  envelopeCurveEditor.setChannelSoloed(EC::direct,
                                       load(ParamIDs::directSolo) >= 0.5f);

  // ── エンベロープデータ復元＋LUT 再ベイク ──
  loadEnvelopesFromState();

  // モード変更後のレイアウト更新（Sample ノブの bounds を確定させる）
  resized();
}

// ────────────────────────────────────────────────────
// APVTS ポーリング（timerCallback 用：サイレント更新）
// ────────────────────────────────────────────────────
void BoomBabyAudioProcessorEditor::pollUIFromAPVTS() {
  // DAW Undo/Redo 検出:
  // 非パラメータ状態（エンベロープ等）が復元されたら再読み込み
  if (const int v = processorRef.nonParamStateVersion();
      v != waveDisplay_.lastSeenStateVersion) {
    waveDisplay_.lastSeenStateVersion = v;
    loadEnvelopesFromState();
    presetBar.refreshPresetName();
  }

  const auto &apvts = processorRef.getAPVTS();
  auto load = [&](const char *id) {
    return apvts.getRawParameterValue(id)->load();
  };
  constexpr auto silent = juce::dontSendNotification;
  constexpr std::array kSlopes = {12, 24, 48};

  // ── Sub ──
  subUI.length.slider.setValue(load(ParamIDs::subLength), silent);
  {
    const int waveId = static_cast<int>(load(ParamIDs::subWaveShape)) + 1;
    if (subUI.wave.combo.getSelectedId() != waveId)
      subUI.wave.combo.setSelectedId(waveId, silent);
  }
  subUI.knobs[0].setValue(load(ParamIDs::subAmp), silent);
  subUI.knobs[1].setValue(load(ParamIDs::subFreq), silent);
  subUI.phase.slider.setValue(load(ParamIDs::subPhase), silent);
  subUI.knobs[2].setValue(load(ParamIDs::subMix), silent);
  subUI.knobs[3].setValue(load(ParamIDs::subSatDrive), silent);
  subUI.saturateClipType.setSelected(
      static_cast<int>(load(ParamIDs::subSatClipType)), false);
  subUI.knobs[4].setValue(load(ParamIDs::subTone1), silent);
  subUI.knobs[5].setValue(load(ParamIDs::subTone2), silent);
  subUI.knobs[6].setValue(load(ParamIDs::subTone3), silent);
  subUI.knobs[7].setValue(load(ParamIDs::subTone4), silent);
  subPanel.getFader().setValue(load(ParamIDs::subGain), silent);
  subPanel.setMuteState(load(ParamIDs::subMute) >= 0.5f);
  subPanel.setSoloState(load(ParamIDs::subSolo) >= 0.5f);
  envelopeCurveEditor.setChannelMuted(EnvelopeCurveEditor::Channel::sub,
                                      load(ParamIDs::subMute) >= 0.5f);
  envelopeCurveEditor.setChannelSoloed(EnvelopeCurveEditor::Channel::sub,
                                       load(ParamIDs::subSolo) >= 0.5f);

  // ── Click ──
  {
    const int modeId = static_cast<int>(load(ParamIDs::clickMode)) + 1;
    if (clickUI.modeCombo.getSelectedId() != modeId) {
      // 旧モードの共有パラメーターを保存してからコンボ切替
      const bool wasSample = clickUI.modeCombo.getSelectedId() ==
                             std::to_underlying(ClickUI::Mode::Sample);
      saveModeStateFromWidgets(clickUI, wasSample ? clickUI.sampleState
                                                  : clickUI.noiseState);
      clickUI.modeCombo.setSelectedId(modeId, silent);
      clickUI.setModeVisible(modeId ==
                             std::to_underlying(ClickUI::Mode::Sample));
      // エンベローププロバイダーを切替
      if (modeId == std::to_underlying(ClickUI::Mode::Sample)) {
        envelopeCurveEditor.setClickPreviewProvider(nullptr);
        refreshClickSampleProvider();
      } else {
        envelopeCurveEditor.setClickNoiseEnvProvider(clickUI.noiseProvider);
      }
      resized(); // モード変更後のレイアウト更新（Sample ノブの bounds 確定）
    }
  }
  clickUI.noise.decaySlider.setValue(load(ParamIDs::clickNoiseDecay), silent);
  clickUI.noise.bpf1.freqSlider.setValue(load(ParamIDs::clickBpf1Freq), silent);
  clickUI.noise.bpf1.qSlider.setValue(load(ParamIDs::clickBpf1Q), silent);
  clickUI.noise.bpf1.slopeSelector.setSlope(kSlopes[static_cast<std::size_t>(
      static_cast<int>(load(ParamIDs::clickBpf1Slope)))]);
  clickUI.sample.pitch.slider.setValue(load(ParamIDs::clickSamplePitch),
                                       silent);
  clickUI.sample.start.slider.setValue(load(ParamIDs::clickSampleStart),
                                       silent);
  clickUI.sample.amp.slider.setValue(load(ParamIDs::clickSampleAmp), silent);
  clickUI.sample.decay.slider.setValue(load(ParamIDs::clickSampleDecay),
                                       silent);
  clickUI.noise.saturator.driveSlider.setValue(load(ParamIDs::clickDrive),
                                               silent);
  clickUI.noise.saturator.clipType.setSelected(
      static_cast<int>(load(ParamIDs::clickClipType)), false);
  clickUI.hpf.slider.setValue(load(ParamIDs::clickHpfFreq), silent);
  clickUI.hpf.qSlider.setValue(load(ParamIDs::clickHpfQ), silent);
  clickUI.hpf.slope.setSlope(kSlopes[static_cast<std::size_t>(
      static_cast<int>(load(ParamIDs::clickHpfSlope)))]);
  clickUI.lpf.slider.setValue(load(ParamIDs::clickLpfFreq), silent);
  clickUI.lpf.qSlider.setValue(load(ParamIDs::clickLpfQ), silent);
  clickUI.lpf.slope.setSlope(kSlopes[static_cast<std::size_t>(
      static_cast<int>(load(ParamIDs::clickLpfSlope)))]);
  clickPanel.getFader().setValue(load(ParamIDs::clickGain), silent);
  clickPanel.setMuteState(load(ParamIDs::clickMute) >= 0.5f);
  clickPanel.setSoloState(load(ParamIDs::clickSolo) >= 0.5f);
  envelopeCurveEditor.setChannelMuted(EnvelopeCurveEditor::Channel::click,
                                      load(ParamIDs::clickMute) >= 0.5f);
  envelopeCurveEditor.setChannelSoloed(EnvelopeCurveEditor::Channel::click,
                                       load(ParamIDs::clickSolo) >= 0.5f);

  // ── Direct ──
  {
    const int modeId = static_cast<int>(load(ParamIDs::directMode)) + 1;
    if (directUI.modeCombo.getSelectedId() != modeId) {
      directUI.modeCombo.setSelectedId(modeId, silent);
      const bool isSample =
          (modeId == std::to_underlying(DirectUI::Mode::Sample));
      directUI.sample.loadButton.setVisible(isSample);
      {
        const bool isPt = processorRef.directMode().isPassthrough();
        directUI.applyPassthroughVisibility(isPt);
        processorRef.directMode().detector().setEnabled(isPt);
      }
      resized(); // モード変更後のレイアウト更新
    }
  }
  directUI.pitch.slider.setValue(load(ParamIDs::directPitch), silent);
  directUI.sample.start.slider.setValue(load(ParamIDs::directStart), silent);
  directUI.amp.slider.setValue(load(ParamIDs::directAmp), silent);
  directUI.saturator.driveSlider.setValue(load(ParamIDs::directDrive), silent);
  directUI.saturator.clipType.setSelected(
      static_cast<int>(load(ParamIDs::directClipType)), false);
  directUI.decay.slider.setValue(load(ParamIDs::directDecay), silent);
  directUI.hpf.slider.setValue(load(ParamIDs::directHpfFreq), silent);
  directUI.hpf.qSlider.setValue(load(ParamIDs::directHpfQ), silent);
  directUI.hpf.slope.setSlope(kSlopes[static_cast<std::size_t>(
      static_cast<int>(load(ParamIDs::directHpfSlope)))]);
  directUI.lpf.slider.setValue(load(ParamIDs::directLpfFreq), silent);
  directUI.lpf.qSlider.setValue(load(ParamIDs::directLpfQ), silent);
  directUI.lpf.slope.setSlope(kSlopes[static_cast<std::size_t>(
      static_cast<int>(load(ParamIDs::directLpfSlope)))]);
  directUI.threshold.slider.setValue(load(ParamIDs::directThreshold), silent);
  directUI.hold.slider.setValue(load(ParamIDs::directHold), silent);
  directPanel.getFader().setValue(load(ParamIDs::directGain), silent);
  directPanel.setMuteState(load(ParamIDs::directMute) >= 0.5f);
  directPanel.setSoloState(load(ParamIDs::directSolo) >= 0.5f);
  envelopeCurveEditor.setChannelMuted(EnvelopeCurveEditor::Channel::direct,
                                      load(ParamIDs::directMute) >= 0.5f);
  envelopeCurveEditor.setChannelSoloed(EnvelopeCurveEditor::Channel::direct,
                                       load(ParamIDs::directSolo) >= 0.5f);

  // ── Master ──
  masterSection.setValueDb(load(ParamIDs::masterGain));

  // ── 波形表示 duration 同期 ──
  // DAW Undo/Redo で subLength/clickDecay/directDecay が変わった場合に
  // 波形表示の横幅を追従させる（silent 更新では onValueChange
  // が発火しないため）
  updateDisplayDuration();

  // ── 波形プレビュー再構築 ──
  // Drive/HPF/LPF 等の変更が Undo されても onValueChange が発火しないため、
  // ここで波形プレビューを更新する。
  // - Noise: repaint だけで OK（provider が live slider 値を参照）
  // - Sample: 設定が変わっていれば drive/filter を適用し直す
  //   （未変更・サンプル未ロード時は再計算しない）
  clickUI.repaintOrRefreshFn();
  refreshDirectProvider();

  // Sub: tone1-4 の DSP 同期（silent 復元では onValueChange 不発火）
  for (int i = 0; i < 4; ++i) {
    const auto gain =
        static_cast<float>(
            subUI.knobs[static_cast<std::size_t>(i + 4)].getValue()) /
        100.0f;
    processorRef.subEngine().oscillator().setHarmonicGain(i + 1, gain);
  }
  // Sub の波形は毎回 DSP の現在の設定と比べ、変わっていれば計算し直す。
  // つまみやエンベロープの操作もここで反映される
  envelopeCurveEditor.setSubWave(
      subUI.preview.get(processorRef.subEngine(), previewSampleRate()));
  refreshCancellation();
  envelopeCurveEditor.repaint();
}

// ────────────────────────────────────────────────────
// エンベロープデータ ↔ APVTS ValueTree シリアライズ
// ────────────────────────────────────────────────────
namespace {
const juce::Identifier kEnvelopeTag{"ENVELOPE"};
const juce::Identifier kPointTag{"POINT"};
const juce::Identifier kPropName{"name"};
const juce::Identifier kPropDefault{"defaultValue"};
const juce::Identifier kPropTimeMs{"timeMs"};
const juce::Identifier kPropValue{"value"};
const juce::Identifier kPropCurve{"curve"};

juce::ValueTree envelopeToTree(const char *name, const EnvelopeData &env) {
  juce::ValueTree tree{kEnvelopeTag};
  tree.setProperty(kPropName, juce::String(name), nullptr);
  tree.setProperty(kPropDefault, env.getDefaultValue(), nullptr);
  for (auto &pt : env.getPoints()) {
    juce::ValueTree ptTree{kPointTag};
    ptTree.setProperty(kPropTimeMs, pt.timeMs, nullptr);
    ptTree.setProperty(kPropValue, pt.value, nullptr);
    ptTree.setProperty(kPropCurve, pt.curve, nullptr);
    tree.addChild(ptTree, -1, nullptr);
  }
  return tree;
}

juce::ValueTree findEnvInState(const juce::ValueTree &state, const char *name) {
  for (int i = 0; i < state.getNumChildren(); ++i) {
    auto child = state.getChild(i);
    if (child.hasType(kEnvelopeTag) &&
        child.getProperty(kPropName).toString() == name)
      return child;
  }
  return {};
}

void treeToEnvelope(const juce::ValueTree &tree, EnvelopeData &env) {
  env.clearPoints();
  env.setDefaultValue(tree.getProperty(kPropDefault, 1.0f));
  for (int i = 0; i < tree.getNumChildren(); ++i) {
    auto pt = tree.getChild(i);
    if (!pt.hasType(kPointTag))
      continue;
    const float t = pt.getProperty(kPropTimeMs, 0.0f);
    const float v = pt.getProperty(kPropValue, 1.0f);
    const float c = pt.getProperty(kPropCurve, 0.0f);
    env.addPoint(t, v);
    // addPoint doesn't set curve — set it on the last-added point
    const int idx = static_cast<int>(env.getPoints().size()) - 1;
    env.setSegmentCurve(idx, c);
  }
}

const juce::Identifier kClickModeStateTag{"CLICK_MODE_STATE"};

juce::ValueTree modeStateToTree(const char *name, const auto &ms) {
  juce::ValueTree t{kClickModeStateTag};
  t.setProperty("name", juce::String(name), nullptr);
  t.setProperty("hpfFreq", ms.hpfFreq, nullptr);
  t.setProperty("hpfQ", ms.hpfQ, nullptr);
  t.setProperty("hpfSlope", ms.hpfSlope, nullptr);
  t.setProperty("lpfFreq", ms.lpfFreq, nullptr);
  t.setProperty("lpfQ", ms.lpfQ, nullptr);
  t.setProperty("lpfSlope", ms.lpfSlope, nullptr);
  t.setProperty("drive", ms.drive, nullptr);
  t.setProperty("clipType", ms.clipType, nullptr);
  return t;
}

void treeToModeState(const juce::ValueTree &t, auto &ms) {
  ms.hpfFreq = static_cast<double>(t.getProperty("hpfFreq", 20.0));
  ms.hpfQ = static_cast<double>(t.getProperty("hpfQ", 0.71));
  ms.hpfSlope = static_cast<int>(t.getProperty("hpfSlope", 12));
  ms.lpfFreq = static_cast<double>(t.getProperty("lpfFreq", 20000.0));
  ms.lpfQ = static_cast<double>(t.getProperty("lpfQ", 0.71));
  ms.lpfSlope = static_cast<int>(t.getProperty("lpfSlope", 12));
  ms.drive = static_cast<double>(t.getProperty("drive", 0.0));
  ms.clipType = static_cast<int>(t.getProperty("clipType", 0));
}

} // namespace

void BoomBabyAudioProcessorEditor::saveEnvelopesToState() {
  auto &state = processorRef.getAPVTS().state;

  // 既存の ENVELOPE 子ノードを全削除
  for (int i = state.getNumChildren(); --i >= 0;)
    if (state.getChild(i).hasType(kEnvelopeTag))
      state.removeChild(i, nullptr);

  // 6 つのエンベロープを書き込み
  state.addChild(envelopeToTree("amp", envDatas.amp), -1, nullptr);
  state.addChild(envelopeToTree("freq", envDatas.freq), -1, nullptr);
  state.addChild(envelopeToTree("dist", envDatas.dist), -1, nullptr);
  state.addChild(envelopeToTree("mix", envDatas.mix), -1, nullptr);
  state.addChild(envelopeToTree("clickAmp", envDatas.clickAmp), -1, nullptr);
  state.addChild(envelopeToTree("directAmp", envDatas.directAmp), -1, nullptr);

  // サンプルファイルパスを保存
  state.setProperty("directSamplePath", directUI.sample.loadedFilePath,
                    nullptr);
  state.setProperty("clickSamplePath", clickUI.sample.loadedFilePath, nullptr);

  // Click ModeState を保存（アクティブモードはウィジェットから取得）
  const bool clickIsSample = clickUI.modeCombo.getSelectedId() ==
                             std::to_underlying(ClickUI::Mode::Sample);
  auto noiseSt = clickUI.noiseState;
  auto sampleSt = clickUI.sampleState;
  saveModeStateFromWidgets(clickUI, clickIsSample ? sampleSt : noiseSt);

  for (int i = state.getNumChildren(); --i >= 0;)
    if (state.getChild(i).hasType(kClickModeStateTag))
      state.removeChild(i, nullptr);
  state.addChild(modeStateToTree("clickNoise", noiseSt), -1, nullptr);
  state.addChild(modeStateToTree("clickSample", sampleSt), -1, nullptr);
}

void BoomBabyAudioProcessorEditor::loadEnvelopesFromState() {
  const auto &state = processorRef.getAPVTS().state;

  struct EnvEntry {
    const char *name;
    EnvelopeData &data;
  };
  std::array<EnvEntry, 6> entries = {{
      {"amp", envDatas.amp},
      {"freq", envDatas.freq},
      {"dist", envDatas.dist},
      {"mix", envDatas.mix},
      {"clickAmp", envDatas.clickAmp},
      {"directAmp", envDatas.directAmp},
  }};

  for (auto &[name, data] : entries) {
    auto tree = findEnvInState(state, name);
    if (tree.isValid())
      treeToEnvelope(tree, data);
    else {
      data.clearPoints();
      data.addPoint(0.0f, data.getDefaultValue());
    }
  }

  // サンプルファイルパスを先に復元（onEnvelopeChanged → saveEnvelopesToState
  // で上書きされる前に loadedFilePath をセットしておく）
  if (const auto directPath = state.getProperty("directSamplePath").toString();
      directPath.isNotEmpty()) {
    const juce::File f{directPath};
    if (f.existsAsFile())
      onSampleFileChosen(f);
  } else {
    directUI.sample.loadedFilePath = {};
    directUI.sample.loadButton.setButtonText("Drop or Click to Load");
    directUI.sample.loadButton.setHasFile(false);
    directUI.sample.preview.clear();
    envelopeCurveEditor.setDirectProvider(nullptr);
  }

  if (const auto clickPath = state.getProperty("clickSamplePath").toString();
      clickPath.isNotEmpty()) {
    const juce::File f{clickPath};
    if (f.existsAsFile())
      onClickSampleFileChosen(f);
  } else {
    clickUI.sample.loadedFilePath = {};
    clickUI.sample.loadButton.setButtonText("Drop or Click to Load");
    clickUI.sample.loadButton.setHasFile(false);
    clickUI.sample.preview.clear();
    envelopeCurveEditor.setClickPreviewProvider(nullptr);
  }

  // Click ModeState を復元
  for (int i = 0; i < state.getNumChildren(); ++i) {
    auto child = state.getChild(i);
    if (!child.hasType(kClickModeStateTag))
      continue;
    const auto name = child.getProperty(kPropName).toString();
    if (name == "clickNoise")
      treeToModeState(child, clickUI.noiseState);
    else if (name == "clickSample")
      treeToModeState(child, clickUI.sampleState);
  }

  // アクティブモードのウィジェットに反映
  // APVTS パラメータから読み取る（pollUIFromAPVTS 経由の場合、
  // コンボがまだ旧モードのため widget ではなくパラメータが正しい）
  const bool clickIsSample =
      static_cast<int>(processorRef.getAPVTS()
                           .getRawParameterValue(ParamIDs::clickMode)
                           ->load()) +
          1 ==
      std::to_underlying(ClickUI::Mode::Sample);
  restoreModeStateToWidgets(
      clickUI, clickIsSample ? clickUI.sampleState : clickUI.noiseState,
      processorRef.clickEngine());

  // 波形プロバイダーを正しいモードに切り替える
  // （setupClickParams が常に Noise プロバイダーをセットするため）
  if (clickIsSample) {
    envelopeCurveEditor.setClickPreviewProvider(nullptr);
    refreshClickSampleProvider(); // サンプル未ロード時は早期 return で空表示
  } else {
    envelopeCurveEditor.setClickNoiseEnvProvider(clickUI.noiseProvider);
  }

  // LUT 再ベイク＋ノブ有効/無効同期
  onEnvelopeChanged();

  // onEnvelopeChanged() で正しい decay duration がベイクされた後に
  // Direct プレビューを再構築（lambda が ampDurMs をキャプチャするため）
  refreshDirectProvider();
}

void BoomBabyAudioProcessorEditor::timerCallback() {
  // DAW Undo/Redo / オートメーション: APVTS 値とウィジェットを同期
  pollUIFromAPVTS();

  // InfoBox: マウスホバーのパラメーター説明を更新
  infoBox.pollMouseHover();

  // Direct がパススルーモードの場合のみリアルタイム入力波形を表示
  if (!processorRef.directMode().isPassthrough()) {
    envelopeCurveEditor.setUseRealtimeInput(false);
    return;
  }

  // FIFO から利用可能なサンプルを、DSP と同じフィルタに通しながら
  // ローリング表示バッファに追記
  auto &fifo = processorRef.inputMonitor().fifo();
  const auto &src = processorRef.inputMonitor().data();
  if (const int avail = fifo.getNumReady(); avail > 0) {
    int s1;
    int sz1;
    int s2;
    int sz2;
    fifo.prepareToRead(avail, s1, sz1, s2, sz2);
    const int cap = kWaveDisplayCapacity;
    auto &chain = waveDisplay_.chain;
    if (const double sr = previewSampleRate();
        !juce::exactlyEqual(sr, chain.sampleRate()))
      chain.prepare(sr);
    chain.setSettings(WaveformUtils::readChainSettings(
        directUI.hpf, directUI.lpf, directUI.saturator));
    auto writeToRing = [&](std::span<const float> data) {
      for (const float s : data) {
        // 無音は DSP（renderPassthrough）と同じくフィルタを通さず 0 とする
        waveDisplay_.buf[static_cast<std::size_t>(waveDisplay_.pos)] =
            s == 0.0f ? 0.0f : chain.process(0, s);
        waveDisplay_.pos = (waveDisplay_.pos + 1) % cap;
        waveDisplay_.filled = std::min(waveDisplay_.filled + 1, cap);
      }
    };
    writeToRing(
        std::span<const float>{src.data() + s1, static_cast<std::size_t>(sz1)});
    if (sz2 > 0)
      writeToRing(std::span<const float>{src.data() + s2,
                                         static_cast<std::size_t>(sz2)});
    fifo.finishedRead(sz1 + sz2);
  }

  const int w = envelopeCurveEditor.getWidth();
  if (w <= 0 || waveDisplay_.filled == 0)
    return;

  // 最新 500ms 分（最大 waveDisplay_.filled サンプル）を幅ピクセルに射影
  const int cap = kWaveDisplayCapacity;
  const auto smp500ms =
      static_cast<int>(processorRef.getSampleRate() * 0.5); // SR に依存
  const int dispSmp = std::min(waveDisplay_.filled, std::min(smp500ms, cap));
  const int startPos = (waveDisplay_.pos - dispSmp + cap) % cap;
  const float spf = static_cast<float>(dispSmp) / static_cast<float>(w);

  std::vector<std::pair<float, float>> pixels(static_cast<std::size_t>(w));
  for (int px = 0; px < w; ++px) {
    const auto iStart = static_cast<int>(static_cast<float>(px) * spf);
    const int iEnd =
        std::min(static_cast<int>(static_cast<float>(px + 1) * spf), dispSmp);
    float mn = 0.0f;
    float mx = 0.0f;
    for (int si = iStart; si < iEnd; ++si) {
      const float s =
          waveDisplay_.buf[static_cast<std::size_t>((startPos + si) % cap)];
      mn = std::min(mn, s);
      mx = std::max(mx, s);
    }
    pixels[static_cast<std::size_t>(px)] = {mn, mx};
  }

  envelopeCurveEditor.setRealtimePixels(std::move(pixels));
  envelopeCurveEditor.setUseRealtimeInput(true);
  envelopeCurveEditor.repaint();
}

void BoomBabyAudioProcessorEditor::visibilityChanged() {
  if (isVisible())
    // peer生成完了後に実行（visibilityChanged時点ではpeerが未完成の場合がある）
    juce::Timer::callAfterDelay(
        100, [safe = juce::Component::SafePointer<juce::Component>(this)] {
          if (safe != nullptr)
            safe->grabKeyboardFocus();
        });
}

void BoomBabyAudioProcessorEditor::paint(juce::Graphics &g) {
  g.fillAll(UIConstants::Colours::background);

  // 展開エリアの背景
  g.setColour(UIConstants::Colours::panelBg);
  g.fillRoundedRectangle(envelopeCurveEditor.getBounds().toFloat(), 6.0f);
}

void BoomBabyAudioProcessorEditor::resized() {
  auto area = getLocalBounds().reduced(UIConstants::panelPadding);

  // プリセットバー（最上部）
  presetBar.setBounds(area.removeFromTop(UIConstants::presetBarHeight));
  area.removeFromTop(UIConstants::panelGap);

  // 常時表示の展開エリア（下部）
  {
    auto expandArea = area.removeFromBottom(UIConstants::expandedAreaHeight);

    // 鍵盤行: 鍵盤自然幅で左寄せ、余白にマスターセクション
    auto keyboardRow = expandArea.removeFromBottom(UIConstants::keyboardHeight);
    const int kbWidth =
        juce::jmin(keyboardRow.getWidth(), keyboard.getPreferredWidth());
    keyboard.setBounds(keyboardRow.removeFromLeft(kbWidth));

    // マスターセクション（鍵盤の右余白）
    if (keyboardRow.getWidth() > 0) {
      constexpr int masterFaderW = 180;
      auto masterArea = keyboardRow.removeFromLeft(
          juce::jmin(keyboardRow.getWidth(), masterFaderW));
      masterSection.setBounds(masterArea);

      infoBox.setBounds(keyboardRow.reduced(6, 4));
    }

    envelopeCurveEditor.setBounds(expandArea);
    area.removeFromBottom(UIConstants::panelGap);
  }

  // 残りを3パネルで均等分割
  const int panelWidth = (area.getWidth() - UIConstants::panelGap * 2) / 3;

  subPanel.setBounds(area.removeFromLeft(panelWidth));
  area.removeFromLeft(UIConstants::panelGap);

  clickPanel.setBounds(area.removeFromLeft(panelWidth));
  area.removeFromLeft(UIConstants::panelGap);

  directPanel.setBounds(area);

  // SUB ノブをパネル内コンテンツエリアに常時配置
  {
    const auto b = subPanel.getBounds();
    constexpr int faderHandleWidth = 12;
    constexpr int contentLeft =
        UIConstants::panelPadding + UIConstants::meterWidth + faderHandleWidth;
    constexpr int contentTop =
        UIConstants::panelPadding + UIConstants::labelHeight;
    constexpr int contentBot =
        UIConstants::panelPadding + UIConstants::expandButtonHeight;
    juce::Rectangle contentArea{b.getX() + contentLeft, b.getY() + contentTop,
                                b.getWidth() - contentLeft -
                                    UIConstants::panelPadding,
                                b.getHeight() - contentTop - contentBot};
    // 底行: [Length ボックス | subUI.wave.combo]
    auto bottomRow = contentArea.removeFromBottom(22);
    contentArea.removeFromBottom(4); // ギャップ
    const int lengthPartW = bottomRow.getWidth() / 2;
    {
      auto lengthArea = bottomRow.removeFromLeft(lengthPartW);
      constexpr int labelW = 36;
      subUI.length.label.setBounds(lengthArea.removeFromLeft(labelW));
      subUI.length.slider.setBounds(lengthArea);
    }
    constexpr int waveLabelW = 36;
    subUI.wave.label.setBounds(bottomRow.removeFromLeft(waveLabelW));
    subUI.wave.combo.setBounds(bottomRow);
    layoutSubKnobsRow(contentArea);
    subUI.phase.layout(b);
  }

  // CLICK コンテンツをパネル内に常時配置
  {
    const auto b = clickPanel.getBounds();
    constexpr int faderHandleWidth = 12;
    constexpr int contentLeft =
        UIConstants::panelPadding + UIConstants::meterWidth + faderHandleWidth;
    constexpr int contentTop =
        UIConstants::panelPadding + UIConstants::labelHeight;
    constexpr int contentBot =
        UIConstants::panelPadding + UIConstants::expandButtonHeight;
    juce::Rectangle contentArea{b.getX() + contentLeft, b.getY() + contentTop,
                                b.getWidth() - contentLeft -
                                    UIConstants::panelPadding,
                                b.getHeight() - contentTop - contentBot};
    layoutClickParams(contentArea);
    clickUI.sample.start.layout(b);
  }

  // DIRECT コンテンツをパネル内に常時配置
  {
    const auto b = directPanel.getBounds();
    constexpr int faderHandleWidth = 12;
    constexpr int contentLeft =
        UIConstants::panelPadding + UIConstants::meterWidth + faderHandleWidth;
    constexpr int contentTop =
        UIConstants::panelPadding + UIConstants::labelHeight;
    constexpr int contentBot =
        UIConstants::panelPadding + UIConstants::expandButtonHeight;
    juce::Rectangle contentArea{b.getX() + contentLeft, b.getY() + contentTop,
                                b.getWidth() - contentLeft -
                                    UIConstants::panelPadding,
                                b.getHeight() - contentTop - contentBot};
    layoutDirectParams(contentArea);
    directUI.sample.start.layout(b);
  }
}
