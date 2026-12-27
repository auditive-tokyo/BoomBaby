#include "PresetManager.h"
#include "BinaryData.h"

// ─────────────────────────────────────────────────────────────────
// ctor
// ─────────────────────────────────────────────────────────────────
PresetManager::PresetManager(juce::AudioProcessorValueTreeState &apvts)
    : apvts_(apvts) {
  ensureDirectoryExists();

  // Factory プリセット展開（バージョン不一致 or 未展開時のみ）
  auto factoryDir = getFactoryDirectory();
  auto versionFile = factoryDir.getChildFile(".version");
  const juce::String currentVersion(JucePlugin_VersionString);

  if (!versionFile.existsAsFile() ||
      versionFile.loadFileAsString().trim() != currentVersion) {
    factoryDir.createDirectory();
    expandFactoryPresets();
    versionFile.replaceWithText(currentVersion);
  }
}

// ─────────────────────────────────────────────────────────────────
// ディレクトリ
// ─────────────────────────────────────────────────────────────────
juce::File PresetManager::getPresetsDirectory() const {
  return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
      .getChildFile("Auditive")
      .getChildFile("BoomBaby")
      .getChildFile("Presets");
}

juce::File PresetManager::getFactoryDirectory() const {
  return getPresetsDirectory().getChildFile("Factory");
}

void PresetManager::ensureDirectoryExists() const {
  getPresetsDirectory().createDirectory();
}

// ─────────────────────────────────────────────────────────────────
// 保存
// ─────────────────────────────────────────────────────────────────
bool PresetManager::savePreset(const juce::String &name) {
  if (name.isEmpty())
    return false;

  auto presetDir = getPresetsDirectory().getChildFile(name + ".bbpreset");

  if (!presetDir.createDirectory())
    return false;

  // 現在の APVTS state をコピー
  auto state = apvts_.copyState();

  // サンプルファイルをプリセットフォルダにコピーし、パスを相対化
  auto copySample = [&](const char *propName, const char *destName) {
    const auto path = state.getProperty(propName).toString();
    if (path.isEmpty())
      return;
    const juce::File src(path);
    if (!src.existsAsFile())
      return;
    auto dest = presetDir.getChildFile(destName);
    src.copyFileTo(dest);
    state.setProperty(propName, juce::String("./" + juce::String(destName)),
                      nullptr);
  };

  copySample("clickSamplePath", "click_sample.wav");
  copySample("directSamplePath", "direct_sample.wav");

  // state.xml 書き出し
  auto xml = state.createXml();
  if (!xml)
    return false;

  if (auto stateFile = presetDir.getChildFile("state.xml"); !xml->writeTo(stateFile))
    return false;

  currentPresetName_ = name;
  return true;
}

// ─────────────────────────────────────────────────────────────────
// 読み込み
// ─────────────────────────────────────────────────────────────────
bool PresetManager::loadPreset(const juce::File &presetDir) {
  auto stateFile = presetDir.getChildFile("state.xml");
  if (!stateFile.existsAsFile())
    return false;

  auto xml = juce::XmlDocument::parse(stateFile);
  if (!xml)
    return false;

  auto state = juce::ValueTree::fromXml(*xml);
  if (!state.isValid())
    return false;

  // 相対パス (./ 始まり) をプリセットフォルダ基準の絶対パスに解決
  auto resolvePath = [&](const char *propName) {
    const auto path = state.getProperty(propName).toString();
    if (path.startsWith("./")) {
      auto resolved = presetDir.getChildFile(path.substring(2));
      state.setProperty(propName, resolved.getFullPathName(), nullptr);
    }
  };

  resolvePath("clickSamplePath");
  resolvePath("directSamplePath");

  // XML 内の presetName 属性が古い名前の場合があるので、ディレクトリ名を正とする
  applyPresetState(state, presetDir.getFileNameWithoutExtension());
  return true;
}

void PresetManager::loadStartupPreset() {
  const auto xml = juce::XmlDocument::parse(
      juce::String::fromUTF8(BinaryData::sub_osc_only_state_xml,
                             BinaryData::sub_osc_only_state_xmlSize));
  if (!xml)
    return;
  if (const auto state = juce::ValueTree::fromXml(*xml); state.isValid())
    applyPresetState(state, "sub osc only");
}

void PresetManager::applyPresetState(const juce::ValueTree &state,
                                     const juce::String &name) {
  apvts_.replaceState(state);
  // applyRestoredState() が古い名前で上書きしないよう、先に両方更新する
  currentPresetName_ = name;
  apvts_.state.setProperty("presetName", name, nullptr);

  if (onStateReplaced_)
    onStateReplaced_();
}

