# Cala's Pokecom BASIC Version 1.0

v1.00では署名付きWeb更新、SRAM配列、VM／Native混合実行を利用できます。本体と配布ファイルにはバージョンを `1.0` と表示します。

**for ClockworkPi PicoCalc + Raspberry Pi Pico 2 W**

Single / Double / Integer / String、数値整形、配列管理、定数・明示宣言、SD上のCSV入出力を利用できます。実機受入と公開状況は[Release checklist](docs/release/v1.0-release-checklist.md)を参照してください。

Cala's Pokecom BASIC（CPB）は、PicoCalcだけでプログラムの作成・実行・保存、グラフィック、音楽、通信を行えるスタンドアロンBASIC環境です。現時点の対象は **Raspberry Pi Pico 2 W専用**です。

Copyright (C) 2026 Cala Maclir

[English README](README.en.md)

## 導入して最初のプログラムを動かす

1. [公開Releases](https://github.com/CalaMaclir/Cala-s-Pokecom-BASIC/releases)または対象版のGitHub Actions artifactから完全ZIPを取得し、ZIP全体を展開します。
2. build/CPokecombasic.uf2をBOOTSELで書き込みます。Windows updaterはZIP内の配置を保ち、picotool.exeをPATHへ置いて実行します。
3. BASIC>で次を入力します。

```basic
10 PRINT "HELLO CPB"
20 END
RUN
```

4. SAVE "HELLO"でSDへ保存します。Structuredを作るにはControl Center → Editor → New Program → Structured BASICを選び、Editorで編集します。

```basic
PRINT SQUARE(12)
FUNCTION SQUARE(X)
    RETURN X*X
END FUNCTION
```

HOME（本体Shift+Tab）またはAlt+CでEditorメニューを開き、Saveで保存、Escで戻ってRUNすると144を表示します。Editorの00001の番号は表示専用でBASには保存しません。Tabは4列ごとのspace挿入、Alt+UはOutdent、Alt+Mは対応block、Alt+RはEditorからのRUNです。

## 主な機能

- LOADIMAGE／SAVEIMAGE、SAVE IMAGE互換、24-bit BMP
- Files音声プレビューの停止キー所有権、Runtime Error→Editor、INFO／LASTERRORとUSB Serial report
- Structured自動indent、Save／Discard／Cancel共通保護、DATE$()／TIME$()、TRIM$系／REPLACE$／SPACE$

- 行番号なしStructured BASIC、block IF、数値／文字列FUNCTION、localと明示GLOBAL
- 行番号付きClassic BASICを継続。GOTO／GOSUB／ON GOTO/GOSUBを使用可能
- StructuredのSELECT CASE、EXIT FOR／EXIT DO、Classic／Structured共通のDATA／READ／RESTORE
- `LOG`（底10）、`LN`（自然対数）、`ASIN`、`ACOS`、`ATAN2(y,x)`、整数除算`\`、`<<`、`>>`、`XOR`
- Full-Screen Editor 3のAlt+E／Alt+R／Alt+C、Tab／Outdent、Alt+M matching block
- 本体keyboard I2C診断・受動回復、USB Storage／STANDBY／Program Storageの所有権保護
- 最大5件のWi-Fi profile、Enable／Disable／Delete、5秒scan、strongest Enabled APとfallback、ESC／BREAK cancellation
- フォルダー管理、Filesの6文字属性欄と行全体配色、STANDBYのLCD消灯／復帰
- BASICの直接実行、行番号付きプログラム、配列、文字列、`GOSUB`、`ON GOTO/GOSUB`
- 320×320 LCDと仮想座標によるグラフィック、`PAINT`、PCG
- 3 voice MML、BEEP、PCM WAV／MP3のbackground再生
- AUTO／SD CARD／INTERNAL RAMを選べるProgram Storage
- PSRAM利用時はINTERNAL RAM／SD CARDとも最大1,024行・1行本文2,047文字。PSRAMなしのINTERNALは256行・191文字へ安全にfallback
- Storage Continuityによる編集中sessionの復元とtransactional save
- `BASIC>`のsession-only command history（Up／Down、入力中draft復元）
- Control CenterのPage Up／Page DownとPROGRAMS／DIRECTORY file management
- ローマ字かな入力・SD辞書による単語単位のかな漢字変換・F1〜F5の文字種変換、Editorメニューの表示・入力・保存設定
- BASICプロンプトはEnglishで開始し、Ctrl+Spaceで日本語へ切替。EditorとProgram Inputの独立設定、標準M／追加L辞書の選択、送り仮名付き単語変換
- FilesのHOME／Alt+C／TabポップアップとGo to Root、既存shortcutによるファイル操作
- 独立Full-Screen BASIC Editor（visual wrap、Find、Goto、PSRAM Undo／Redo）
- PicoCalc PSRAMのmulti-client allocator、256 KiB Editor history、INTERNAL ProgramStore、SD cache、DirectState、Compiled Program cache、reliability／benchmark診断
- Bluetooth Classic／BLE HID Keyboard（JIS／US layout、再接続・切断・登録解除）
- USB CDC／UART0のbulk transfer、UART 115200～921600 bps、任意RX DMA、YMODEM bulk受信／packet coalesce
- USB CDC、UART0、USB Mass Storage、HTTPS firmware update (Stable / Development)
- FilesのSD更新・BMPプレビュー・Bluetooth Classic OPP送受信、TEXT16高速スクロール
- VM／Native切替、SDファイル入出力を含む混合実行、生成コードの部分生成
- FirmwareメニューとWindows用`flash-cpb.cmd`
- External RTC／I2C、Wi-Fi／NTP、F1～F10、Alt+S screenshot

詳しい手順は用途別の日本語マニュアルを参照してください。

[日本語マニュアル一覧](docs/manual-ja.md)から原稿・PDF3冊を開けます。

- [導入マニュアル](docs/install-manual-ja.md) / [v1.0 PDF](docs/Cala-Pokecom-BASIC-v1.0-Install-Manual-ja.pdf)
- [システムマニュアル](docs/system-manual-ja.md) / [v1.0 PDF](docs/Cala-Pokecom-BASIC-v1.0-System-Manual-ja.pdf)
- [プログラミング・リファレンス](docs/programming-reference-ja.md) / [v1.0 PDF](docs/Cala-Pokecom-BASIC-v1.0-Programming-Reference-ja.pdf)
- [v1.00 リリースノート](docs/release/v1.0-release-notes.md)
- [v1.00 制限事項](docs/release/v1.0-known-limitations.md)

## 動作環境

- ClockworkPi PicoCalc
- Raspberry Pi Pico 2 W（RP2350）
- FAT32形式のSD card（推奨）
- Wi-Fi機能使用時は2.4 GHz WLAN

Pico、Pico W、Pico 2（非W）は現在の配布対象ではありません。

## インストール

公開Releasesの完全ZIP **`CPokecombasic-v1.0-build<run>-pico2w-stable.zip`** を取得し、内部の **`build/CPokecombasic.uf2`** を使用します。

初回はPico 2 W側Micro-USBと物理BOOTSEL操作でUF2を書き込みます。対応版導入後は次も利用できます。

- `Control Center → System → Firmware → Enter BOOTSEL`
- Windowsで`picotool.exe`をPATHに置き、`flash-cpb.cmd`を実行

v0.94から移行する場合は、SDのBASICファイルと設定ファイルをバックアップし、公開Releasesから取得した通常版UF2をUSB BOOTSELで書き込みます。v1.00導入後は署名付きWeb更新とSD更新を利用できます。[導入マニュアル](docs/install-manual-ja.md)を参照してください。

## Program Storage

| Mode / backend | 最大行数 | 1行本文 | 用途 |
|---|---:|---:|---|
| INTERNAL RAM（PSRAM） | 1,024 | 2,047 characters | SD不要の大規模program、Full-Screen Editor |
| INTERNAL RAM（SRAM fallback） | 256 | 191 characters | PSRAM未搭載／利用不可時の互換mode |
| SD CARD | 1,024 | 2,047 characters | 永続保存、PC編集、転送 |
| AUTO | 選択backendに従う | 選択backendに従う | SD利用可ならSD、不可ならINTERNAL |

本文長には行番号とその後のspaceを含みません。PSRAMが利用できるPicoCalcでは、INTERNAL RAMもSD CARDと同じ1,024行・2,047文字です。INTERNALはcompact index＋2 KiB text slotで保持し、行の挿入・削除時に巨大な本文領域をshiftしません。PSRAMが利用できない場合だけ256行・191文字SRAM backendへfallbackします。

PicoCalcのinteractive line editorとDirect modeの入力は191文字のままです。長いlogical lineはFull-Screen Editor、USB Storage、XMODEM／YMODEM等から扱えます。SDの大規模programは内容を保持したままINTERNAL PSRAMへ切り替えられます。

`LIST`はBREAK／Esc／Ctrl-Cで途中停止できます。長い2,047文字行の出力中もbounded chunkごとに停止を確認します。

## Control Center

空の`BASIC>` promptでHOME（Shift+Tab）を押します。カテゴリを見出しとしてまとめ、画面はrow 37まで使用し、row 38を空行、row 39をFunction Key表示として使います。

```text
Files
Editor
    New Program
Program
    Save Program
    Save Program As
    Quick Load Keys
    Program Storage
Storage
    SD Card
    USB Storage
Display & Audio
    Display
    Audio
Network
    Wireless LAN
    Bluetooth
Serial
    Console
    Serial Config
    File Transfer
System
    Date / Time
    Input Settings
    Power / CPU
    Board LED
    Firmware
    System Information
Diagnostics
    Last Error / System
    PSRAM Diagnostics
Exit
```

メニューlabelには`...`を使用しません。Up／Downが1項目移動、Shift+Up／Shift+Downが1画面移動です。FilesはLeft／RightでPROGRAMSとDIRECTORYを切り替えます。HOME／Alt+Cで一覧上の操作メニューを開き、Go to RootでSDルートへ戻ります。PROGRAMSではLoad／Run、両modeではRename、Delete（確認あり）、File Info、Refreshを利用できます。

`BASIC>`で`EDIT`、Control Centerの`Editor`、またはFiles PROGRAMSの`E EDIT`からFull-Screen Editorを起動できます。未確定がないときはF1 Save、F2 Find、F3 Next、F4 Undo、F5 Insert Line、Shift+F1（F6）ひらがな／カタカナ、Shift+F2（F7）Goto、Shift+F3（F8）Previous、Shift+F4（F9）Redo、Shift+F5（F10）Delete Lineです。保存はF1、またはHOME（本体Shift+Tab）／Alt+CのEditorメニューのSave／Save Asから操作します。Ctrl+SpaceでEnglish／Kana Kanjiを切り替え、Ctrl+Aは行頭、Endは行末です。
未確定入力中はShiftなしのF1〜F5で、ひらがな／カタカナ／半角カタカナ／全角英数／半角英数を切り替えます。HOME／Alt+C → Input Mode → Kana Kanjiを選び、`nihongo` → Space → 日本語 → Enterで確定します。`taberu`／`kaku`／`yomu`のSpace変換には「食べる」／「書く」／「読む」も候補に含まれます。SDへ通常ZIPの `dictionaries/CPB` をコピーし、標準 `/CPB/DICT/SKK_M.CPD` を配置してください。追加L辞書キットの `/CPB/DICT/SKK_L.CPD` は任意です。EditorメニューのDictionaryまたはControl Center → System → Input Settingsから辞書を選べます。旧辞書は送りなし変換を継続でき、送り仮名付き変換には更新した辞書が必要です。確定したEnterは改行やRUNへ伝播しません。
Escで終了します。PSRAM利用時のINTERNAL／SDはいずれも2,047文字logical lineを編集できます。

新しい`BASIC>`はEnglish入力で始まり、EditorやINPUTで日本語／全角入力を使った後もすぐ`LIST`／`RUN`を入力できます。その入力欄で日本語を使うときはCtrl+Spaceで切り替えます。同じhotkeyをEditorと文字列INPUTでも使えます。promptの切替はその入力欄だけに適用し、次のpromptは再びEnglishで始まります。Editor Input ModeとProgram Input ModeはSystem → Input Settingsで独立設定し、Editorを開き直すと設定を復元します。数値INPUTと設定dialogはEnglishです。日本語source、表示、保存とSerialからの完成UTF-8入力は保持します。送り仮名変換は語幹候補へ入力の送り仮名を連結する単語変換で、完全な活用解析、文脈解析、連文節変換、学習は行いません。

REPLでProgramやDirect命令を終了した後も、最後の表示modeと出力を画面に残します。保存したRuntime Screen Modeは次のRUN開始時に適用します。同じ表示modeの再設定だけでは画面を消去しません。

BASIC promptのかな入力中は専用のF1〜F5案内を表示し、Englishへ戻すと登録済みQuick Load案内へ戻ります。候補選択中は入力cursorを隠し、候補窓の外にある表示を保ちます。辞書選択ではwindow内の検査進捗を確認でき、Escで取り消せます。標準M／Lはfirmwareの固定SHA-256との一致を検査し、旧辞書や変更した辞書は従来の全検査を通してから適用します。

PSRAMは起動時に任意デバイスとして検出されます。Editor History、INTERNAL ProgramStore、SD read cache、DirectState、Compiled Program cacheをmulti-client allocatorで共存させます。VMのopcode実行は内部SRAMで行い、PSRAMをhot execution memoryとして直接参照しません。

## Bluetooth Keyboardとfile transfer

Classic HID / BLE HID Keyboardに加え、FilesのBluetooth Filesから保存済みSDファイルをOPPで1件ずつ送受信できます。Paired Devicesは`KEYBD C` / `KEYBD LE` / `FILE OPP`を区別します。ファイル転送は32MiBまで、ASCII名、Cancel初期の送信・受信・上書き・数値照合確認を使います。Bluetoothキーボードは同意後に一時切断し、転送後に再接続を試みます。BASICと編集中の内容は変更せず、UF2を受信しただけでは更新しません。操作・OS別の実機確認対象と制限は[Bluetooth Files操作原稿](docs/system-manual-ja.md)を参照してください。受入・統合・公開状況はRelease checklistを参照してください。

File Transferでは`AUTO`、`USB CDC`、`UART0`を選べます。AUTOはcommandの入力元を尊重し、PicoCalc本体から開始した場合は接続済みUSB CDC、なければUART0を選びます。

USB CDC／UARTによるfile transferに対応します。UARTは115200／230400／460800／921600 bpsから選択でき、RX-only RP2350 DMAも選択できます。転送速度はPC側ソフトウェア、保存先、通信条件により変わります。

- XMODEM：send／receive、single-file
- YMODEM：sendはsingle-file、receiveはsingle-file／multi-file batch
- YMODEM receiveはheader sizeを使い、末尾paddingを保存しません

## AudioとPCG

`PLAY`は最大3 voiceのMMLをbackground再生できます。`WAVPLAY`はPCM WAVに加えてMP3（44.1/48 kHz、mono/stereo）をstreaming再生します。Control CenterのFiles一覧ではWAV/MP3を選んで`P`で再生・停止できます。MP3再生時は必要なCPU clockを自動選択し、停止後に元へ戻すため、事前の200 MHz手動切り替えは不要です。`GDEF`はprintable ASCIIに8×8 monoまたはindexed-color glyphを定義し、`GPRINT`で描画します。4 glyphを2×2に並べれば16×16のcomposite characterとして利用できます。

Control CenterのAudioには、全音声へ適用する`Master`、file再生用の`WAV/MP3`、MML専用の`PLAY`を独立して用意しています。WAV/MP3の基準出力はPLAYの2倍です。Key ClickにはOFF／SOFT／CLASSIC／SHARPがあり、物理PicoCalc keyのREPL／メニュー操作だけが対象です。

## Examples

`examples/` は一般利用者向けのデモだけを収録し、Release packageとpublic repositoryへ公開します。

| 分類 | フォルダ | 例 |
|---|---|---|
| Basic | `examples/basic/` | `hello.bas`、`v06_features.bas` |
| Graphics / 3D | `examples/graphics/` | `graphics.bas`、`Lissajous_Gallery.BAS`、`3dhat.bas`、`3dhat_mesh.bas` |
| Fractals | `examples/fractals/` | `mandel_graphics.bas`、`julia_graphics.bas`、`mandel_text.bas`、`picocalc_mand.bas` |
| Music | `examples/music/` | `CPB_BACH_MEGADEMO.BAS` |
| Showcase | `examples/showcase/` | `CPB_V085_LONG_LINE_MEGADEMO.BAS` |
| Structured BASIC | `examples/structured/` | `square.bas`、`factorial.bas`、scope／block IF samples |

回帰・性能測定・意図的エラー用の内部fixtureは公開Examplesから分離し、Release packageには含めません。

## 制限

FUNCTION 32、parameter 8、local 128（parameterを含む）、depth 16、文字列127文字、global 64。IL1536／string pool6144 bytesによりsource容量内でもcompile上限へ達します。大きいstring frameはdepth16前にOOMとなり得ます。PSRAMなしではUndo／Redoなし。SUB／行ラベル／local配列／STATICは非対応です。詳細はProgramming Referenceを参照してください。

## ビルド

```sh
export PICO_SDK_PATH=/path/to/pico-sdk
cmake -S . -B build -G Ninja -DPICO_BOARD=pico2_w
cmake --build build
```

外向け成果物は`build/CPokecombasic.uf2`と`build/CPokecombasic.elf`です。内部CMake targetの`retrominibasic_picocalc`は互換性のため残しています。


## 開発規約

公開版の仕様と既知の制約は[リリースノート](docs/release/v1.0-release-notes.md)を参照してください。

## License

本repositoryのlicense fileを参照してください。
