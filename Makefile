.PHONY: build run launch install clean cmake check lint tidy tidy-fix test coverage help

XCODEBUILD := xcodebuild -project BoomBaby.xcodeproj -configuration Debug

# build/ で $(1) を実行し、エラーと警告の行だけを表示する。
# 失敗したら 0 以外で終わる（エラーの行がなければ、ログの最後を表示する）。
# 成功したら $(2) を続ける。$$issues に、表示したエラーと警告が入っている
define run_build
	@log=$$(mktemp -t boombaby); \
	(cd build && $(1)) > "$$log" 2>&1; status=$$?; \
	issues=$$(grep -E "(error|warning):" "$$log" | grep -v "Run script build phase" | awk '!seen[$$0]++'); \
	[ -z "$$issues" ] || printf '%s\n' "$$issues"; \
	if [ $$status -ne 0 ]; then \
	  printf '%s\n' "$$issues" | grep -q "error:" || tail -40 "$$log"; \
	  echo "✗ 失敗しました（ログ: $$log）"; \
	  exit 1; \
	fi; \
	rm -f "$$log"; \
	$(2)
endef

help:
	@echo "使用可能なコマンド:"
	@echo "  make build     - プロジェクトをビルド"
	@echo "  make run       - ビルドしてStandalone起動"
	@echo "  make launch    - ビルド済みアプリを起動（ビルドなし）"
	@echo "  make install   - ビルドしてVST3/AUをインストール"
	@echo "  make cmake     - CMakeプロジェクトを再生成"
	@echo "  make check     - ビルドして、エラーと警告を表示"
	@echo "  make lint      - 全ソースをコンパイルし直し、警告があれば失敗"
	@echo "  make test      - ユニットテストをビルド＆実行"
	@echo "  make coverage  - HTMLカバレッジレポートを生成してブラウザで開く"
	@echo "  make tidy      - （非推奨: JUCE では動作不安定）"
	@echo "  make tidy-fix  - （非推奨）"
	@echo "  make clean     - ビルドディレクトリをクリーン"

build:
	cd build && xcodebuild -scheme "BoomBaby_All" -configuration Debug build

run: build
	open build/BoomBaby_artefacts/Debug/Standalone/BoomBaby.app

launch:
	open build/BoomBaby_artefacts/Debug/Standalone/BoomBaby.app

install: build
	cp -R build/BoomBaby_artefacts/Debug/VST3/BoomBaby.vst3 ~/Library/Audio/Plug-Ins/VST3/
	cp -R build/BoomBaby_artefacts/Debug/AU/BoomBaby.component ~/Library/Audio/Plug-Ins/Components/
	@echo "✓ プラグインをインストールしました。DAWで再スキャンしてください。"

cmake:
	cd build && cmake .. -G Xcode
	cd build-clangd && cmake ..

clean:
	rm -rf build/* build-clangd/*

check:
	$(call run_build,cmake .. -G Xcode && $(XCODEBUILD) -scheme BoomBaby_All build,[ -n "$$issues" ] || echo "✓ ビルドエラー・ワーニングなし")

# 変更のないファイルの警告も出るよう、自分たちのソースは毎回コンパイルし直す
lint:
	@echo "基本的なコード検査（コンパイラ警告）..."
	@find Source -name '*.cpp' -exec touch {} +
	$(call run_build,$(XCODEBUILD) -scheme BoomBaby_All build,[ -z "$$issues" ] || { echo "✗ 警告があります"; exit 1; }; echo "✓ 警告・エラーなし")

tidy:
	@echo "注意: clang-tidy は JUCE プロジェクトでは正常に動作しない可能性があります。"
	@echo "代わりに 'make lint' または 'make check' を使用してください。"
	@echo ""
	@echo "それでも実行する場合は以下を手動実行:"
	@echo "  /opt/homebrew/opt/llvm/bin/clang-tidy -p build-clangd Source/YourFile.cpp"

tidy-fix:
	@echo "clang-tidy の自動修正は JUCE プロジェクトでは推奨されません。"
	@echo "手動でコードを修正してください。"

test:
	$(call run_build,$(XCODEBUILD) -scheme BoomBabyTests build,echo "✓ テストのビルド完了")
	@cd build && rm -f cov_*.profraw && LLVM_PROFILE_FILE=cov_%p.profraw ctest -C Debug --output-on-failure
	@echo ""
	@echo "── Coverage Report ──────────────────────────────────"
	@cd build && xcrun llvm-profdata merge -sparse cov_*.profraw -o cov.profdata 2>/dev/null && \
	  xcrun llvm-cov report ./BoomBabyTests_artefacts/Debug/BoomBabyTests \
	    -instr-profile=cov.profdata \
	    -ignore-filename-regex='(JUCE|Catch2|_deps|Tests/|GUI/|PluginEditor|ParamIDs|PresetManager)' && \
	  rm -f cov_*.profraw || echo "(カバレッジデータなし)"

coverage:
	@echo "テストを実行してカバレッジデータを収集中..."
	$(call run_build,$(XCODEBUILD) -scheme BoomBabyTests build,echo "✓ テストのビルド完了")
	@cd build && rm -f cov_*.profraw && LLVM_PROFILE_FILE=cov_%p.profraw ctest -C Debug -Q
	@echo "HTMLレポートを生成中..."
	@cd build && xcrun llvm-profdata merge -sparse cov_*.profraw -o cov.profdata 2>/dev/null && \
	  xcrun llvm-cov show ./BoomBabyTests_artefacts/Debug/BoomBabyTests \
	    -instr-profile=cov.profdata \
	    -ignore-filename-regex='(JUCE|Catch2|_deps|Tests/|GUI/|PluginEditor|ParamIDs|PresetManager)' \
	    -format=html \
	    -output-dir=../coverage-report \
	    -show-line-counts-or-regions \
	    -show-instantiations=false && \
	  rm -f cov_*.profraw cov.profdata && \
	  echo "✓ レポート生成完了: coverage-report/index.html" && \
	  open ../coverage-report/index.html || echo "(カバレッジデータなし)"
