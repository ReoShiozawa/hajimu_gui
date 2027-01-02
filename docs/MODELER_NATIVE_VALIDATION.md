# 新しいGUI部品の検証範囲

開発版の仮想ツリー、仮想表、コマンド候補、寸法編集、ノード図、図面ビューは、はじむ1.5.2 SDK（動作ABI）でソースビルドし、macOS arm64で公開のはじむAPIとネイティブ描画経路を検証しています。

| 項目 | 検証 |
|---|---|
| ドック配置 | 左右上下中央タブ、実子領域、合成ドラッグによるゾーン移動・Undo、狭幅タブ縮退、既存直線のAA消失を実画素で回帰。 |
| 画素パネル | 3D/2Dの独立GLコンテキストとGUIの同一フレーム反復、選択/画素・スクショ・子ペインの実画像。同期CPU転送。 |
| 仮想ツリー | 1万行の可視化・画面外のキー操作・絞込・複数選択、5万行上限。 |
| 仮想表 | 1万行の数値順・スクロール・矩形範囲、CSV、5千行実行例。セル直接編集・数値式・日本語確定・旧IME遅延/外部セル更新競合の拒否、Esc取消を合成試験。 |
| コマンド | 200件の登録、競合、日英検索、ネイティブ候補。 |
| 寸法入力 | 式の構文・単位・世代、IME合成中の確定拒否（入力合成）。 |
| ノード図 | 型と閉路の拒否、クリック接続、ドラッグ、履歴。 |
| 時間軸 | キー線形/ステップ、追加/削除/履歴、時刻進行、クリック・ドラッグスクラブ。 |
| 図面ビュー | ポインター中心拡大、座標逆変換、端点、線分クリップ、選択同期。 |
| 表示環境 | 現在の論理/物理寸法、DPI、向き、親clipの交差。タッチ寸法設定で主要ボタン/入力/一覧項目の高さ44px以上。狭い親幅は超えない。 |
| ネイティブファイル選択 | Mac/Win/Linuxのソース実装・クロスリンク、モード/拡張子検査、合成の選択/取消/失敗。実パネルの手動操作は未確認。 |
| アクセシビリティ | macOSの可視ツリー/表をAXOutline/AXTable・行・セルとして公開。開閉、列見出し、コマンド候補、図面の全体表示はAXButton。ネイティブアクセスから既存UI処理へ押下を配送。非表示・disabled・モーダル背面を操作しない。 |

```sh
make HAJIMU_INCLUDE=/path/to/sdk
make audit-check
sh tests/check-macos-lifetime.sh
HAJIMU_INCLUDE=/path/to/sdk CONTROL_SANITIZE=1 sh tests/check-application-controls.sh
hajimu tests/test_virtual_tree.jp
hajimu tests/test_virtual_table.jp
hajimu tests/test_inspector_edit.jp
hajimu tests/test_node_graph.jp
hajimu tests/test_sheet_view.jp
hajimu tests/test_keyframes.jp
hajimu tests/test_dock_workspace.jp
hajimu tests/test_file_picker_contract.jp
hajimu tests/test_api_status.jp
```

既存macOSのネイティブ試験はOS入力イベントを直接操作せず、GUIが受け取るフレーム入力を再現します。今回追加したAX押下テストもその方式であり、VoiceOverでの手動読み上げや実マウス/タッチの代替ではありません。可視AXOutline/AXTableは行・セル・選択/展開・見出しを構造化しています。画面外の完全なAX探索や3D代替UIは未実装です。macOSの実IME、Windows/LinuxでのIME・支援技術・物理入力、モバイルのタッチ／画面回転、画面リーダー実機は別途必要です。スクリーンショットはサンプルの実行例の証拠で、全OS・全入力への合格判定ではありません。

各開発ブランチの積層PRでもビルドと固定返却検査を実行するようCIを拡張しました。PRではリリース用の完全性確認ステップは実施しません。

Macの既存Cocoa契約試験ではネイティブNSTextInputClientのsetMarkedText/insertText、UTF-16の絵文字・日本語選択範囲とUTF-8編集イベント、NSAccessibilityElementの文書値・選択を実オブジェクトで呼び出しています。実物のIME候補ウィンドウやVoiceOver操作者を再現する試験ではない点を区別し、CIでもこの契約試験を追加しています。

追加契約試験：HAJIMU_INCLUDE=/path/to/sdk sh tests/check-native-window-contract.sh。実Cocoaの非表示ウィンドウで、階層・行列・見出し・選択・固定列順・古いノードの無効化と、5万行ツリー/1万行表の実描画を検査します。macOS 26以降のAXHeading、旧OSは説明付き静的テキストです。外部VoiceOverの読上げ操作やOS権限許可は実行していません。

既にAX権限のあるMacでは次の試験を実行できます。権限がなければ許可を要求せず終了コード77を返します。

```sh
HJP_EXTERNAL_AX=1 WINDOW_SANITIZE=1 HAJIMU_INCLUDE=/path/to/include sh tests/check-native-window-contract.sh
```

非表示のためテストアプリのAXChildren直下に実ビューを公開し、別プロセスから親PIDだけを検査します。
表とアウトラインの可視行、親子関係、選択、行列数、階層と展開、セル名、操作一覧とAXPressの配送が対象です。
表や行に押下を提示せず、操作可能なセルだけが押下を受け付けます。通常のウィンドウ探索、
VoiceOverの読み順・発音・操作感は判定しません。
