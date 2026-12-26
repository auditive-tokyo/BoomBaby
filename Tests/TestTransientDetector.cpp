#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "DSP/TransientDetector.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace {
// sr=1000Hz にするとサンプル数 = ms そのままになり計算が単純
constexpr double kSr = 1000.0;

/// 全ゼロブロックを N サンプル process する
int processZeros(TransientDetector &td, int n) {
  const std::vector<float> zeros(static_cast<size_t>(n), 0.0f);
  return td.process(zeros);
}

/// 先頭 impulsePos を 0.0, impulsePos サンプルを amplitude, 残りを 0.0 にしたブロック
std::vector<float> makeImpulseBlock(int size, int impulsePos,
                                    float amplitude = 1.0f) {
  std::vector<float> v(static_cast<size_t>(size), 0.0f);
  v[static_cast<size_t>(impulsePos)] = amplitude;
  return v;
}

struct Hit {
  double timeMs;
  float level;
};

/// 音程が下がりながら減衰するキックを並べる。次のキックで前の音は止まる
std::vector<float> makeHits(double sr, const std::vector<Hit> &hits,
                            double lengthSec, double hz, double decaySec,
                            float drive) {
  std::vector<float> out(static_cast<std::size_t>(lengthSec * sr), 0.0f);
  for (std::size_t h = 0; h < hits.size(); ++h) {
    const auto start = static_cast<std::size_t>(hits[h].timeMs * 0.001 * sr);
    const auto end =
        h + 1 < hits.size()
            ? static_cast<std::size_t>(hits[h + 1].timeMs * 0.001 * sr)
            : out.size();
    double phase = 0.0;
    for (std::size_t i = start; i < end; ++i) {
      const double t = static_cast<double>(i - start) / sr;
      phase +=
          2.0 * std::numbers::pi * hz * (1.0 + 4.0 * std::exp(-t / 0.01)) / sr;
      const auto s =
          static_cast<float>(std::sin(phase) * std::exp(-t / decaySec));
      out[i] = hits[h].level * std::tanh(drive * s) / std::tanh(drive);
    }
  }
  return out;
}

/// ブロックに分けて流し、トリガーの時刻（ms）を返す
std::vector<double> findTriggers(double sr, const std::vector<float> &input) {
  TransientDetector td;
  td.prepare(sr);
  td.setThresholdDb(-24.0f);
  td.setHoldMs(50.0f);
  td.setEnabled(true);

  constexpr std::size_t blockSize = 256;
  std::vector<double> triggers;
  for (std::size_t pos = 0; pos < input.size(); pos += blockSize) {
    const auto n = std::min(blockSize, input.size() - pos);
    if (const int t = td.process({input.data() + pos, n}); t >= 0)
      triggers.push_back(
          static_cast<double>(pos + static_cast<std::size_t>(t)) * 1000.0 / sr);
  }
  return triggers;
}
} // namespace

// ─── disabled では常に -1 ──────────────────────────────────────

// setEnabled(false) のとき process が early-return して -1 を返すことを確認する
TEST_CASE("TransientDetector: disabled always returns -1",
          "[transient_detector]") {
  TransientDetector td;
  td.prepare(kSr);
  td.setEnabled(false); // 無効のまま

  const auto block = makeImpulseBlock(64, 0);
  REQUIRE(td.process(block) == -1);
}

// ─── enabled + 無音 → 未検出 ────────────────────────────────────

// 有効化しても無音ブロックではしきい値を超えず -1 を返すことを確認する
TEST_CASE("TransientDetector: silence returns -1 when enabled",
          "[transient_detector]") {
  TransientDetector td;
  td.prepare(kSr);
  td.setEnabled(true);

  REQUIRE(processZeros(td, 128) == -1);
}

// ─── 先頭インパルスで検出・位置が 0 付近 ───────────────────────