// ─────────────────────────────────────────────────────────────────
// ナビゲーション
// ─────────────────────────────────────────────────────────────────
void PresetManager::loadNextPreset() {
  auto all = getAllPresetFolders();
  if (all.isEmpty())
    return;

  int idx = -1;
  for (int i = 0; i < all.size(); ++i) {
    if (all[i].getFileNameWithoutExtension() == currentPresetName_) {
      idx = i;
      break;
    }
  }

  idx = (idx + 1) % all.size();
  loadPreset(all[idx]);
}

void PresetManager::loadPreviousPreset() {
  auto all = getAllPresetFolders();
  if (all.isEmpty())
    return;

  int idx = 0;
  for (int i = 0; i < all.size(); ++i) {
    if (all[i].getFileNameWithoutExtension() == currentPresetName_) {
      idx = i;
      break;
    }
  }

  idx = (idx - 1 + all.size()) % all.size();
  loadPreset(all[idx]);
}

// ─────────────────────────────────────────────────────────────────
// 一覧
// ─────────────────────────────────────────────────────────────────
juce::Array<juce::File> PresetManager::getFactoryPresets() const {
  juce::Array<juce::File> results;
  if (auto factoryDir = getFactoryDirectory(); factoryDir.isDirectory()) {
    for (const auto &entry : juce::RangedDirectoryIterator(
             factoryDir, false, "*.bbpreset", juce::File::findDirectories))
      results.add(entry.getFile());
  }
  results.sort();
  return results;
}

juce::Array<juce::File> PresetManager::getUserPresets() const {
  juce::Array<juce::File> results;
  auto presetsDir = getPresetsDirectory();
  for (const auto &entry : juce::RangedDirectoryIterator(
           presetsDir, false, "*.bbpreset", juce::File::findDirectories))
    results.add(entry.getFile());
  results.sort();
  return results;
}

juce::Array<juce::File> PresetManager::getAllPresetFolders() const {
  juce::Array<juce::File> results;
  results.addArray(getFactoryPresets());
  results.addArray(getUserPresets());
  return results;
}

// ─────────────────────────────────────────────────────────────────
// Factory プリセット展開（BinaryData → ディスク）
// ─────────────────────────────────────────────────────────────────
void PresetManager::expandFactoryPresets() const {
  struct FactoryEntry {
    const char *presetName;
    const char *stateData;
    int stateSize;
    // サンプル付きプリセット用（将来拡張）
    const char *clickData = nullptr;
    int clickSize = 0;
    const char *directData = nullptr;
    int directSize = 0;
  };

  const std::array<FactoryEntry, 7> entries = {{
      {"dark heavy", BinaryData::dark_heavy_state_xml,
       BinaryData::dark_heavy_state_xmlSize, nullptr, 0,
       BinaryData::dark_heavy_direct_wav,
       BinaryData::dark_heavy_direct_wavSize},
      {"deep air", BinaryData::deep_air_state_xml,
       BinaryData::deep_air_state_xmlSize, nullptr, 0,
       BinaryData::deep_air_direct_wav, BinaryData::deep_air_direct_wavSize},
      {"hat", BinaryData::hat_state_xml, BinaryData::hat_state_xmlSize},
      {"junglist", BinaryData::junglist_state_xml,
       BinaryData::junglist_state_xmlSize, nullptr, 0,
       BinaryData::junglist_direct_wav, BinaryData::junglist_direct_wavSize},
      {"wavy", BinaryData::wavy_state_xml, BinaryData::wavy_state_xmlSize},
      {"wavy dist", BinaryData::wavy_dist_state_xml,
       BinaryData::wavy_dist_state_xmlSize},
      {"sub osc only", BinaryData::sub_osc_only_state_xml,
       BinaryData::sub_osc_only_state_xmlSize},
  }};

  auto factoryDir = getFactoryDirectory();

  // 旧バージョンの不要プリセットを削除
  juce::StringArray validNames;
  for (const auto &e : entries)
    validNames.add(juce::String(e.presetName) + ".bbpreset");

  for (const auto &entry : juce::RangedDirectoryIterator(
           factoryDir, false, "*.bbpreset", juce::File::findDirectories)) {
    if (!validNames.contains(entry.getFile().getFileName()))
      entry.getFile().deleteRecursively();
  }

  for (const auto &e : entries) {
    auto presetDir =
        factoryDir.getChildFile(juce::String(e.presetName) + ".bbpreset");
    presetDir.createDirectory();

    presetDir.getChildFile("state.xml")
        .replaceWithData(e.stateData, static_cast<size_t>(e.stateSize));

    if (e.clickData != nullptr)
      presetDir.getChildFile("click_sample.wav")
          .replaceWithData(e.clickData, static_cast<size_t>(e.clickSize));

    if (e.directData != nullptr)
      presetDir.getChildFile("direct_sample.wav")
          .replaceWithData(e.directData, static_cast<size_t>(e.directSize));
  }
}
