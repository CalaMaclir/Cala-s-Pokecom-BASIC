# Cala's Pokecom BASIC Version 1.0 日本語マニュアル

3冊の現行PDFに、署名付きWeb更新・開発版の受信鍵・SRAM配列・VM／Native混合実行を収録しています。更新操作の補足は[Web更新ガイド](v1.0-web-update-user-guide-ja.md)を参照してください。

| 文書 | 内容 | PDF |
|---|---|---|
| [導入マニュアル](install-manual-ja.md) | 対応機種、配布ZIP、インストール、更新・復旧 | [v1.0 PDF](Cala-Pokecom-BASIC-v1.0-Install-Manual-ja.pdf) |
| [システムマニュアル](system-manual-ja.md) | Editor、保存、USB、待機、診断、無線設定 | [v1.0 PDF](Cala-Pokecom-BASIC-v1.0-System-Manual-ja.pdf) |
| [プログラミング・リファレンス](programming-reference-ja.md) | 数値型、構文、命令ごとの対応バッジ・例・期待結果 | [v1.0 PDF](Cala-Pokecom-BASIC-v1.0-Programming-Reference-ja.pdf) |
| [現在の制限事項](release/v1.0-known-limitations.md) | 型・精度、mode差、非対応構文・機能 | - |

製品名は **Cala's Pokecom BASIC System**、略称は **CPB** です。行番号付きClassic BASICと行番号なしStructured BASICを選択できます。

PDFと原稿のSHA-256は[生成manifest](manuals-manifest.json)に記録されています。受入・公開状況は[Release checklist](release/v1.0-release-checklist.md)を参照してください。

Display設定はControl Center → Displayで、RuntimeとEditorのLEGACY／TEXT16を独立選択します。日本語はSDの `/CPB/FONTS/*.CPF` とPSRAM FontCache／SRAM fallbackを使用します。UTF-8ソースの文字単位編集、Find、Undo／Redo、Saveに対応します。新しいBASIC promptはEnglishで開始し、Ctrl+Spaceでその入力欄だけ日本語へ切り替えます。同じhotkeyをEditor／文字列INPUTでも使え、Editor Input ModeとProgram Input ModeはSystem → Input Settingsで独立設定します。単語単位のかな漢字変換は標準 `/CPB/DICT/SKK_M.CPD` または追加 `/CPB/DICT/SKK_L.CPD` を選び、更新した辞書では送り仮名も扱います。Editorの通常F1で保存し、未確定中のShiftなしF1〜F5で文字種を変換します。かな入力中のBASIC promptには専用function案内が表示され、候補選択中のcursorは非表示です。辞書選択時はwindow内の進捗を確認し、Escで検査を取り消せます。FilesのHOME／Alt+Cはメニューを開き、root移動はGo to Rootです。TEXT16のProgram出力は終了後も保持します。導入手順は導入マニュアル、入力・辞書・Filesはシステムマニュアル、SCREENMODEのClassic／Structured対応はリファレンスを参照してください。

SDからのCPB更新は導入マニュアル、TEXT16スクロール・BMPプレビュー・Bluetooth送受信・Tab操作はシステムマニュアルに収録しています。
