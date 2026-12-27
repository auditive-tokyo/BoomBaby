# 開発の手順

## ファクトリープリセットを追加する

1. プラグインで音を作り、プリセットバーの **[Save]** で保存する。
2. 保存された `<名前>.bbpreset/` の中身を `Resources/factory_presets/` にコピーする。
   - `state.xml` → `<名前>_state.xml`
   - `direct_sample.wav` / `click_sample.wav`（サンプルを使っている場合だけ）→ `<名前>_direct.wav` / `<名前>_click.wav`
   - リポジトリは公開されるので、サンプルは再配布してよいものだけを使う。
3. `CMakeLists.txt` の `juce_add_binary_data(BoomBabyPresets SOURCES ...)` に、コピーしたファイルを足す。
4. `Source/PresetManager.cpp` の `expandFactoryPresets()` にある `entries` に足し、`std::array` の要素数を合わせる。

   ```cpp
   const std::array<FactoryEntry, N> entries = {{
       // サンプルなし
       {"<名前>", BinaryData::<名前>_state_xml, BinaryData::<名前>_state_xmlSize},
       // Direct のサンプルつき（Click のデータがなければ nullptr, 0）
       {"<名前>", BinaryData::<名前>_state_xml, BinaryData::<名前>_state_xmlSize,
        nullptr, 0,
        BinaryData::<名前>_direct_wav, BinaryData::<名前>_direct_wavSize},
   }};
   ```

5. `make cmake` のあと、`make check` で確認する。

プラグインを新しく挿したときの音は `sub osc only` で、`PresetManager::loadStartupPreset()` が読み込む。別のプリセットに変えるときは、ここのデータと名前を差し替える。

## clangd が `No member named '...' in namespace 'BinaryData'` を出す

BinaryData にファイルを足したあと、clangd 用のヘッダーがまだ作られていないため。

1. `cd build-clangd && make BoomBabyPresets`（プロジェクト直下の `Makefile` にはないターゲット）
2. VS Code で「Restart Language Server」を実行する。

## CMake が `CMakeCache.txt directory ... is different` を出す

リポジトリのフォルダを移動すると起きる。`make clean && make cmake` で作り直す。
