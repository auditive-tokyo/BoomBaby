#pragma once

#include "DSP/EnvelopeData.h"
#include "GUI/CustomSliderLAF.h"
#include "GUI/EnvelopeCurveEditor.h"
#include "GUI/InfoBox.h"
#include "GUI/KeyboardComponent.h"
#include "GUI/MasterFader.h"
#include "GUI/PanelComponent.h"
#include "GUI/PhaseCancellation.h"
#include "GUI/PresetBar.h"
#include "GUI/StartControl.h"
#include "GUI/SubPreview.h"
#include "GUI/WaveformUtils.h"
#include "PluginProcessor.h"

#include <array>
#include <utility>
#include <vector>

/// Parameter undo スナップショット型（パラメータ ID, 正規化値）
using ParamSnapshot = std::vector<std::pair<juce::String, float>>;

/// SUB展開パネル: 波形選択（プルダウン）用 LAF
struct DarkComboLAF : public juce::LookAndFeel_V4 {
  DarkComboLAF() {
    setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xFF333333));
    setColour(juce::ComboBox::textColourId, juce::Colour(0xFFDDDDDD));
    setColour(juce::ComboBox::outlineColourId,
              juce::Colours::white.withAlpha(0.20f));
    setColour(juce::ComboBox::arrowColourId, juce::Colour(0xFFBBBBBB));
    setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xFF2A2A2A));
    setColour(juce::PopupMenu::textColourId, juce::Colour(0xFFDDDDDD));
    setColour(juce::PopupMenu::highlightedBackgroundColourId,
              juce::Colour(0xFF00AAFF).withAlpha(0.6f));
    setColour(juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
  }
  juce::Font getComboBoxFont(juce::ComboBox &) override {
    return juce::Font(juce::FontOptions(UIConstants::fontSizeMedium));
  }
  juce::Font getPopupMenuFont() override {
    return juce::Font(juce::FontOptions(UIConstants::fontSizeMedium));
  }
};

class BoomBabyAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                           private juce::Timer {
public:
  explicit BoomBabyAudioProcessorEditor(BoomBabyAudioProcessor &);
  ~BoomBabyAudioProcessorEditor() override;

  void paint(juce::Graphics &) override;
  void resized() override;
  void visibilityChanged() override;
  void mouseDown(const juce::MouseEvent &e) override;
  bool keyPressed(const juce::KeyPress &key) override;

private:
  void onEnvelopeChanged();

  // ── 入力波形リアルタイム表示（30fps Timer）──
  void timerCallback() override;
  static constexpr int kWaveDisplayCapacity = 192000; // ~1sec @ 192kHz
  struct WaveDisplayState {
    std::vector<float> buf; // Drive / HPF / LPF 適用済みのモノ入力
    WaveformUtils::FilterChain chain;
    int pos = 0;    // 次の書き込み位置
    int filled = 0; // 実際に充填されたサンプル数
    int lastSeenStateVersion = 0; // DAW Undo/Redo 検出用
  };
  WaveDisplayState waveDisplay_;

  // ── コンストラクター分割ヘルパー ──
  void setupPanelRouting(BoomBabyAudioProcessor &p);
  void setupEnvelopeCurveEditor();
  void switchEditTarget(EnvelopeCurveEditor::EditTarget t);
  void setupClickParams();
  void layoutClickParams(juce::Rectangle<int> area);
  void setupDirectParams();
  void layoutDirectParams(juce::Rectangle<int> area);
  void onDirectModeChanged();
  void onSampleFileChosen(const juce::File &file);
  void refreshDirectProvider();
  /// Direct のサンプルを現在の設定で処理した波形（サンプルがなければ nullptr）
  std::shared_ptr<const WaveformUtils::RenderedWave> directSampleWave();
  /// Sub と Direct の打ち消しの表示を、現在の設定に合わせる
  void refreshCancellation();
  /// プレビュー計算に使うサンプルレート（未確定時は 44.1kHz）
  double previewSampleRate() const;
  void onClickSampleFileChosen(const juce::File &file);
  void refreshClickSampleProvider();
  void applyClickMode(int modeId);
  void updateDisplayDuration();
  void setupLengthBox();
  void setupWaveShapeCombo();
  void layoutSubKnobsRow(juce::Rectangle<int> knobRow);
  void setupSubKnobsRow();

