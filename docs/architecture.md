# Source の構成

- `DSP/`：音を作る部分。オーディオスレッドで動くので、メモリ確保やロック待ちをしない。
- `GUI/`：画面。`PluginEditor` のメンバー関数を `SubParams.cpp` / `ClickParams.cpp` / `DirectParams.cpp` に分けている。
- `Tests/`：ユニットテスト（Catch2）。ファイルを足したら `CMakeLists.txt` の `BoomBabyTests` にも書く。

ファイルを足す・消す・役割を変えるときは、下の一覧も直す。

```text
.
├── DSP
│   ├── ChannelState.h         // チャンネルMute/Solo/レベル管理（ヘッダオンリー）
│   ├── ClickEngine.cpp        // Click DSP 実装（Noise/Sample モード、BPF1カスケード、HPF/LPF）
│   ├── ClickEngine.h          // Click DSP 宣言
│   ├── DirectEngine.cpp       // Direct DSP 実装（入力パススルー / サンプル再生）
│   ├── DirectEngine.h         // Direct DSP 宣言
│   ├── EnvelopeData.h         // エンベロープデータモデル（Catmull-Rom・ヘッダオンリー）
│   ├── EnvelopeLutManager.h   // LUTダブルバッファ管理（ヘッダオンリー、ロックフリー）
│   ├── LevelDetector.h        // ロックフリーピーク検出（ヘッダオンリー）
│   ├── SamplePlayer.cpp       // サンプル再生エンジン実装
│   ├── SamplePlayer.h         // サンプル再生エンジン宣言
│   ├── Saturator.h            // Drive + ClipType 共通 DSP ヘルパー（ヘッダオンリー、Sub/Click/Direct 共用）
│   ├── StartFade.h            // 途中から鳴らし始めるときの短いフェードイン（ヘッダオンリー、Sub/Click/Direct 共用）
│   ├── SubEngine.cpp          // Sub DSP 実装（Wavetable OSC、LUT 駆動）
│   ├── SubEngine.h            // Sub DSP 宣言
│   ├── SubOscillator.cpp      // Sub用Wavetable OSC実装
│   ├── SubOscillator.h        // Sub用Wavetable OSC宣言
│   └── TransientDetector.h    // トランジェント検出（ヘッダオンリー、Auto Trigger 用）
├── GUI
│   ├── ChannelFader.cpp       // チャンネルフェーダー実装（メーター＋フェーダー一体）
│   ├── ChannelFader.h         // チャンネルフェーダー宣言（Sub/Click/Direct 共通）
│   ├── ClickModeStateUtils.h  // Clickモード状態保存・復元ユーティリティ（ヘッダオンリー）
│   ├── ClickParams.cpp        // Click パネル UI セットアップ / レイアウト
│   ├── CustomSliderLAF.h      // ノブ描画LookAndFeel（グラデーション/値表示）+ CustomSlider（自然スクロール対応）
│   ├── DirectParams.cpp       // Direct パネル UI セットアップ / レイアウト
│   ├── EnvelopeCurveEditor.cpp // エンベロープカーブエディタ実装
│   ├── EnvelopeCurveEditor.h  // エンベロープカーブエディタ宣言
│   ├── InfoBox.cpp            // ホバー時の説明テキスト表示コンポーネント実装
│   ├── InfoBox.h              // InfoBox 宣言
│   ├── InfoBoxText.h          // InfoBox表示テキスト定数集約（InfoText 名前空間、ヘッダオンリー）
│   ├── InputCapture.h         // パススルーの入力から直近の 1 ノート分を切り出す（表示用、ヘッダオンリー）
│   ├── KeyboardComponent.cpp  // 鍵盤UI実装
│   ├── KeyboardComponent.h    // 鍵盤UI宣言
│   ├── LutBaker.h             // Sub波形 LUT ベイク処理（ヘッダオンリー）
│   ├── MasterFader.cpp        // マスターフェーダー実装（横向きフェーダー＋L/Rメーター）
│   ├── MasterFader.h          // マスターフェーダー宣言
│   ├── PanelComponent.cpp     // SUB/CLICK/DIRECT共通パネル実装
│   ├── PanelComponent.h       // 共通パネル宣言（ChannelFader・M/S ボタン）
│   ├── PhaseCancellation.h    // Sub と Direct の低音の打ち消しを調べる（表示用、ヘッダオンリー）
│   ├── PresetBar.h            // プリセットバー UI（[◀] 名前 [▶] [Save]、ヘッダオンリー）
│   ├── SampleChooserUtils.h   // サンプル選択ファイルチューザーユーティリティ（ヘッダオンリー）
│   ├── StartControl.h         // 開始位置のスライダー（パネルの見出し行の右側、3 チャンネル共通、ヘッダオンリー）
│   ├── SubParams.cpp          // Sub パネル UI セットアップ / レイアウト
│   ├── SubPreview.h           // Sub の波形プレビュー（表示用の SubEngine をオフラインで鳴らす、ヘッダオンリー）
│   ├── UIConstants.h          // UI定数集約（色・レイアウト寸法・LabelSelector・SlopeSelector 等）
│   └── WaveformUtils.h        // 波形プレビュー計算（DSP と同じ順でオーディオレート処理、Click/Direct 共通、ヘッダオンリー）
├── ParamIDs.h                 // APVTSパラメーターID定数集約（ヘッダオンリー）
├── PluginEditor.cpp
├── PluginEditor.h
├── PluginProcessor.cpp
├── PluginProcessor.h
├── PresetManager.cpp          // プリセット保存・読み込み・ナビゲーション・Factory展開
└── PresetManager.h            // PresetManager 宣言
```

