# Cala's Pokecom BASIC System
## Version 1.0
## Install Manual / 導入マニュアル

本書は、ClockworkPi PicoCalc と Raspberry Pi Pico 2 W に Cala's Pokecom BASIC（CPB）v1.0 を導入・更新するための手順書です。

## 1. 対応ハードウェア

- ClockworkPi PicoCalc
- Raspberry Pi Pico 2 W（RP2350、無線機能付き）
- FAT32 の SD カード（推奨）
- 初回書き込み用のデータ通信対応 Micro-USB ケーブル

Pico、Pico W、Pico 2（非W）は v1.0 の配布対象ではありません。PicoCalc の PSRAM は任意機能です。搭載・検出時はINTERNAL Program Storageが1,024行×2,047文字になり、Editor Undo / Redo（履歴256 KiB）、SD cache、DirectState、Compiled Program cacheにも利用されます。PSRAMが利用できない場合もINTERNALは256行×191文字のSRAM fallbackで動作します。

## 2. 配布物

[GitHub Releases](https://github.com/CalaMaclir/Cala-s-Pokecom-BASIC/releases) の完全ZIP `CPokecombasic-v1.0-build<run>-pico2w-stable.zip` をPCへ保存し、ZIP全体を展開してから、通常版の `build/CPokecombasic.uf2` を使用します。

正式配布ではGitHub Actions artifact ZIPを完全パッケージとして使用します。Windows用`flash-cpb.cmd`はこのZIP内の`build\CPokecombasic.uf2`を参照するため、`flash-cpb.cmd`だけを単独で取り出して配布・運用しないでください。

SD カードへ置く主なファイルは次のとおりです。

| ファイル | 用途 |
|---|---|
| `RMBASIC.CFG` | 表示、Editor／Program Input、辞書選択、音量、RTC、無線、Quick Load Keysなどの設定 |
| `CPB/FONTS/*.CPF` | TEXT16の日本語字形 |
| `CPB/DICT/SKK_M.CPD` | 標準かな漢字変換辞書 |
| `CPB/DICT/SKK_L.CPD` | 任意の追加L辞書 |
| `STARTUP.WAV` | 起動音。設定で有効にした場合だけ再生 |
| `*.BAS` | BASIC プログラム |
| `*.WAV` / `*.MP3` | Files または `WAVPLAY` から再生する音声 |

## 3. 初回インストール

1. PicoCalc の電源を切ります。
2. Pico 2 W 側の Micro-USB ケーブルを外します。
3. Pico 2 W の BOOTSEL ボタンを押したまま Micro-USB を接続します。
4. PC に `RPI-RP2` ドライブが現れたら BOOTSEL を離します。
5. `CPokecombasic.uf2` を `RPI-RP2` へコピーします。
6. 自動的に再起動した後、PicoCalc の LCD に CPB の起動画面が表示されることを確認します。

コピー後に `RPI-RP2` が切断されるのは正常です。

## 4. SDカードの準備

1. 新規SDカードはFAT32で準備します。既存の読めるFAT32カードは初期化不要です。
2. 必要な `*.BAS`、音声、`RMBASIC.CFG` をルートへコピーします。
3. PicoCalc の電源を切ってから SD カードを挿入します。
4. 起動後、`Control Center → System → System Information` で `SD PRESENT / MOUNTED` を確認します。

Filesは子／親フォルダーへの移動、作成、改名、空フォルダー削除に対応します。SDルート相対パスは区切りを含め最大79文字です。各成分はASCII英数字、アンダースコア、ハイフン、ドット、内部空白を使えます。先頭／末尾の空白とドット、..、.成分、重複区切り、末尾区切り、バックスラッシュ、制御文字、非ASCIIは拒否します。

## 5. 初回起動の確認

空の `BASIC>` プロンプトで HOME（Shift+Tab）を押して Control Center を開きます。

確認項目:

- `System Information` に `v1.0` と表示される
- CPU clock が安全な既定値 `150 MHz` で起動する
- SD を使用する場合は `PRESENT / MOUNTED`
- PSRAM 搭載機では容量、PIO、クロック、Program Store／Direct State／Compiled Cache等のruntime allocationが表示される
- INTERNAL RAMを選んだ場合、PSRAM利用時はcapacityが1,024 lines / 2,047 charsになる
- Wi-Fi は起動時 `OFF`（session-only）

## 6. ファームウェアの更新

プログラムと設定をバックアップしてから更新してください。通常は SD カード上の `*.BAS` と `RMBASIC.CFG` をそのまま引き継げます。

公開版v0.94から移行する場合は、公開Releasesから取得した完全ZIPを展開し、第3章のUSB BOOTSEL手順で通常版UF2を書き込んでください。日本語表示・かな漢字変換を使う場合は、第9章のフォントと辞書の配置手順を参照してください。

更新前に未保存のprogramをBASとして保存し、必要なファイルをPCへバックアップしてください。SD更新とUSB BOOTSEL、Windows補助ツールの書き込み方法は第7・8章、更新時の注意は第9章を参照してください。

## 7. 本体メニューからの更新

### Wi-Fiから更新する

Wi-Fiへ接続し、Control Center → Firmware → Update via Webから正式版はStable Release、登録済みの開発配布を使う場合はDevelopment Buildを選びます。未保存programは先にSave / Discard / Cancelで保護します。Current／LatestのVersion・Buildを確認し、CancelからDownloadへ選択を移して取得します。

更新情報のEd25519署名は内蔵公開鍵で必ず検証し、成功時に緑色の `Signature: VERIFIED` を表示します。これは更新情報の真正性の確認です。UF2本体は受信後にSHA-256、サイズ、機種、製品ID、Version／Buildを照合します。署名なし・不一致・未知の鍵は拒否します。署名付きの正式更新情報を取得できない場合は、更新を始めずに停止します。

Development Buildは登録者向けの暗号化配布です。受信鍵の準備は管理者からの開発配布案内と[Web更新ガイド](v1.0-web-update-user-guide-ja.md)を参照してください。既存の登録済み鍵はそのまま使えます。

ダウンロード中はFlashを変更せず、SDへ逐次保存します。Esc／Tabで取り消せます。保存後にSD読戻し・UF2検査と更新準備を行い、最後にCancel／Update CPBを選びます。初期選択はCancelです。書き込み開始後は中止できません。WRITE／VERIFYと再起動が完了するまで電源・SDを維持してください。

HTTPSの証明書・ホスト名・有効期間も必須検証します。時刻が無効ならNTPを試し、失敗時は停止します。USB StorageへSDを渡している間、SD異常、通信断では更新を開始しません。通常SD更新・USB BOOTSELは復旧手段として利用できます。

### SDカードから更新する

初回は通常Actions artifact ZIP全体を展開し、`flash-cpb.cmd`または既存USB BOOTSELで`build/CPokecombasic.uf2`を導入してください。SD更新機能を持たない旧版から、この初回導入をSD更新で行うことはできません。

SD rootに更新先の通常CPB UF2をコピーします。FilesでShow Directoryへ切り替え、UF2を選択し、HOME / Alt+C / TabのFilesメニューで **Update CPB（CPBを更新）** を選びます。未保存プログラムのSave / Discard / Cancelを確認した後、最初の **UPDATE CPB?** 画面を表示します。初期選択は **Cancel** です。下キーで **Check UF2** を選び、Enterで検査を開始します。この確認では書き込みを開始しません。

検査中は **CHECKING CPB UF2** を表示し、**1/3 UF2 CONTENTS（UF2全体の検査）**、**2/3 SD READ PREPARATION（SD読み込み準備）**、**3/3 SD READBACK CHECK（SD再読み込み照合）** の各段階に文字プログレスバーと0〜100%の割合を表示します。段階が変わるとその段階の0%へ戻ります。例：`[##########..........]  50%`。検査中はフラッシュを書き換えません。Esc / Backspaceで検査を取り消し、Filesへ戻れます。

全段階が成功したら **CHECK COMPLETE - UPDATE CPB?** 画面で、ファイル名・byte数・取得できたVersion / Buildを表示し、本当に更新するかもう一度確認します。選択は毎回 **Cancel** に戻り、Enterだけでは書き込まずFilesへ戻ります。下キーで **Update CPB** を選択してEnterを押した場合だけ書き込みを開始します。Esc / Backspaceでも取り消せます。最初の確認でCheck UF2を選んでも、この二回目の確認を省略しません。既存CPBのバナーで識別した旧UF2ではVersion / BuildをUNKNOWN（不明）と表示し、ファイル名から推測しません。

開始後は取消できません。専用更新画面の **WRITE** と **VERIFY** に、それぞれの完了割合（0〜100%）と進捗バーを表示します。4KiBの書き込み成功後にWRITEを、照合成功後にVERIFYを進め、全部の照合後に再起動します。電源とSDカードを維持してください。成功後はSystem Information / INFO / 起動バナーで更新先Buildを確認します。

USB StorageへSDを渡している間は開始できません。不正UF2、読取不良、容量不足、取消は消去前に通常操作へ戻ります。書き込み開始後の失敗ではROM USB BOOTSELへの移行を試みます。自動復旧、二重イメージ、ロールバックは実装していません。電源断時には既存USB BOOTSELで再書き込みしてください。既存USB BOOTSELとpicotool経路は維持しています。

通常SDKのARM-S family `0xe48bff59`、256byte payload、0番から順序付き・連続アドレスの通常UF2に対応します。SDKの先頭ignore-familyメタデータを検査して除外します。欠落・重複・競合・切り詰め・異family・範囲外を拒否します。並べ替えUF2や任意の別製品は対象外です。CPB識別子やバナー、およびCRCは電子署名ではなく、配布元の真正性を保証しません。

CFG・プログラム・辞書・フォントはSDまたは揮発性RAM/PSRAMを使用します。一方、SDKのBluetooth bond / 機器registry用TLVはflash offset 0x003FD000〜0x003FF000にあります。SD更新はこの領域と最終reserved sectorへ侵入するpayload / 丸めた消去範囲を拒否し、通常UF2形式のまま保存領域を保護します。UF2で指定されたイメージを含む4KiB消去範囲だけを書き換え、末尾の不足を0xffで埋めます。その後ろのflashは消去しません。更新による再起動で揮発性プログラムと変数は失われるため、必要な内容は保存してください。

### USB BOOTSELへ移行する

対応版が既に動作している場合は、`Control Center → System → Firmware → Enter BOOTSEL` を選ぶと物理 BOOTSEL 操作なしで `RPI-RP2` に入れます。その後 `CPokecombasic.uf2` をコピーします。

メニューにこの項目がない場合は、物理 BOOTSEL を使ってください。

## 8. Windowsのflash-cpb.cmd

`picotool.exe` を PATH に置き、配布物の `flash-cpb.cmd` を実行します。スクリプトは接続確認、BOOTSEL への移行、UF2 書き込みを補助します。

実行前に:

- PicoCalc の USB Storage を停止する
- シリアルターミナルを閉じる
- Pico 2 W 側 USB を PC へ接続する
- ZIP全体を展開し、flash-cpb.cmdとbuild/CPokecombasic.uf2の相対配置を確認する

## 9. 更新時の注意

数式の確認では、`LOG(x)`は底10の常用対数、`LN(x)`は自然対数であることに注意してください。自然対数を意図する式に`LOG`を使っている場合は、`LN`へ変更してください。

数値型はSingle、Double、Integerです。suffixなしはSingle、`#`はDouble、`%`はIntegerを表します。

画像保存には`SAVEIMAGE`を使います。`SAVE IMAGE`も同じ構文・動作で利用できます。

更新前に全BAS、RMBASIC.CFG、必要な音声をPCへバックアップしてください。未保存programはBASとして保存します。INTERNALとUndo／Redo履歴は電源断や更新で保持されません。通常更新でSD全削除／初期化は不要です。

ClassicとStructuredはLOAD時に判定します。Structuredは行番号なし、EditorのNew Programから作成します。番号付きと番号なしの混在は拒否します。復元候補は内容を確認してRestoreしてください。検証不能な作業sourceはRECOVERnnnn.BASへ保全します。

Compiled Cacheはformat 10で、session形式とは別物です。利用できないcacheは再compileするため、cacheのためにSDを初期化する必要はありません。設定は保存されますが、接続状態・CPU profile・編集履歴はsession-onlyです。

CPBはKeyboard BIOSを書き換えません。Keyboard BIOS更新は通常利用の必須条件ではありません。本体入力不調時は`System Information`のKeyboard I2C health、error／consecutive／recovery count、startup phase、SDA／SCL等を記録して切り分けます。

正式配布物は完全artifact ZIP、通常UF2、Install／System／Programming Reference PDF、SHA256SUMS.txtです。UF2単独は完全ZIPと同じ通常UF2です。flash-cpb.cmdはZIP内だけで提供します。

### TEXT16日本語フォントの配置

配布ZIPの `fonts/CPB` directoryをSD rootへコピーします。配置は次のとおりです。

```text
/CPB/FONTS/SHINOGO16.CPF
/CPB/FONTS/SHINOMIN16.CPF
```

Gothicが既定、Minchoは追加選択用です。各ファイルは308096 bytes、7068 glyphsです。UF2に日本語フォント全体は含まれません。フォントがなくても起動し、ASCII built-inとUnicode placeholderで使用できます。

Control Center → DisplayでRuntime／EditorをLEGACYまたはTEXT16に設定し、TEXT16 Fontで選択します。Editor内のHOME（本体Shift+Tab）／Alt+CメニューでもEditor表示とEnglish／Hiragana／Katakana／Kana Kanji入力を選べます。表示modeと入力modeは独立です。両方LEGACYなら日本語フォントを起動時に読みません。PSRAM FULL cacheはSDを外してもロード済みフォントを利用できます。PSRAMなし／領域不足はSRAM LRU cacheとSD読み込みへfallbackします。

Shinonome／東雲0.9.11はPublic Domainです。配布物のthird_party/shinonomeに原本LICENSE・AUTHORS・BDFと出典／変換方法を同梱します。自作フォントはtools/build_cpf16.pyで8／16×16 BDFからCPF16 v1に変換し、同じdirectoryへ追加できます。未知version、破損mapping、CRC不一致は拒否されます。

### かな漢字変換辞書の配置

1. 通常配布ZIPの `dictionaries/CPB` をSDルートへコピーし、`/CPB/DICT/SKK_M.CPD` を配置します。Mが標準の既定辞書です。
2. Lを使う場合は追加L辞書キットの `CPB/DICT/SKK_L.CPD` をSDルートへコピーします。Lは任意の追加配布物で、通常ZIPへの必須同梱ではありません。
3. フォントは別に通常ZIPの `fonts/CPB` から配置します。UF2へ辞書・フォント全体を埋め込みません。
4. Control Center → System → Input Settings → Dictionary、またはEditorメニュー → DictionaryでM／Lを選びます。表示名、filename、選択状態と利用状態を確認します。不在・不正・SD busyの辞書は新規選択できず、元の選択を保持します。
5. EditorのInput Mode → Kana Kanjiで、nihongo → Space → 日本語 → Enterを試します。taberu／kaku／yomuのSpace変換では「食べる」／「書く」／「読む」も選べます。Enterは確定だけを行い、次の独立したEnterが通常の改行／入力終了です。

送り仮名付き変換には更新したM／L辞書が必要です。旧CPBDICT v1辞書も送りなし完全一致変換に引き続き利用できます。同じfilenameへ更新済み辞書をコピーしてください。辞書を交換する際はUSB Storageへ明示的に渡し、CPBへ返却して再mountするか再起動してください。

配布済みの標準M／追加Lは、検索に必要な4KiBブロックをSHA-256で確認してから使用します。辞書全体の点検完了を待たずに変換できます。`READY / CHECKING`は変換を利用でき、入力待ちで残りを点検している状態、`READY`は全体の点検も完了した状態です。Program・設定・画像の通常保存、同じ辞書の再選択、M／Lの切替では有効な点検結果を再利用します。辞書の変更、SDの抜き差し・再mount・USB Storageへの受渡しでは結果を失効させます。BASIC実行中や文字列INPUTでは先行点検しません。

Dictionaryの `Check Selected Dictionary` は点検済みでも全体を読み直します。windowに点検段階と百分率を表示し、Escで取り消せます。独自辞書と旧辞書はCRC・全索引・UTF-8・候補の範囲を完全点検してから利用します。取消や失敗では元の辞書選択と未確定入力を保持し、失敗した検索の候補を確定しません。保存済みLが不在でも、選択を勝手にMへ書き換えず、かな入力を続けられます。詳細はシステムマニュアルの「入力設定と辞書選択」を参照してください。

文字列INPUTの専用案内は通常バー非表示・図形描画後も表示されます。空欄など未確定がない状態はF1 EN/KANAとF6 HIRA/KATA、未確定・候補中はF1〜F5の字種変換です。かな設定を保存した場合は最初のキーから表示されます。数値INPUTはEnglishです。終了時は直前の通常バー表示設定へ戻り、次のBASICプロンプトはEnglishで始まります。


辞書なし・SDなし・USB Storage使用中でも英数／かな入力と編集を続けられます。日本語fontがない場合は候補をplaceholderで表示し、確定する文字データは保持します。M／LはSKK-JISYOの送りなし・対応可能な送りあり項目から生成したGPL-2.0-or-laterの辞書データです。原辞書・COPYING・出典、tools/build_cpd.py、manifestの件数・サイズ・checksumと再生成情報を通常ZIPまたは追加Lキットに揃えます。firmwareとfontの既存licenseとは別です。

### 入力設定の引継ぎとBASICプロンプト

Control Center → System → Input SettingsでEditor Input ModeとProgram Input Modeを独立に設定します。両方ともEnglish／Hiragana／Katakana／Kana Kanjiを選べます。Editorを開き直すとEditor設定を復元し、Program Inputの設定変更はEditor設定を書き換えません。新しいBASICプロンプトはEnglish入力で始まり、日本語／全角入力の後に戻っても、直ちにLIST／RUN／EDITを半角英数で入力できます。

Ctrl+SpaceはEditor、文字列INPUT、BASICプロンプトで共通のかな漢字入力切替です。EnglishからはKana Kanjiへ、かなモードからはEnglishへ切り替えます。promptでの変更はその入力欄だけに適用し、保存済みEditor／Program Input設定を書き換えません。次のpromptはEnglishで開始します。Editor／文字列INPUTの変更は各専用設定へ反映します。数値INPUTと設定dialogはEnglishを維持します。

EditorのF1は未確定入力がなければSave、未確定中はひらがな変換です。BASICプロンプトのかなモードまたは未確定入力がある間はF1〜F5の文字種案内を表示し、Quick Load Keysを実行しません。候補窓は元の画面へ重ねて表示し、選択中は入力cursorと現在のBASIC>表示を一時的に消し、確定・取消後に復元します。Shift＋↑／↓は候補ページを移動し、選択行を維持します。TEXT16起動時のbannerも本文の先頭行から表示します。

RMBASIC.CFGの既存 `input_mode`／`last_kana_mode` はEditorの設定として引き継ぎます。Program Inputの設定がない旧CFGではEnglish、新しいDictionary設定がない場合はMが既定です。未知値は安全な既定値へ戻します。CFG保存失敗時はsessionで有効な変更と永続化失敗を区別して通知します。日本語source、UTF-8文字列、表示、保存／読込とSerialの完成UTF-8入力は保持します。数値INPUTでは符号・小数点・指数など従来の入力を使えます。

### Filesのメニュー操作

FilesのHOME（本体Shift+Tab）／Alt+C／Tabは一覧上の操作メニューを開きます。SDルートへ戻るにはGo to Rootを選びます。Escでメニューを閉じると元のdirectory、選択、scrollへ戻ります。Load／Run／Edit、Rename／Move、Delete、New Directoryなどの既存shortcutも利用できます。

## 10. リカバリ

起動しない、画面が乱れる、更新が途中で止まった場合は次を行います。

1. 電源を切り、SD カードを外します。
2. 物理 BOOTSEL で `RPI-RP2` を開きます。
3. 通常版 `CPokecombasic.uf2` を再書き込みします。
4. SD なしで起動を確認します。
5. 必要なら `RMBASIC.CFG` を退避して既定設定で起動します。

## 11. トラブルシューティング

### RPI-RP2が見えない

- 充電専用ではなくデータ通信対応ケーブルを使う
- BOOTSEL を押したまま接続する
- USB ハブを避けて PC へ直接接続する
- 別ポートまたは別ケーブルを試す

### SD NOT AVAILABLEと表示される

- PCで読めるか／FAT32か確認し、データを退避する。初期化は別カードでの切り分け後に検討する
- 電源を切って差し直す
- `Control Center → Storage → SD Card` で状態を確認する
- 別の SD カードを試す

### PSRAMがNOT AVAILABLEになる

通常機能はSRAM fallbackで継続できます。電源を入れ直し、装着状態を確認してください。診断はPSRAM内容を上書きするため、INTERNAL ProgramStoreやDirectStateなどpersistent clientが使用中の場合は安全のため拒否されます。必要なprogramを先にSDへ保存してください。

### 更新後に設定が不自然

`RMBASIC.CFG` を退避して起動し、既定設定で再現するか確認します。CPU、Wi-Fi、Bluetooth 接続、エディタ履歴は session-only です。

---

操作全般は `system-manual-ja.md`、BASIC 言語は `programming-reference-ja.md`、現在の制限事項は `release/v1.0-known-limitations.md` を参照してください。