  /// APVTS パラメータ同期ヘルパー（UI → APVTS）
  void syncParam(const char *id, float value, bool silent = false);
  /// ノブ onValueChange から呼び出し: 保留中の Envelope Undo フレームを確定
  void pushEnvUndoIfPending();
  /// APVTS 値から UI ウィジェットを復元（エディタ構築時＋状態復元時）
  void syncUIFromState();
  /// APVTS
  /// 値をポーリングし変更があったウィジェットをサイレント更新（timerCallback
  /// 用）
  void pollUIFromAPVTS();
  /// エンベロープデータを APVTS ValueTree に書き出し
  void saveEnvelopesToState();
  /// APVTS ValueTree からエンベロープデータを読み込み＋LUT 再ベイク
  void loadEnvelopesFromState();

  PanelComponent subPanel{"SUB", UIConstants::Colours::subArc};
  PanelComponent clickPanel{"CLICK", UIConstants::Colours::clickArc};
  PanelComponent directPanel{"DIRECT", UIConstants::Colours::directArc};

  // ── 共有展開エリア（常時表示） ──
  BoomBabyAudioProcessor &processorRef;
  KeyboardComponent keyboard;
  PresetBar presetBar;
  struct EnvelopeDatas {
    EnvelopeData amp;
    EnvelopeData freq;
    EnvelopeData dist;
    EnvelopeData mix;
    EnvelopeData clickAmp;
    EnvelopeData directAmp;
  };
  EnvelopeDatas envDatas;
  EnvelopeCurveEditor envelopeCurveEditor{
      envDatas.amp, envDatas.freq,     envDatas.dist,
      envDatas.mix, envDatas.clickAmp, envDatas.directAmp};

  // ── エンベロープ編集 Undo/Redo スタック ──
  struct EnvEditMouseListener : juce::MouseListener {
    std::function<void()> onMouseDown;
    void mouseDown(const juce::MouseEvent &) override {
      if (onMouseDown)
        onMouseDown();
    }
  };
  struct EnvUndoState {
    // エンベロープ編集とパラメータ編集を時系列順に1つのスタックで管理する。
    // Cmd+Z 時にトップフレームの種類に応じてスナップショットから復元する。
    enum class FrameType { Envelope, Parameter };
    struct Frame {
      FrameType type;
      EnvelopeDatas snapshot;      // Envelope フレームのみ有効
      ParamSnapshot paramSnapshot; // Parameter フレームのみ有効
    };
    EnvEditMouseListener listener;
    std::vector<Frame> undoStack;
    std::vector<Frame> redoStack;
    EnvelopeDatas pendingPreEdit;
    bool hasPending = false;
  };
  EnvUndoState envUndo_;
  static constexpr int kMaxEnvUndoSteps = 100;

  // ── マスターセクション（鍵盤右余白エリア） ──
  MasterFader masterSection;
  InfoBox infoBox;

  // ── SUB展開パネル: LAF（subUI より先に宣言し、後に破棄されるようにする） ──
  ColouredSliderLAF subKnobLAF{UIConstants::Colours::subArc,
                               UIConstants::Colours::subThumb};
  // ── SUB展開パネル: 波形選択（プルダウン）用 LAF ──
  DarkComboLAF darkComboLAF;
  // ── SUB展開パネル: Oscノブ行 / 波形選択 / Length（まとめて管理） ──
  struct SubUI {
    SubPreview preview;
    std::array<CustomSlider, 8> knobs;
    std::array<juce::Label, 8> knobLabels;
    UIConstants::LabelSelector saturateClipType{{"Soft", "Hard", "Tube"},
                                                UIConstants::Colours::subArc};
    struct {
      juce::Label label;
      juce::ComboBox combo;
    } wave;
    struct {
      juce::Label label;
      CustomSlider slider;
    } length;
    StartControl phase; ///< 開始位相
  };
  SubUI subUI;

  // ── Sub と Direct の打ち消し表示 ──
  PhaseCancellation::Preview cancellationPreview_;