## 波形表示

- Direct と Click（Sample モード）の波形は、`WaveformUtils.h` で実サンプルを DSP と同じ順（開始位置 → ピッチ → Drive → HPF → LPF → 安全用リミット）、同じサンプルレートで処理してから、ピクセルごとの min/max を取って描く。
- **min/max にフィルタを掛けない。** 実際の周波数とは関係のない処理になり、フィルタの効きも位相も正しく表示されない。
- `DirectEngine` / `ClickEngine` の `processFilterChain` を変えたら、`WaveformUtils::FilterChain` も合わせる。`Tests/TestWaveformUtils.cpp` で両者の一致を確かめている。
- Sub の波形は、`SubPreview` が表示用の `SubEngine` を再生中のエンジンと同じ設定で鳴らして作る。Sub の音に影響する設定を足したら、`SubEngine::Settings` にも足す（足さないと表示に反映されない）。
- パススルーの Direct は、`InputCapture` が入力からトリガー位置を 0ms として 1 ノート分を切り出し、同じように処理して描く。Decay の長さに届くか、次のトリガーが来た時点で表示が入れ替わる。トリガーがなければ何も描かない。
- Click の Noise モードは波形ではなく、振れ幅の目安を帯で描く。
- Direct / Click の Amp エンベロープは `EnvelopeCurveEditor` の描画時に掛ける。

## 打ち消しの表示

Sub と Direct の低音が打ち消し合っている場所を、波形の上に赤く重ねる（`PhaseCancellation.h`）。

- 150Hz 以下だけを使い、`g = 10*log10(合計のエネルギー / (Sub + Direct のエネルギー))` を時間ごとに求める。−2dB から赤くなり始め、−6dB で最も濃い。小さい音の部分は薄くする。
- エネルギーは解析信号（ヒルベルト変換）から求める。**波形の 2 乗を短い窓で平均する方法に変えない。** 窓が波の周期より短いと、低い音で誤って赤くなる。
- 表示用の波形（`SubPreview`、`SamplePreview`、`InputCapture`）に、フェーダーと Direct の Amp を掛けてから比べる。つまみを動かすと、鳴らし直さなくても表示が変わる。
- Direct がパススルーのときは、直近に鳴った 1 ノート（`InputCapture`）と比べる。一度鳴らすと表示される。
- Sub か Direct がミュート（またはほかのチャンネルのソロ）で鳴らないときは表示しない。
- しきい値を変えるときは、1 つの音だけに合わせず、低くて長い音・短い音・音程がずれた音で確かめる。

## 描画方針

- `paint()` による CPU 描画で実装する（`EnvelopeCurveEditor`、`CustomSliderLAF` など）。
- 描画が重くなったら、`PluginEditor` のコンストラクタで `openGLContext.attachTo(*this)` を呼べば、`paint()` のコードを変えずに GPU 描画へ切り替えられる。
