#pragma once

#include <array>
#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>
#include <memory>
#include <optional>

#include "PhaseCancellation.h"
#include "WaveformUtils.h"

class EnvelopeData;

/// Gain / Freq Envelope カーブエディタ
///
/// 波形プレビュー: 各チャンネルの DSP と同じ計算をした波形を描画
/// オーバーレイ: 編集中のエンベロープ（Gain / Freq / Saturate /
/// Mix）のカーブ＋制御点
class EnvelopeCurveEditor : public juce::Component {
public:
  EnvelopeCurveEditor(EnvelopeData &ampData, EnvelopeData &freqData,
                      EnvelopeData &distData, EnvelopeData &mixData,
                      EnvelopeData &clickAmpData, EnvelopeData &directAmpData);
  ~EnvelopeCurveEditor()
      override; ///< 定義は .cpp 内（PointValueEditor が完全型後）

  void paint(juce::Graphics &g) override;

  /// 編集対象のエンベロープを切り替え（Amp / Freq / Saturate / Mix / Click
  /// Amp）
  enum class EditTarget { amp, freq, saturate, mix, clickAmp, directAmp, none };
  void setEditTarget(EditTarget target);

  /// Sub の波形（SubPreview の計算結果）を設定。
  /// repaint は呼び出し元が責任を持つ
  void setSubWave(std::shared_ptr<const WaveformUtils::RenderedWave> wave);

  /// Sub と Direct の低音が打ち消し合っている場所を設定（nullptr = 表示なし）。
  /// repaint は呼び出し元が責任を持つ
  void setCancellation(std::shared_ptr<const PhaseCancellation::Map> map);

  /// 区間 [startSec, endSec] の {min, max} を返す関数
  using WaveRangeFn = std::function<std::pair<float, float>(float, float)>;

  /// Direct チャンネル波形オーバーレイ用プロバイダーを設定。
  /// fn(startSec, endSec) → その区間の波形の {min, max} を返すラムダ。
  /// nullptr を渡すとオーバーレイを無効化。
  void setDirectProvider(WaveRangeFn fn);

  /// リアルタイム入力波形データを設定（Direct パススルーモード用、UI
  /// スレッドから呼ぶ） pixels: コンポーネント幅分の {min, max} ペア配列。
  void setRealtimePixels(std::vector<std::pair<float, float>> pixels);
  /// リアルタイム入力波形表示モード切り替え（true: 入力波形 / false:
  /// サンプルプレビュー）
  void setUseRealtimeInput(bool use) noexcept;

  /// Click 波形オーバーレイ用プロバイダーを設定。
  /// fn(startSec, endSec) → その区間の波形の {min, max} を返すラムダ。
  /// nullptr を渡すとオーバーレイを無効化。
  void setClickPreviewProvider(WaveRangeFn fn);

  /// Click Sample Decay 期間を設定（5msフェードアウトの基準）
  void setClickDecayMs(float ms);

  /// Noise モード用: fn(timeSec) → 振幅 0〜1 を返す。±env の帯として描画。
  void setClickNoiseEnvProvider(std::function<float(float)> fn);

  /// エンベロープの表示期間（ms）を設定
  void setDisplayDurationMs(float ms);
  float getDisplayDurationMs() const { return displayDurationMs; }

  /// チャンネル識別子（ミュート/ソロ用、将来のチャンネル追加にも対応）
  enum class Channel { sub, click, direct };
  void setChannelMuted(Channel ch, bool muted);
  void setChannelSoloed(Channel ch, bool soloed);

  /// ポイント変更時コールバック（LUT ベイク等に使用）
  void setOnChange(std::function<void()> cb);

  /// 編集対象が切り替わった時のコールバック（外部UI同期用）
  void setOnEditTargetChanged(std::function<void(EditTarget)> cb);

  /// Length ボックス変更時コールバック（全 LUT 再ベイク用）

  // ── マウス操作 ──
  void mouseDoubleClick(const juce::MouseEvent &e) override;
  void mouseDown(const juce::MouseEvent &e) override;
  void mouseDrag(const juce::MouseEvent &e) override;
  void mouseUp(const juce::MouseEvent &e) override;
  void mouseMove(const juce::MouseEvent &e) override;
  void mouseExit(const juce::MouseEvent &e) override;

  /// 右クリックメニュー（Edit Value / Set Position / Reset）
  void showPointContextMenu(int pointIndex, juce::Point<int> screenPos);
  void startPointValueEdit(int pointIndex);
  void startPointTimeEdit(int pointIndex);
  std::optional<juce::Rectangle<int>> makeEditorBounds(int pointIndex);
  juce::String pointValueToDisplayString(float value) const;
  std::optional<float>
  parseDisplayStringToValue(const juce::String &text) const;