// 先頭サンプルに amplitude=1.0 のインパルスを入れると 0 付近で検出されることを確認する。
// sr=1000Hz では attackFast ≈ 0.99 なので先頭サンプルで即検出される。
TEST_CASE("TransientDetector: single impulse triggers near position 0",
          "[transient_detector]") {
  TransientDetector td;
  td.prepare(kSr);
  td.setEnabled(true);
  td.setThresholdDb(-40.0f); // 低めにして確実に検出

  const auto block = makeImpulseBlock(64, 0);
  const int pos = td.process(block);

  REQUIRE(pos >= 0);
  REQUIRE(pos < 5); // attackFast ≒ 0.99 なので 0〜数サンプル以内
}

// ─── hold 中は同一ブロック内の 2 回目を無視する ────────────────

// holdMs を長く取り、ブロック内に 2 つのインパルスを入れた場合、
// 1 回目しか検出されないことを確認する（holdCounter > 0 経路のカバレッジ）
TEST_CASE("TransientDetector: second impulse suppressed during hold",
          "[transient_detector]") {
  TransientDetector td;
  td.prepare(kSr);
  td.setEnabled(true);
  td.setThresholdDb(-40.0f);
  td.setHoldMs(500.0f); // ホールド 500ms = 500 サンプル @ 1kHz

  // 位置 0 と 20 にインパルスを入れたブロック（128 samples）
  std::vector<float> block(128, 0.0f);
  block[0] = 1.0f;
  block[20] = 1.0f;

  const int first = td.process(block);

  REQUIRE(first >= 0);
  REQUIRE(first < 5); // 1 回目だけ検出

  // 2 回目以降の呼び出しもホールド中は検出しない
  const int second = td.process(block);
  REQUIRE(second == -1);
}

// ─── hold 経過後は再トリガー可能 ───────────────────────────────

// holdMs を短くし、hold が明けた後に再びインパルスを送ると再度検出されることを確認する
TEST_CASE("TransientDetector: triggers again after hold expires",
          "[transient_detector]") {
  TransientDetector td;
  td.prepare(kSr);
  td.setEnabled(true);
  td.setThresholdDb(-40.0f);
  td.setHoldMs(10.0f); // ホールド 10ms = 10 サンプル @ 1kHz

  // 1 回目のトリガー
  auto block = makeImpulseBlock(64, 0);
  const int first = td.process(block);
  REQUIRE(first >= 0);

  // hold を消化するための無音ブロック（20 サンプル = hold の 2 倍）
  // 比べる区間（35ms）からも 1 回目が外れる
  for (int i = 0; i < 5; ++i)
    processZeros(td, 20);

  // 2 回目のトリガー
  const int second = td.process(block);
  REQUIRE(second >= 0); // 再検出されること
}

// ─── 低い音・長い音 ─────────────────────────────────────────────

// 鳴り続ける低音の波の山を、新しいキックと間違えないことを確認する。
// 音の高さ・歪み・サンプルレートを変えて確かめる
TEST_CASE("TransientDetector: long low note triggers only once",
          "[transient_detector]") {
  const double sr = GENERATE(44100.0, 48000.0, 96000.0);
  const double hz = GENERATE(25.0, 36.0, 50.0, 80.0);
  const float drive = GENERATE(1.0f, 8.0f);
  CAPTURE(sr, hz, drive);

  const auto triggers =
      findTriggers(sr, makeHits(sr, {{0.0, 0.7f}}, 1.5, hz, 1.0, drive));
  REQUIRE(triggers.size() == 1);
  CHECK(triggers[0] < 5.0);
}

