#pragma once

#include <functional>
#include <juce_audio_processors/juce_audio_processors.h>

/// .bbpreset フォルダ形式のプリセット保存 / 読み込み / ナビゲーション。
class PresetManager {
public:
  explicit PresetManager(juce::AudioProcessorValueTreeState &apvts);

  // ── ディレクトリ ──
  juce::File getPresetsDirectory() const;
  juce::File getFactoryDirectory() const;

  // ── 保存 / 読み込み ──
  bool savePreset(const juce::String &name);
  bool loadPreset(const juce::File &presetFolder);
  /// プラグインを新しく挿したときの音（内蔵の "sub osc only"）を読み込む。
  /// ディスク上のプリセットには依存しない
  void loadStartupPreset();

  // ── ナビゲーション ──
  void loadNextPreset();
  void loadPreviousPreset();

  // ── 一覧 ──
  juce::Array<juce::File> getFactoryPresets() const;
  juce::Array<juce::File> getUserPresets() const;

  // ── 現在のプリセット名 ──
  const juce::String &getCurrentPresetName() const noexcept {
    return currentPresetName_;
  }
  void setCurrentPresetName(const juce::String &name) {
    currentPresetName_ = name;
  }

  void setOnStateReplaced(std::function<void()> cb) {
    onStateReplaced_ = std::move(cb);
  }

private:
  juce::AudioProcessorValueTreeState &apvts_;
  juce::String currentPresetName_{"Init"};
  std::function<void()> onStateReplaced_;

  void applyPresetState(const juce::ValueTree &state, const juce::String &name);
  juce::Array<juce::File> getAllPresetFolders() const;
  void ensureDirectoryExists() const;
  void expandFactoryPresets() const;
};