  static constexpr float pointHitRadius = 8.0f;
  static constexpr float timelineHeight = 30.0f;

private:
  // ── 座標変換ヘルパー群（nested struct: outer class の private
  // に直接アクセス可能） ──
  struct CoordMapper {
    float durationMs;
    float w;
    float plotH; ///< getHeight() - timelineHeight
    EditTarget editTarget;
    float timeMsToX(float timeMs) const noexcept;
    float valueToY(float value) const noexcept;
    float xToTimeMs(float x) const noexcept;
    float yToValue(float y) const noexcept;
  };
  CoordMapper makeCoords() const noexcept;

  /// ピクセル x の位置の打ち消しの強さ（0〜1）
  float cancellationAt(const CoordMapper &c, float x) const;
  /// 操作できるものがない位置の InfoBox 表示（打ち消しの上なら説明を出す）
  void updateBackgroundInfo(const CoordMapper &c, float x);

  // ── ヒットテスト群 ──
  struct HitTester {
    /// ピクセル空間でのポイントヒット判定（-1: なし）
    static int findPoint(const EnvelopeCurveEditor &e, const CoordMapper &c,
                         float px, float py);
    /// Shift+クリック用: 最近傍セグメント（-1: なし）
    static int findSegment(const EnvelopeCurveEditor &e, const CoordMapper &c,
                           float px, float py);
  };

  // ── paint() 分割ヘルパー群 ──
  struct PaintHelper {
    static void waveform(const EnvelopeCurveEditor &e, juce::Graphics &g,
                         const CoordMapper &c, float centreY);
    static void clickNoiseBand(const EnvelopeCurveEditor &e, juce::Graphics &g,
                               const CoordMapper &c, float centreY);
    static void clickSampleWave(const EnvelopeCurveEditor &e, juce::Graphics &g,
                                const CoordMapper &c, float centreY);
    static void directWaveform(const EnvelopeCurveEditor &e, juce::Graphics &g,
                               const CoordMapper &c, float centreY);
    static void cancellation(const EnvelopeCurveEditor &e, juce::Graphics &g,
                             const CoordMapper &c);
    static void envelopeOverlay(const EnvelopeCurveEditor &e, juce::Graphics &g,
                                const CoordMapper &c);
    static void timeline(juce::Graphics &g, const CoordMapper &c, float totalH);
    /// ホバー / ドラッグ中ポイントの値ツールチップを描画
    static void pointTooltip(const EnvelopeCurveEditor &e, juce::Graphics &g,
                             const CoordMapper &c);
    /// fillPath / topLine / botLine を構築する共通ループ
    template <typename GetSample, typename GetAmpMul>
    static void buildStereoWavePaths(juce::Path &fillPath, juce::Path &topLine,
                                     juce::Path &botLine, const CoordMapper &c,
                                     float centreY, GetSample getSample,
                                     GetAmpMul getAmpMul);
  };

  // [0]=amp, [1]=freq, [2]=dist, [3]=mix, [4]=clickAmp, [5]=directAmp
  std::array<EnvelopeData *, 6> envDatas_;
  EnvelopeData *editEnvData; // 編集中のエンベロープ

  EditTarget editTarget = EditTarget::amp;
  float displayDurationMs = 300.0f;

  // ── Sub 波形プレビュー ──
  std::shared_ptr<const WaveformUtils::RenderedWave> subWave_;

  // ── Sub と Direct の打ち消し ──
  std::shared_ptr<const PhaseCancellation::Map> cancellation_;

  struct DragState {
    int pointIndex{-1};
    int curveSegment{-1};
    float startY{0.0f};
    float startVal{0.0f};
  };
  DragState drag_;

  std::function<void()> onChange;
  std::function<void(EditTarget)> onEditTargetChanged;

  // ── Click プレビュー状態 ──
  struct ClickPreview {
    WaveRangeFn sampleFn;
    float decayMs = 300.0f;
    std::function<float(float)> noiseEnvFn;
  };
  ClickPreview clickPreview_;

  // ── Direct プレビュー状態 ──
  struct DirectPreview {
    WaveRangeFn fn;
    std::vector<std::pair<float, float>>
        realtimePixels; ///< リアルタイム per-pixel {min,max}
    bool useRealtime = false;
  };
  DirectPreview directPreview_;

  int hoverPointIndex_{
      -1}; ///< mouseMove で検出したホバー中ポイント（-1: なし）

  // ── チャンネル表示状態（ミュート/ソロ） ──
  struct ChannelVisibility {
    bool subMuted = false;
    bool clickMuted = false;
    bool directMuted = false;
    bool subSoloed = false;
    bool clickSoloed = false;
    bool directSoloed = false;

    bool anySolo() const noexcept {
      return subSoloed || clickSoloed || directSoloed;
    }
    bool sub() const noexcept { return !subMuted && (!anySolo() || subSoloed); }
    bool click() const noexcept {
      return !clickMuted && (!anySolo() || clickSoloed);
    }
    bool direct() const noexcept {
      return !directMuted && (!anySolo() || directSoloed);
    }
  };
  ChannelVisibility channelVis_;

  struct PointValueEditor;
  std::unique_ptr<PointValueEditor> pointValueEditor_;

  JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(EnvelopeCurveEditor)
};