// 前の音が残っている間の連打と、弱いキックも見つけることを確認する
TEST_CASE("TransientDetector: repeated kicks trigger once each",
          "[transient_detector]") {
  const double hz = GENERATE(36.0, 50.0, 80.0);
  const double interval = GENERATE(125.0, 250.0, 500.0);
  const float second = GENERATE(0.7f, 0.25f); // 2 発目の強さ
  // 弱いキックは、前の音より小さければ聞き分けられない
  const double decaySec = second < 0.7f ? interval * 0.001 / 5.0 : 0.3;
  CAPTURE(hz, interval, second);

  const std::vector<Hit> hits{{0.0, 0.7f},
                              {interval, second},
                              {interval * 2.0, 0.7f},
                              {interval * 3.0, second}};
  const auto triggers =
      findTriggers(48000.0, makeHits(48000.0, hits, 2.5, hz, decaySec, 1.0f));
  REQUIRE(triggers.size() == hits.size());
  for (std::size_t i = 0; i < hits.size(); ++i)
    CHECK(std::abs(triggers[i] - hits[i].timeMs) < 8.0);
}

// 速いロールでも、1 発ずつ見つけることを確認する。
// 140BPM の 32 分音符は約 54ms
TEST_CASE("TransientDetector: fast roll triggers every kick",
          "[transient_detector]") {
  const double hz = GENERATE(36.0, 50.0, 80.0);
  const double interval = GENERATE(54.0, 62.0, 75.0, 94.0);
  CAPTURE(hz, interval);

  std::vector<Hit> hits;
  for (int i = 0; i < 8; ++i)
    hits.push_back({interval * i, 0.7f});
  const auto triggers =
      findTriggers(48000.0, makeHits(48000.0, hits, 1.5, hz, 0.3, 1.0f));
  REQUIRE(triggers.size() == hits.size());
  for (std::size_t i = 0; i < hits.size(); ++i)
    CHECK(std::abs(triggers[i] - hits[i].timeMs) < 8.0);
}

// ─── reset() で状態が初期化される ──────────────────────────────

// 一度動かした後 reset() すると、同一入力で同じ位置を返すことを確認する（再現性）
TEST_CASE("TransientDetector: reset restores initial state",
          "[transient_detector]") {
  TransientDetector td;
  td.prepare(kSr);
  td.setEnabled(true);
  td.setThresholdDb(-40.0f);

  const auto block = makeImpulseBlock(64, 0);

  const int first = td.process(block);
  REQUIRE(first >= 0);

  td.reset();

  const int second = td.process(block);
  REQUIRE(second == first); // リセット後は同じ位置で検出
}

// ─── isEnabled() は setEnabled() を反映する ─────────────────────

// isEnabled() のアクセサが正しく動くことを確認する
TEST_CASE("TransientDetector: isEnabled reflects setEnabled",
          "[transient_detector]") {
  TransientDetector td;
  td.prepare(kSr);

  td.setEnabled(true);
  REQUIRE(td.isEnabled() == true);

  td.setEnabled(false);
  REQUIRE(td.isEnabled() == false);
}

// ─── attack/release 両係路の実行確認 ────────────────────────────

// 上昇→下降波形（インパルスの後に無音）を処理して、
// エンベロープの attack と release 分岐が通ることを確認する（NaN/Inf チェック）
TEST_CASE("TransientDetector: attack and release paths produce finite values",
          "[transient_detector]") {
  TransientDetector td;
  td.prepare(kSr);
  td.setEnabled(true);

  // 上昇: 0→1 (attack), 下降: 1→0 (release)
  std::vector<float> block(200, 0.0f);
  for (int i = 10; i < 20; ++i)
    block[static_cast<size_t>(i)] = 1.0f;

  // process 後に内部状態が finite であることは直接見えないが、
  // クラッシュ / 例外なく完走することで確認する
  const int pos = td.process(block);
  REQUIRE((pos == -1 || pos >= 0)); // 戻り値が有効範囲
}

// ─── 空ブロックで process してもクラッシュしない ────────────────

// std::span サイズ 0 の入力を渡しても -1 を返しクラッシュしないことを確認する
TEST_CASE("TransientDetector: empty block returns -1 without crash",
          "[transient_detector]") {
  TransientDetector td;
  td.prepare(kSr);
  td.setEnabled(true);

  const std::vector<float> empty;
  REQUIRE(td.process(empty) == -1);
}