  // ── CLICK展開パネル: LAF（clickUI のスライダーより先に宣言） ──
  ColouredSliderLAF clickKnobLAF{UIConstants::Colours::clickArc,
                                 UIConstants::Colours::clickThumb};
  // ── DIRECT展開パネル: LAF（directUI のスライダーより先に宣言） ──
  ColouredSliderLAF directKnobLAF{UIConstants::Colours::directArc,
                                  UIConstants::Colours::directThumb};
  // ── CLICK展開パネル ──
  struct ClickUI {
    enum class Mode { Noise = 1, Sample };
    struct KnobUI {
      juce::Label label;
      CustomSlider slider;
    };
    /// Drive + ClipType 共通モジュール（Sub / Direct でも再利用可）
    struct SaturatorUI {
      UIConstants::LabelSelector
          clipType; ///< Soft/Hard/Tube セレクター（ノブ上部ラベルを兼ねる）
      CustomSlider driveSlider;
    };
    struct Bpf1Band {
      UIConstants::SlopeSelector slopeSelector{"BP"};
      CustomSlider freqSlider;
      juce::Label qLabel;
      CustomSlider qSlider;
    };
    struct FilterBand {
      UIConstants::SlopeSelector slope;
      CustomSlider slider;
      juce::Label qLabel;
      CustomSlider qSlider;
      explicit FilterBand(const char *tag) : slope{tag} {}
    };
    struct NoiseUI {
      juce::Label decayLabel;
      CustomSlider decaySlider;
      Bpf1Band bpf1; ///< BP Slope / Q
      SaturatorUI saturator;
    };
    struct SampleUI {
      UIConstants::SampleDropButton loadButton{"Drop or Click to Load"};
      juce::String loadedFilePath;
      std::unique_ptr<juce::FileChooser> fileChooser;
      WaveformUtils::SamplePreview preview;
      StartControl start; ///< サンプルの開始位置
      KnobUI pitch;
      KnobUI amp; ///< 0〜200% 振幅スケーラー（Sub の Amp と同等）
      KnobUI decay; ///< Noiseモードの Decay と完全別管理（初期値 = Sub length）
    };

    /// モード毎に独立保存されるパラメーター状態
    struct ModeState {
      double hpfFreq = 20.0; // Hz (20=bypass)
      double hpfQ = 0.71;
      int hpfSlope = 12;        // 12/24/48
      double lpfFreq = 20000.0; // Hz (20000=bypass)
      double lpfQ = 0.71;
      int lpfSlope = 12;
      double drive = 0.0; // dB
      int clipType = 0;   // 0=Soft,1=Hard,2=Tube
    };

    juce::Label modeLabel;
    juce::ComboBox modeCombo;
    NoiseUI noise;
    FilterBand hpf{"HP"};
    FilterBand lpf{"LP"};
    SampleUI sample;
    ModeState noiseState;  ///< Noise モード保存値
    ModeState sampleState; ///< Sample モード保存値
    std::function<float(float)> noiseProvider;
    /// Noise → repaint, Sample → refreshClickSampleProvider
    std::function<void()> repaintOrRefreshFn;
    void setModeVisible(bool isSample);
  };
  ClickUI clickUI;

  // ── DIRECTパネル ──
  struct DirectUI {
    enum class Mode { Direct = 1, Sample };
    juce::Label modeLabel;    // 1
    juce::ComboBox modeCombo; // 2
    // ① サンプル関連をまとめて 1 フィールドへ
    struct SampleData {
      UIConstants::SampleDropButton loadButton{"Drop or Click to Load"};
      juce::String loadedFilePath;
      std::unique_ptr<juce::FileChooser> fileChooser;
      WaveformUtils::SamplePreview preview;
      StartControl start; ///< サンプルの開始位置
    };
    SampleData sample; // 3
    // ── 上段ノブ ──
    struct KnobUI {
      juce::Label label;
      CustomSlider slider;
    };
    /// Drive + ClipType モジュール（ClickUI::SaturatorUI と同形）
    struct SaturatorUI {
      UIConstants::LabelSelector clipType{{"Soft", "Hard", "Tube"},
                                          UIConstants::Colours::directArc};
      CustomSlider driveSlider;
    };
    KnobUI pitch;          // 4
    KnobUI amp;            ///< 0〜200% 振幅スケーラー // 5
    SaturatorUI saturator; // 6
    KnobUI decay;          // 7
    KnobUI threshold; ///< パススルーモード時に Pitch 位置へ表示 // 8
    // ② Hold をまとめて 1 フィールドへ
    struct HoldUI {
      juce::Label label;
      CustomSlider slider;
    };
    HoldUI hold; // 9
    // ③ フィルターバンドをまとめて HPF / LPF へ
    struct FilterBand {
      UIConstants::SlopeSelector slope;
      CustomSlider slider;
      juce::Label qLabel;
      CustomSlider qSlider;
      explicit FilterBand(const char *tag)
          : slope{tag, UIConstants::Colours::directArc} {}
    };
    FilterBand hpf{"HP"}; // 11
    FilterBand lpf{"LP"}; // 12
    // 合計: 12 フィールド（旧: 23）
    void applyPassthroughVisibility(bool isPassthrough);
  };
  DirectUI directUI;

  // ── ツールチップ（Gainノブの無効時などに使用） ──
  juce::TooltipWindow tooltipWindow{this, 500};
  JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BoomBabyAudioProcessorEditor)
};
