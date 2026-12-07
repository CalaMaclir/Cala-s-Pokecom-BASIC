# Cala's Pokecom BASIC System
## Version 1.0
## System Manual / システムマニュアル

本書は ClockworkPi PicoCalc 上の Cala's Pokecom BASIC（CPB）v1.0 の操作、設定、保存、通信、診断を説明します。BASIC 文法は `programming-reference-ja.md` を参照してください。

## 1. System Overview

CPB は PicoCalc 単体で BASIC プログラムを作成・実行・保存できる環境です。LCD、キーボード、SD、USB、Wi-Fi、Bluetooth、音声、External RTC / I2C を一つのシステムにまとめています。

起動後は `BASIC>` prompt が表示されます。空の prompt で HOME（Shift+Tab）を押すと Control Center、`EDIT` と入力すると Full-Screen BASIC Editor が開きます。

### ステータス表示

ステータス表示を有効にすると、画面上部の3行に次の情報を表示します。Legacy / TEXT16 共通です。

| 行 | 表示内容 |
|---|---|
| 1 | Version、プログラム名、SD、BAT（電池残量・充電状態） |
| 2 | 日時、Wi-Fi、Caps Lock |
| 3 | CPU、CON、RUN時間。右端は選択中の VM / Native |

右端の VM / Native は次の RUN に使用する設定です。Native 選択時は、実行した命令に応じて Native、Hybrid、VM のいずれかになります。実際の方式とVMに切り替えた理由はRUN結果のEngine表示で確認します。

BAT は最後に正常取得した残量・充電状態を表示します。入力待ち中は約2秒間隔で取得を要求し、値が変化すると表示を更新します。一時的な取得失敗やキーボードの通信復旧中も最後の値を保持し、起動後まだ正常取得していない場合は `BAT: --` と表示します。長時間通信できない場合、保持した値は現在の残量とは限りません。

## 2. Keyboardと共通操作

| 操作 | 機能 |
|---|---|
| Enter | 決定、BASIC行またはdirect commandの入力 |
| Esc | 戻る、キャンセル、実行中programのBREAK |
| Up / Down | 1項目移動、promptではcommand history |
| Shift+Up / Shift+Down | 対応一覧で1画面移動 |
| HOME（Shift+Tab）/ Alt+C | 空promptでControl Center、Editor／Filesでメニュー |
| Ctrl+Space | Editor／文字列INPUT／promptでEnglish→Kana Kanji、かな→English |
| F1〜F5 / Shift+F1〜F5 | Englishの空promptではQuick Load Keys、未確定中は文字種、Editorでは編集command |
| Alt+S | screenshotをSDへ保存 |

### Command history

`BASIC>` では直近24件を session 中だけ保持します。空行と連続する重複は登録されません。Up で過去、Down で新しい履歴へ移動し、履歴を開く前に入力していた draft へ戻れます。再起動すると消去されます。

## 3. Control Center

空の`BASIC>` promptでHOME（Shift+Tab）またはAlt+Cを押すとControl Centerを開きます。カテゴリ見出しと項目を同一画面に展開し、メニューlabelの`...`は使用しません。

```text
Files
Editor
    New Program
Program
    Save Program
    Save Program As
    Quick Load Keys
    Program Storage
    Execution Engine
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

Control Centerは現在の画面の上に枠付きwindowとして表示します。カテゴリを含むメニュー項目を上下にscrollし、Shift+Up／Shift+Down（本体のPageUp／PageDown）で1画面移動します。カテゴリ見出しは選択できません。子windowを閉じると親の選択位置へ戻ります。現在のLEGACY／TEXT16表示modeを保ち、窓の外の表示を残します。

- Up / Down: selectable itemを移動
- Shift+Up / Shift+Down: page移動が必要な一覧で使用
- Enter: open / execute
- Esc / HOME / Alt+C / Tab: back / exit

Network、Serial、Diagnosticsなどは同じ一覧のカテゴリ見出しで整理します。Serialの下のSerial Config／File Transferへカーソルを移動して開きます。

New Program、保存・上書き確認、Quick Load Keys、Program Storage、SD／USB Storage、Display／font／RGB、Audio、Wi-Fi／NTP／Web更新、Bluetooth、Console／Serial Config／File Transfer、Date / Time、Input Settings、Power / CPU、Board LED、Firmware、System InformationとPSRAM Diagnosticsの選択・結果画面もwindowを使用します。通信中の進捗と取消は同じ操作経路です。保存・通信・設定処理は既存の操作を使い、Save失敗・取消ではprogramを保持します。

### Windowの入力と専用画面

入力windowはEnglishで、Enterで決定、Escで取消、左右・Home／End・Backspace／Deleteで編集します。長い入力は入力欄だけ横scrollし、Wi-Fi passwordは伏せ字で表示します。空のpasswordもopen network用に決定できます。ファイル選択windowのHomeはSDルートへ移動します。通常の設定windowではHome／Alt+C／Tabで閉じます。Editor、BASIC／INPUT、ファイル名入力などの文字入力ではTab本来の処理を維持します。押し続けた決定・閉じるキーは親画面へ持ち越しません。

Filesの一覧とEditorの本文は専用全画面を使用します。PSRAMの再probe・破壊検査を開始するとwindowの背景保存を解放し、検査は専用画面で実行して結果をwindowに表示します。PSRAMが使える場合はwindow領域のgraphicsと文字を保存・復元します。PSRAMなし／保存失敗時は限定領域の文字shadowから復元し、任意のgraphics背景の完全保存は保証しません。

## 4. BASIC prompt

`BASIC>`ではDirect modeの実行、line number付きprogram編集、REPL commandを行います。interactive入力は191文字境界です。2,047文字logical lineはFull-Screen Editorまたは外部file経由で扱います。

新しいpromptはEnglish入力で開始します。EditorやProgram Inputでかな／漢字／全角英数を使った後も、promptへ戻ればそのまま`RUN`／`LIST`／`EDIT`／`SAVE`を半角英数で入力できます。その入力欄で日本語を使うときはCtrl+SpaceでKana Kanjiへ切り替えます。たとえばClassicの行番号と`PRINT "`を半角で入力し、Ctrl+Spaceで日本語を入力・確定した後、再度Ctrl+SpaceでEnglishへ戻し、閉じる引用符を入力できます。

promptの切替は入力欄のsessionだけに適用し、Editor／Program Input設定を変更しません。command実行後の次のpromptは再びEnglishで開始します。かなモードまたは未確定入力がある間は、下部にEditorと同じ `F1 HIRA F2 KATA F3 H-KANA F4 F-ALPHA F5 H-ALPHA` を表示します。未確定中のF1〜F5は文字種変換です。かなモードでは、空のpromptでもF1〜F10のQuick Load／Runは実行しません。Englishかつ未確定入力がない状態へ戻すと通常のQuick Load名を表示し、空promptのF1〜F10を使えます。Alt+E／Alt+R、historyとカーソル編集も利用できます。

文字列INPUTには、保存されたProgram Input Modeで最初のキーを押す前から入力専用の案内を表示します。未確定入力がない間は `F1 EN/KANA F6 HIRA/KATA`（F6は本体Shift+F1）、未確定入力・候補選択中は `F1 HIRA F2 KATA F3 H-KANA F4 F-ALPHA F5 H-ALPHA` です。Ctrl+Space、確定・取消、候補の開閉に追従し、候補選択中は入力カーソルを隠します。数値INPUTと英語固定dialogにはかな用の案内を出しません。

通常のFunction Key Barを非表示にしている場合や図形描画後も、文字列INPUTの間だけ下端8pxを予約します。通常バーの設定を変えず、入力開始位置が下端にある場合は通常のスクロールで位置を確保します。終了・取消・BREAK・errorでは候補を閉じて保存領域の所有権とカーソルを戻し、通常バーの表示設定へ復帰します。実行が続く間はQuick Loadを新しく描画・実行せず、BASICプロンプトへ戻ってからREPLが通常案内を管理します。


日本語の未確定表示と候補窓は、RuntimeのLEGACY／TEXT16表示modeを変えずに重ねて表示します。候補窓の外にある出力を保持し、候補選択中はpromptの点滅cursorを消します。候補確定または取消で入力欄へ戻ります。

Englishでの開始はRuntime／EditorのLEGACY／TEXT16表示とは独立し、日本語sourceやhistoryを半角へ書き換えません。UTF-8の保存／読込、PRINTの日本語表示とSerialの完成UTF-8入力は保持します。

主なcommand:

- `LIST`: current programを表示。BREAK／Esc／Ctrl-Cで途中停止でき、`[LIST BREAK]`の後にpromptへ戻る
- `RUN`: current programを実行。処理開始時に`RUN...`を表示する
- `LOAD "name"`: 読み込み開始時に`LOADING... (filename)`、成功後に`LOADED filename`を表示する
- `EDIT`: Full-Screen BASIC Editor
- `NEW`: programとDirect stateをclear
- `CLEAR`: Direct scalarだけをclear

空のpromptではAlt+Eが`EDIT`、Alt+Rが`RUN`、Alt+Cが`MENU`と同じ動作です。入力途中や設定dialogでは誤作動せず、入力中文字列を保持します。serial consoleでは文字commandを使用します。

長いprogramではLOADや初回RUNのcompileに時間がかかる場合があるため、進捗表示を先に出して操作を受け付けたことを示します。

### Execution Engine: VM / Native

Control Center → Program → Execution Engineで、次回のstored-program RUNをVMまたはNativeに設定します。Classic／Structuredの言語モードとは独立です。初期値はVMで、設定の保存に成功すると再起動後も保持します。Direct入力とPROFILEはVMを使います。

NativeはInteger演算・分岐・整数FOR／NEXT・整数配列、Singleの基本演算や配列の読み書きなどを生成コードで実行します。Doubleの変数・配列へのアクセス、型変換、数学関数などには共通処理を利用します。SD上のテキスト・CSV入出力など、VMが担当する処理を終えると、次に生成済みの命令からNativeを再開できます。エラーやBREAKの処理は共通で、ファイル命令やプログラム全体をやり直しません。

生成コードはRUNごとに内部SRAMへ確保し、コード領域の上限は64 KiBです。全体を生成できない場合はループを優先し、それ以外の部分をVMで実行します。実行中に配列などの確保に失敗したときは、生成コードを解放して失敗した確保だけを再試行する場合があります。対応する命令がない場合や、生成コードを利用できないCPU・メモリ条件ではVMを使います。生成コードと命令位置の対応表はRUN終了時に解放し、PSRAM上では実行しません。

RUN結果の `Engine` は実際に使った方式を表示します。生成コードやそのヘルパーに加え、VMでも命令を実行したときは `Hybrid` と表示します。`[IL] Native / Helper / VM` は各経路で処理した命令数、`Compiled` は生成コードの入口数です。`(partial)` はプログラムの一部を生成したこと、`(SRAM reclaimed)` はRUN中に生成コードを解放したことを示します。`[RUN]` は実行時間、`[Native compile]` は生成時間です。

## 5. Program Storage

Program StorageにはAUTO、SD CARD、INTERNAL RAMがあります。

| backend | 最大行数 | 1行本文 | 特徴 |
|---|---:|---:|---|
| INTERNAL RAM / PSRAM | 1,024 | 2,047 | SD不要、高速編集、電源断で消える |
| INTERNAL RAM / SRAM fallback | 256 | 191 | PSRAMなし／claim不可時の互換mode |
| SD CARD | 1,024 | 2,047 | 永続、transactional working source |

PSRAM利用時のINTERNALはSDと同じsource容量です。約2 MiBのtext slot領域とcompact indexを使い、行挿入・削除時は本文全体ではなくindex metadataを移動します。

SDの大規模programをINTERNALへ切り替える場合も、1,024行・2,047文字の範囲なら内容を保持したまま移行できます。実機では1,024行stress programと2,047文字行をSDからINTERNALへ移し、編集・RUNを確認しています。

PSRAMが利用できなければ256行×191文字SRAM backendへfallbackします。System Informationで現在のcapacityとPSRAM allocationを確認できます。

Direct modeと通常promptの入力bufferは191文字のままです。source backendの2,047文字対応とは別の制限です。

## 6. Storage Continuity

編集中programの状態をSDへ安全に退避し、異常終了や再起動後の復元候補として提示します。保存は temporary file と rename を使い、途中状態を current session として採用しにくい設計です。

復元候補が表示されたら内容と current file を確認し、Restore または Discard を選びます。USB Storage を開始する前には編集中内容を明示的に保存してください。

## 7. Files

一覧は属性欄5文字＋空白1文字＋名前です。通常ファイルは先頭6文字を空白にし、フォルダーと名前の位置を揃えます。サイズは右側に表示します。

```text
/sample/test
[DIR] games
[DIR] music
      mandel.bas
      julia.bas
```

未選択フォルダーは行末の余白まで専用配色、選択中は選択色を優先します。PROGRAMS／DIRECTORYとQuick Load／送信用pickerで同じ表示規則を使います。
SDルートからの表示パスは先頭 `/` 付き、rootは `/`。狭い欄はbasenameを優先してdirectory部分を `..` で省略し、削除・上書き確認では完全パスを複数行で表示します。表示整形は保存・実行・Quick Load割当を変更しません。最下部F-keyはbasenameのみです。


Files には2つのmodeがあります。

| Mode | 用途 | 主な操作 |
|---|---|---|
| PROGRAMS | BASIC program中心 | Enter LOAD、R RUN、E EDIT、N RENAME、Del DELETE、I INFO、F REFRESH |
| DIRECTORY | 現在フォルダーの全対象file | P PLAY/STOP、N RENAME、Del DELETE、I INFO、F REFRESH |

Left / Rightでmodeを切り替えます。両modeでフォルダーをたどれます。

| 操作 | 内容 |
|---|---|
| Enter（フォルダー） | 子フォルダーへ移動 |
| Esc / Backspace | 親へ移動。ルートでは終了 |
| HOME（本体Shift+Tab）/ Alt+C / Tab | 一覧上の操作メニューを開く／閉じる |
| M | フォルダー作成 |
| N | ファイル／フォルダーの改名・移動 |
| Delete | 確認後に削除。空でないフォルダーは拒否 |
| I / F | 完全パス・種類・サイズ情報／再一覧化 |

一覧は128項目ごとのバッチで、上下端から次／前へ移動できます。並び替えはバッチ内です。ロード前に未保存ソースのSave／Discard／Cancelを選びます。現在プログラムや親フォルダーの改名はsessionの保存先へ反映し、失敗時は元の名前への復旧を試みます。

### Filesメニュー

HOME／Alt+C／Tabで現在の一覧を背景に残す操作窓を開きます。Up／Downは選択できる項目だけを移動し、Enterで実行、EscまたはHOME／Alt+C／Tabの再押下で閉じます。開閉だけでは一覧を再scanせず、元のdirectory、mode、batch、選択、scrollを保持します。

| 項目 | 対象と内容 |
|---|---|
| Open Directory／Load Program | directoryを開く／BASICを読み込む |
| Run Program／Edit Program | 選択したBASICを実行／編集 |
| Rename / Move | 選択したfile／directoryの改名・移動 |
| Delete | 確認後に削除。確認の既定はCancel、directoryは空の場合のみ |
| New Directory | 現在directoryへ新しいフォルダーを作成 |
| File Information／Refresh | 選択fileの情報／一覧の明示的な再scan |
| Show Directory／Show Programs | 表示mode切替 |
| Go to Parent／Go to Root | 親directory／SDルートへ移動 |
| Play Audio／Stop Audio、Pause Audio／Resume Audio | 対象音声と現在の再生状態に応じて操作 |
| System Information | 共通のread-only状態表示 |
| Preview BMP | 選択したBMPを画面内に表示 |
| Update CPB | SDの通常CPB UF2を検査し、二回の確認後に更新 |
| Send via Bluetooth／Receive via Bluetooth | Bluetooth Filesカテゴリから1件送信／現在のfolderへ受信 |
| Return to Files | 操作窓を閉じて一覧へ戻る |

HOMEはメニュー入口です。SDルートへ移動するにはGo to Rootを選びます。Program / Directory、File Operations、Browser、Audioは非選択の見出しです。対象なし、fileの種類、SD利用状態などに応じて利用できない操作は無効になります。従来shortcutとメニューは同じ操作を使い、Load／Run／EditのSave／Discard／Cancel保護、保存失敗・取消時の元Program保持を維持します。FキーによるQuick Load Keys登録も利用できます。

情報表示やメニューの開閉だけではAudioを停止しません。Audio再生中の最初のEscは停止だけを行い、同じ押下でメニュー取消、親directory移動、Files退出を続けません。次の独立した押下から通常操作へ戻ります。

### BMPプレビュー

FilesでShow Directoryへ切り替え、BMPを選択し、HOME / Alt+C / Tabメニューの **Preview BMP（プレビュー）** を選びます。画面内へ縦横比を維持して縮小し、小さい画像は等倍で中央に表示します。ファイル名・幅・高さ・24bit・BI_RGB・DIB header長・上下方向を表示します。Esc / Backspaceで元のfolder、選択行、一覧位置へ戻ります。プログラム・変数・編集内容を変更しません。

Filesメニューのカテゴリ見出しは選択対象にならず、その配下の操作をインデントで区別します。System InformationとReturn to Filesは独立項目です。

対応形式は既存LOADIMAGEと共通の24bit BI_RGB（無圧縮）、DIB40 / 108 / 124、bottom-up / top-downです。縮小は最近傍法です。32bit、indexed color、RLE、bitfield、拡大・パンは非対応です。破損ヘッダー、長さ不足、サイズoverflow、SD読取失敗は理由を表示して戻れます。画像を開いてもBASICプログラムは実行されません。

### SDカードからCPBを更新する

FilesのUpdate CPBで通常UF2を検査し、二回の初期Cancel確認を経て更新します。手順、対応UF2、電源断からの復旧は導入マニュアルの「SDカードから更新する」を参照してください。BluetoothでUF2を受信しても更新は始まりません。

### Bluetoothファイル送受信

FilesのBluetooth Filesカテゴリから、保存済みSDファイルをBluetooth Classic OPP（Object Push、UUID 0x1105）で1件ずつ送受信します。BASIC statementを実行せず、編集中のプログラム・変数・dirty状態を変更しません。受信したBASは自動LOADされず、UF2も自動更新されません。

### Bluetooth：利用条件

- SDはCPBが所有し、USB StorageとBluetoothファイル転送、音声再生を停止していること。Wi-Fi接続自体は維持できます。
- 1ファイル32MiBまで。ファイル名は既存SD規則のASCII（英数字、空白、`_`、`-`、`.`）、folderを含むroot-relative pathは79文字まで。非対応文字や長い名前は切り詰めず拒否します。BAS本文の日本語はそのまま転送します。
- 同時転送、folder一括転送、再開、相手のfolder閲覧、任意ファイル削除はありません。標準OPPを利用し、BLE専用アプリを要求しません。
- Bluetoothキーボードとは接続を共有できません。一時切断の確認はCancelが初期選択です。進む場合は本体キーボードを使います。bondを保持し、リンク終了後に元キーボードへ再接続を試みます。
- 新規pairingの数値照合もCancelが初期選択です。双方のコードを比較して明示承認します。旧PIN専用機器とのファイル通信は非対応です。

WindowsやmacOSの標準OPPファイル転送機能を利用します。相手のOS・Bluetooth adapter・設定によって利用可否や動作が異なります。Androidは機種・OS・共有アプリ・MIMEに依存し、任意binaryを受け取れない場合があります。CPBはBAS/TXTをtext/plain、BMPをimage/bmp、その他をapplication/octet-streamとして送ります。UF2のTypeを画像へ偽装しません。iPhone/iPadの標準OPP転送は対象外です。AirDropやQuick Shareは別方式です。

### Bluetooth：CPBから送信

1. 相手PCのBluetoothをONにし、検出可能にします。WindowsではBluetoothの「ファイルを受信する」、MacではBluetooth共有の受信設定を用意します。
2. FilesをShow Directoryへ切り替え、保存済みファイルを選択。HOME / Alt+C / Tab → Bluetooth Files → Send via Bluetooth。
3. 必要ならBluetoothキーボードの一時切断を明示承認。約6.4秒のClassic検索（最大8件）の後、相手を選びます。名前が得られなければBluetooth addressを表示します。
4. SEND SAVED FILE?で相手・ファイル名・サイズを確認。初期CancelからDown → Send → Enterで進みます。未保存Editor内容は自動保存しません。
5. OPPサービスを検査し、接続します。必要な数値照合を双方で承認します。非対応サービスや接続失敗は理由を表示します。
6. SENDINGの文字バー・割合・bytesを確認。相手の最終Success後はFILE SENT - CLOSING OBEX SESSIONとなり、OBEXの終了要求に相手がSuccessを返してからSEND COMPLETE - PEER CONFIRMEDになります。
7. Enter / EscでFilesへ復帰。folder・選択・scroll位置を保持します。

相手で保存済みでも最終応答を失った場合はCOMPLETION UNCONFIRMEDです。最終Successを受けても終了応答を確認できない場合はSENT - SESSION CLOSE UNCONFIRMEDです。どちらも自動再送・相手ファイル削除は行いません。

### Bluetooth：CPBで受信

1. Filesで保存先folderを開く。空folderでもHOME / Alt+C / Tab → Bluetooth Files → Receive via Bluetoothを選べます。
2. BLUETOOTH RECEIVE?に保存先を表示します。初期CancelからWait for file pushを明示選択します。
3. 必要なキーボード切断確認後、WAITING FOR FILE PUSHになります。この画面でだけ新規受信を受け付けます。待機は5分で終了し、残時間を表示します。先にこの画面を開いてからPCの送信操作を始めてください。
4. Windowsの「ファイルを送信する」、MacのBluetooth File ExchangeなどからCPB-PicoCalcへ1件送ります。必要な数値照合を双方で承認。
5. RECEIVE FILE?で相手address/name・ファイル名・サイズを確認。サイズ不明なら不明と表示します。初期CancelからReceiveを明示選択します。
6. 同名ファイルは別のOVERWRITE EXISTING FILE?で再確認します。こちらもCancelが初期選択です。現在のプログラム、内部programファイル、設定、session、転送stagingは上書きできません。
7. stagingへ保存し、完全なfinal Bodyとサイズを検査。flush / close / rename成功後にだけファイルを公開し、最終Successを返します。SAVED - FINISHING PEER SESSIONは保存済み・相手との終了処理中です。保存と最終応答の送信が済み、相手との通信終了を確認して受信完了になります。
8. 結果を確認しEnter / Escで元folder・選択anchor・scrollへ戻ります。SD内容が変わった場合だけ一覧を更新し、古いsnapshotで上書きしません。

### Bluetooth：進捗・取消・障害

検索、キーボード切断待ち、OPP検査、接続、pairing、受信待ち、送受信、保存後の最終応答とsession終了を区別します。転送中は20文字のプログレスバー・0〜100%・bytesを約5回/秒以内で更新します。サイズ不明ではbytesと活動表示だけです。100% bytesを最終成功と扱いません。

PCがpairingやサービス確認のため一度接続して切断する場合、ファイルの送信がまだ始まっていなければ受信待機を続けます。最初の5分の期限は延長しません。ファイルのPUTが始まった後の切断は失敗として表示します。PC側で再送する場合は、その失敗を確認してからReceive via Bluetoothをもう一度選んでください。

Esc / 戻るは切断要求として扱い、所有するstagingをcleanupします。受信確認は60秒、通常の通信停滞は30秒で失敗になります。pairingの数値照合も独立した60秒の確認期限があり、超過するとPAIRING TIMEOUTになります。短い保存commitは途中取消しません。カード抜去、容量不足、SDエラー、切断、timeoutは成功表示にせず元のファイルを維持する経路へ戻します。commit後の通信障害では保存済みファイルを消しません。

BTOPP.TMP / BTOPP.BAKが既にある場合は、新規受信を拒否します。第三者の残存ファイルを勝手に削除しません。FATのrename transactionは電源断時の自動復旧を保証しません。転送中sleep / Bluetooth OFFは転送ownerを中断してSD leaseを解放します。

SDからCPBを更新する場合は、受信完了後に従来のUpdate CPBを別途選び、全体検査と二回のCancel初期確認を通します。SDKのBluetooth TLV（flash offset 0x003FD000〜0x003FF000）と最終reserved sectorは、消去単位の丸めまで含め更新対象から除外します。CRCやOPPの完了応答は電子署名やファイルSHA-256照合ではありません。

### ファイル名とパス

- SDルート相対パスは区切りを含め最大79文字。表示用の先頭 `/` は内部名へ追加しません。
- 各成分はASCII英数字、`_`、`-`、`.`、内部空白を利用できます。
- 成分の先頭・末尾の空白／ドット、`..`、`.`成分、重複区切り、末尾区切り、バックスラッシュ、制御文字、非ASCII文字は禁止です。
- `/` はフォルダー区切りです。単独ファイル名には使用しません。
- program名は必要に応じて `.BAS` を補完します。

Filesの改名・作成dialogは現在フォルダー相対、先頭 `/` はルート相対です。LOAD／SAVE／DIR／FILESとSave Asはルート相対の完全パスを使います。例：`SAVE "GAMES/DEMO"`。保存先はFilesの表示フォルダーを移動しても変わりません。Serialの受信転送はルート直下の単一ファイル名を使用します。Bluetooth FilesはFilesで開いたfolderを受信先に使います。

Rename と Delete は current program への影響を考慮して処理されます。Delete は確認画面を表示します。大文字・小文字だけを変える rename は FAT の条件により制限があります。

## 8. Full-Screen BASIC Editor

起動方法:

- `BASIC>` で `EDIT`
- `Control Center → Editor`
- Files PROGRAMS で対象を選び `E`

Editor は program 全体の複製を作らず、現在行用の約2 KiB buffer と ProgramStore を使用します。長い logical line は 320×320 LCD の幅に合わせて折り返されます。Classicは行番号欄12文字＋本文41文字、Structuredは論理行番号5桁＋スペース2個＋本文46文字です。論理行番号は`00001`から始まり、各logical lineの最初のvisual rowだけに表示します。折り返しの継続行は番号欄を空白にして、本文の開始位置を揃えます。この番号はEditor表示専用で、BAS保存やLISTには付きません。

### Editorキー

| キー | 機能 |
|---|---|
| Arrow keys | 文字・visual row単位の移動 |
| Shift+Up / Shift+Down | 1画面移動 |
| HOME（本体Shift+Tab）/ Alt+C | Editorメニューを開く／閉じる |
| Ctrl+A / End | logical lineの先頭 / 末尾 |
| Tab | 次の4文字区切りまでスペースを挿入。1回のTabは1回のUndoで戻せる |
| Alt+U / Bluetooth Shift+Tab | Structuredの現在行を最大4 space Outdent |
| Alt+M | Structuredの対応block境界へ移動 |
| Alt+R | working rowを反映してEditorを終了し、そのままRUN。BASへ自動SAVEしない |
| Ctrl+Space | EnglishからKana Kanjiへ、かなモードからEnglishへ切替 |
| Backspace / Delete | 文字削除 |
| F1 | Save。現在名で保存し、未命名ならSave As。未確定中はひらがな変換 |
| F2 | Find |
| F3 | Next match |
| F4 | Undo |
| F5 | Insert Line |
| Shift+F1（F6） | Hiragana／Katakanaを切り替える |
| Shift+F2（F7） | Goto line／row |
| Shift+F3（F8） | Previous match |
| Shift+F4（F9） | Redo |
| Shift+F5（F10） | Delete Line（確認あり） |
| Esc | 終了。未保存なら確認 |

Enterは未確定入力がないとき、カーソル位置でlogical lineを分割し、論理行頭では前に空行を挿入します。Classicでは新しい行番号を指定します。Structuredでは行番号の入力は不要です。F5でも新しい行を挿入できます。Classicの番号は手動で指定し、自動再採番しません。先頭行が10なら、論理行頭でEnterを押して5の空行を前へ挿入できます。前行があれば「前行番号 < 新番号 < 現在番号」、途中分割では「現在番号 < 新番号 < 次行番号」を満たす必要があります。

論理行頭のBackspaceは前行へ、論理行末のDeleteは次行と連結します。Classicは前の番号を残し、GOTO等の参照先を自動変更しません。コロン・空白は自動追加しません。行長上限超過、不正番号、空き番号なし、キャンセルでは元の行を保持します。分割・連結は各1回のUndo／Redoで往復できます。

```text
00001  REM
00002  REM
```

Structuredの表示番号は論理行の先頭だけに付き、折り返し行の7文字欄は空白です。空行にも番号が付き、保存ソースへ表示番号を追加しません。

Alt+Mは`IF`／`END IF`、`FOR`／`NEXT`、`WHILE`／`WEND`、`DO`／`LOOP`、`SELECT CASE`／`END SELECT`、`FUNCTION`／`END FUNCTION`の対応先へ移動します。`ELSE`／`ELSEIF`／`CASE`／`CASE ELSE`では、それぞれを開始した`IF`／`SELECT CASE`へ移動します。文字列やcomment内のkeywordは対象外です。Alt+Uは本体キーボードで確実に使えるOutdentです。本体Shift+TabはKeyboard BIOSによってHOMEと区別できない場合があります。

Compile ErrorとRuntime Errorの両方を記録します。失敗後に`EDIT`またはControl CenterのEditorを開くと、変更していない該当Structured row／Classic行番号へ移動します。下部に`COMPILE ERROR AT ROW/LINE`または`RUNTIME ERROR AT ROW/LINE`を表示します。ソースの変更・LOAD・NEW・モード／filename変更で古い位置を無効にします。Direct実行、行情報やsourceなし、保存元ファイル削除済みの場合は通常位置で開きます。Last Errorは成功やBREAKでも記録を保持し、次の失敗で置換します。再起動すると消えます。

Structuredの行末でEnterを押すと既存の先頭空白量を次の行へ引き継ぎ、IF／FOR／WHILE／DO／SELECT CASE／FUNCTIONの開始は4 spacesを加えます。新しく入力したEND IF／NEXT／WEND／LOOP／END SELECT／END FUNCTIONやELSE／ELSEIF／CASE／CASE ELSEは、Enter時に対応する開始行へ揃えます。CASEはSELECTの1段内側、bodyはもう1段内側です。Enter＋整列＋次行indentは1回のUndoで戻せます。

開くだけ、カーソル移動だけでは書き換えません。既存の閉じる行が未編集ならその空白も維持します。途中位置のEnterは元のtextをそのまま分割します。Classicでは行番号付きの編集操作を使用します。文字列やREM／apostrophe commentはblockと誤認しません。構造が不正／対応開始行が不明なら無理に揃えません。Tab／Alt+Uで4文字単位のindent／Outdentを操作できます。SUB／END SUBはindentの対象になりますが、実行できる構文ではありません。

### Editorメニュー

HOME（本体Shift+Tab）またはAlt+Cで、コードを背景に残すポップアップを開きます。上部3行と下部4行を覆わず、ASCIIの6×8文字で表示します。Up／Downで項目を選び、Enterで決定します。Escは一段戻り、最上位では閉じます。MENU相当キーの再押下でも閉じます。

| 項目 | 内容 |
|---|---|
| Display | EditorのLEGACY／TEXT16をその場で切り替える |
| Input Mode | English／Hiragana／Katakana／Kana Kanjiを選ぶ |
| Dictionary | 標準M／追加Lの主辞書を選ぶ |
| Save | 現在名で保存。未命名ならSave As |
| Save As | 保存先を指定。既存fileは上書き確認 |
| Goto Line／Goto Row | Classicの行番号／Structuredのrowへ移動 |
| Return to Editor | 編集に戻る |

開閉だけでは本文、未保存状態、Undo履歴、cursor、viewportを変更しません。未確定入力はメニューの間も保持します。DisplayはEditorの表示設定であり、Classic／Structuredの言語mode、Runtimeの既定表示、RUN中のSCREENMODEを変更しません。表示幅を変えるとlogical cursorを保って折り返しとviewportを調整します。フォントがないときもplaceholderで編集を続けられます。

Save／Save Asを選ぶ前に未確定入力がある場合は、確定、取消、操作へ戻る選択を行います。未確定文字を黙って保存から除外しません。保存失敗や上書き取消でも本文、filename、未保存状態を保持します。PENDING INPUTの選択はCommit Input／Cancel Input／Return to Editorで、既定はReturn to Editorです。設定はControl Centerと共通の経路でRMBASIC.CFGへ保存します。CFGに書けない場合はsession内の変更と保存失敗を通知し、本文を失いません。

### ローマ字かな入力とかな漢字変換

EditorではCtrl+SpaceでEnglishとKana Kanjiを切り替えます。HOME／Alt+C → Input ModeでEnglish／Hiragana／Katakana／Kana Kanjiを選びます。未確定入力がないときのF1はSaveです。Shift+F1（F6）によるHiragana／Katakana選択も未確定入力がないとき利用できます。English中にShift+F1を押すとEnglishを維持して最後のかなだけを変更します。外部keyboardの独立F6〜F10も利用できます。本体ではShift+F1〜F5がF6〜F10に相当します。

Control Center → System → Input SettingsのEditor Input ModeとProgram Input Modeは独立です。Editorを閉じても設定は保持され、再入場時に復元します。文字列INPUTはProgram Input Modeで開始します。BASIC promptはEnglishで開始し、その入力欄のCtrl+Spaceによる切替で保存設定を書き換えません。未確定の読み、元ローマ字、文字種Form、候補と選択位置は入力sessionだけの状態で、別のEditor／INPUT／promptへ持ち越しません。数値INPUTはEnglish入力です。console INPUTは1 statementで1変数を読みます。文字列と数値を交互に読む場合も各変数型の入力方針を使います。

Ctrl+SpaceはEnglishからKana Kanjiへ、かなモードからEnglishへ切り替えます。Editor／文字列INPUTでは変更を各専用設定へ反映し、次回もその設定で始めます。未確定中もmodeは切り替わりますが、本文へ自動確定せず、読み・元ローマ字・文字種Formを保持します。候補中なら候補を閉じて読みへ戻します。Englishへ切り替えて次のASCII文字を入力すると、保持した読みとその文字を容量確認後にまとめて挿入します。再びKana Kanjiへ切り替えるだけなら、保持した読みを再変換できます。長押しのrepeatでモードを何度も反転しません。数値INPUTとEnglish専用dialogでは日本語モードへ切り替えません。

| ローマ字 | Hiraganaの確定結果 |
|---|---|
| nihongo | にほんご |
| konnichiha | こんにちは |
| gakkou | がっこう |
| kya／kyu／kyo | きゃ／きゅ／きょ |
| shi／si、chi／ti、tsu／tu | し、ち、つ |
| sha／sya | しゃ |
| kan'i | かんい |
| ltu／xtu | っ |
| 終端のn／nn | ん（余分な「ん」を付けない） |

Kana Kanjiは単語単位で変換します。標準辞書をSDの `/CPB/DICT/SKK_M.CPD` に配置し、`nihongo` と入力してSpaceを押すと「日本語」の候補窓を表示します。候補は日本語16×16／半角8×16で、コード欄の背景を残します。EditorのLEGACY表示でも候補窓は日本語を表示します。コード表示mode、上部3行／下部4行の6×8・53列classic案内と上下2段のfunction barは変更しません。

更新済みM／L辞書では送り仮名付き単語も同じSpaceで変換できます。`taberu` →「たべる」から「食べる」、`kaku` →「かく」から「書く」、`yomu` →「よむ」から「読む」を選べます。大文字やShiftによる境界指定は不要です。読み全体の完全一致候補を先に並べ、送りあり候補は語幹の長い順、同じkey内は原辞書順とします。入力した送り仮名を語幹候補へ連結し、完成文字列の重複を除きます。「かく」の名詞候補と「書く」は併存できます。

| 入力状態 | 操作 | 結果 |
|---|---|---|
| Kana Kanjiの読み | Space | 辞書検索して候補を表示 |
| 候補選択中 | Space／Up／Down | 次候補／前後候補へ移動。Spaceは末尾から先頭へ循環 |
| 候補選択中 | Shift+Up／Shift+Down | 前／次ページ。選択行を維持し、最終ページの不足分は末尾に合わせる。先頭・末尾では循環しない |
| 候補選択中 | Enter | 選択候補をまとめて確定 |
| 候補選択中 | Esc／Backspace | 候補を閉じ、元の読みへ戻す。この押下では読みを消さない |
| 読み入力中 | Enter | 現在表示している文字種で確定 |
| Hiragana／Katakanaの読み | Space | 読みを確定 |
| 読み入力中 | Esc／Backspace | 未確定文字を取消／末尾を編集 |

候補窓の表示中は入力カーソル、現在のBASIC>、BASIC promptや文字列INPUTで編集中の文字を一時的に隠し、閉じると現在の内容で復元します。過去の出力やINPUTのメッセージは保持します。Shift+上下に加え、PageUp／PageDownでもページ移動できます。SerialのShift+上下はCSI 1;2A／1;2Bに対応する端末で利用できます。

候補がない場合、SDなし、USB Storage使用中、辞書の不在・破損・読込失敗では通知して読みを保持します。Enterでかなを確定でき、Space連打で空白や一部の候補を本文へ入れません。候補中にローマ字を入力すると候補を閉じ、元の読みに追記します。送り仮名変換は単語内の境界候補と辞書keyによる候補生成です。厳密なSKK送り仮名block照合、完全な活用解析、任意の活用形の保証、文脈解析、文節の自動分割、候補学習、単語登録は行いません。候補が多い場合も自動確定せず、内容を確認して選びます。

未確定入力または候補がある間は、次のShiftなしキーで表示形式だけを変更します。候補から切り替えると、元の読み／元ローマ字から変換します。F4／F5は入力した英字の大小・記号を保持します。何度切り替えても元の入力は失われません。

| キー | 文字種 | nihongoの例 |
|---|---|---|
| F1 | ひらがな | にほんご |
| F2 | カタカナ | ニホンゴ |
| F3 | 半角カタカナ | ﾆﾎﾝｺﾞ |
| F4 | 全角英数 | ｎｉｈｏｎｇｏ |
| F5 | 半角英数 | nihongo |

Enterで表示中の結果を確定します。Kana KanjiでSpaceを押せば保持した読みから再検索します。未確定中のF6〜F10は無効です。下段のfunction barは上表のASCIIラベルへ変わり、確定・取消後に通常の編集ラベルへ戻ります。確定に使ったEnter、取消のEsc、文字種キーの長押しは、同じ押下で通常編集・入力終了・Editor退出を二重実行しません。独立した次の押下で通常操作へ戻ります。

読みは最大384 UTF-8 bytes、元ローマ字は384 bytes、未変換suffixは8 bytes、表示結果は1152 bytesです。確定先の行／入力bufferは既存のbyte上限に従います。不一致の英字、数字、記号は元のASCIIを保持します。Backspaceはcode point単位で、半角濁点も独立して編集します。拗音の末尾を消すと対応するローマ字prefixを保持します。たとえばkya→きゃ→Backspaceは「き」と元prefix「ky」を残し、続くuは「きう」です。

確定はUTF-8 byte容量を事前検査してまとめて挿入します。容量不足なら本文・cursor・未確定文字を保持し、部分挿入しません。PSRAMのUndoが利用できれば1確定を1回のUndo／Redoで戻せます。未確定表示、候補移動、文字種変更、取消だけでは本文やdirtyを変えません。表示modeは入力modeと独立し、LEGACYコード欄では従来のplaceholderを維持します。Save／Save As／RUN／入力mode変更の前はCommit Input／Cancel Input／Return to Editorで保留文字を扱います。選択候補もこのguardで確定できます。

BASICのkeyboard INPUTも共通の入力部品を使い、文字列INPUTはProgram Input Modeを参照します。INPUTのEnterは未確定があれば確定だけを行い、独立した次のEnterで回答を送信します。Ctrl+Spaceで文字列INPUTをEnglishからKana Kanjiへ切り替えられます。設定dialogと数値INPUTはEnglishです。空のpromptのF1〜F10はEnglishかつ未確定入力がないときQuick Load Keysとして使います。Editor／INPUT終了、正常END／STOP、BREAK、Runtime Error、Files／Control Center／設定dialogの終了後も、新しいpromptはEnglishで開始し、必要なときだけCtrl+Spaceで日本語へ切り替えます。

Serial consoleの候補はUTF-8で選択位置と操作案内を表示します。Serialの完成済みUTF-8は直接挿入し、ローマ字へ再変換しません。console routeは変えません。LINE INPUT #はSDの行読込であり、keyboard入力ではありません。日本語keyword／識別子は未対応です。

### 入力設定と辞書選択

Control Center → System → Input SettingsではEditor Input Mode、Program Input Mode、Dictionaryを選べます。EditorメニューのInput Mode／Dictionaryも同じ設定を使います。BASIC promptの開始モードはEnglishで、永続設定の対象ではありません。promptのCtrl+Space切替はその入力欄だけの状態です。

| 設定 | 選択肢と引継ぎ |
|---|---|
| Editor Input Mode | English／Hiragana／Katakana／Kana Kanji。旧CFGのinput_mode／last_kana_modeを引き継ぐ |
| Program Input Mode | 同じ4種類。旧CFGで設定がない場合はEnglish |
| Dictionary | 標準M／追加L。旧CFGで設定がない場合、未知値はM |

設定はRMBASIC.CFGへ保存します。保存失敗は通知し、session内の変更と次回起動への永続化を区別します。未知の入力modeは安全な既定値へ戻します。入力mode変更の未確定guardは本文／読みを保護し、取消で元の状態へ戻ります。

通常ZIPのMは `/CPB/DICT/SKK_M.CPD`、追加Lキットは `/CPB/DICT/SKK_L.CPD` です。Dictionaryでは表示名、filename、選択中と利用状態を確認します。不在・不正・SD busyの新規選択を拒否し、旧選択と読みを保持します。候補中の変更は候補を閉じて読みへ戻し、新辞書で再検索します。保存済みLが起動時に不在でも、選択を勝手にMへ変更せず、かな入力を続けられます。

配布済みの標準M／追加Lは、検索に必要な部分を確認してから利用します。辞書全体の点検が終わるまで変換を待つ必要はありません。`READY / CHECKING`は変換を利用でき、未操作時に残りを点検している状態、`READY`は全体の点検も完了した状態です。通常の選択では有効な点検結果を再利用するため、同じ辞書の選び直しやM→L→Mで不要な全体点検を行いません。

Dictionaryの `Check Selected Dictionary` を選ぶと、点検済みでも全体を読み直します。点検windowには `HASH`／`CRC`／`FULL CHECK` の段階と百分率を表示します。百分率は現在の段階の進捗で、段階が変わると最初から数えます。Escで取り消すと辞書選択と未確定入力を保持します。現在の辞書の再点検に失敗した場合は、古い点検結果を再利用しません。完了後は同じwindow内に結果を表示します。辞書の選択をsessionへ適用できたがCFGを保存できなかった場合は、`DICTIONARY APPLIED - CFG SAVE FAILED`で通知します。

辞書はSD上の索引で検索し、全体をSRAM／PSRAMへコピーしません。配布M／Lは、新たにSDから読む4KiBごとのSHA-256をfirmware内の照合値と比較し、一致したデータだけを索引・候補として使用します。RAMに保持する確認済みの2ブロックは再利用できます。未使用領域の点検はBASIC promptとEditorの入力待ちで少しずつ進め、BASIC実行中や文字列INPUTでは進めません。SDをほかの処理が使用している間は待機します。起動表示を点検待ちにはしません。

Program・設定・画像の通常保存では、有効な辞書の点検結果を維持します。辞書の更新・削除・名前変更、上位directoryの変更、書込み先が不明な操作、SDの抜き差し・再mount・USB Storageへの受渡しでは、該当する結果を失効させます。辞書の交換はUSB Storageの正規の受渡し後に行い、CPBへ返却して再mountしてください。filename・容量・更新日時やSD上の点検済み記録だけで確認を省略しません。

配布済みM／Lと異なる独自辞書・旧辞書は、CRC、全索引、UTF-8、候補位置・長さなどを完全点検してから適用します。旧送りなしCPBDICT v1辞書も利用できますが、送り仮名付き変換には更新したM／Lが必要です。未使用領域の破損はその部分を読むとき、または未操作時の点検で検出します。破損・読込失敗・媒体変更を検出した検索では候補を公開せず、入力中の読みを保持します。未使用領域もすぐに確認したい場合は全体再点検を実行してください。

### Undo / Redo

PicoCalc PSRAM が利用できる場合、Editor は256 KiBを履歴用に取得し、おおむね31件の coalesced Undo と31件の Redo を保持します。連続入力はまとめられる場合があります。Editor Historyはエディタを閉じると破棄されます。program本体の保存先はProgram Storage backendに従い、INTERNAL PSRAM modeではprogram source自体もPSRAM ProgramStoreに保持されます。

PSRAMがない場合も編集と保存は利用できます。F4 / F9 は無効で、状態行に理由が表示されます。

### 性能

カーソルだけの移動を部分再描画し、key repeat中の全画面描画を抑えます。SD viewport は1回の lease / open / close でまとめて読み出します。性能測定用 UF2 は通常利用向けではありません。

## 9. Quick Load Keys

F1〜F10 に `.BAS` と LOAD / RUN を割り当てられます。Englishの空promptで未確定入力がないときに押すと登録内容を実行します。かなモードまたは未確定入力がある間は入力用キーが優先されます。Editor が開いている間は Editor command が優先されます。

設定は `RMBASIC.CFG` の `[fkeys]` に保存されます。

## 10. Display

### TEXT16のスクロール

LIST / 長いPRINT出力ではLCDにある内容を16pixel単位で移動し、新しい行を描きます。Editorも上下移動でviewportが重なる場合は既存行を移動し、現れた行だけを描画します。画面が重ならないページ移動・編集・IME表示中は通常描画に戻ります。Status Area、Editorの上下案内、Function Key Barは固定位置に再描画します。新しいframebufferやPSRAM必須キャッシュは追加しません。


Backlight、Theme、Console foreground / background、status表示を設定します。Backlight は安全な下限を持ちます。screenshot は Alt+S でSDへ保存します。

## 11. Console

| Mode | 出力先 |
|---|---|
| LCD | PicoCalc LCD |
| SERIAL | USB CDC / serial console |
| BOTH | LCDとserialの両方 |

入力元と出力先は転送処理にも関係します。File Transfer の AUTO は、commandを開始した入力元を優先します。

## 12. Date / TimeとRTC

RTC source は AUTO、EXTERNAL、INTERNAL、OFF から選択します。External RTC はI2C経由で扱い、addressも設定できます。Wi-Fiが接続されている場合はNTPから時刻を取得でき、timezone offsetは分単位で指定します。

RTC hardwareが見つからない場合は `RTC N/A` と表示されます。配線、address、source設定を確認してください。

## 13. Audio Settings

Audioの音量設定は3層です。

| 設定 | 範囲 / 既定 | 対象 |
|---|---|---|
| Master | OFF、10〜100 / 70 | BEEP、PLAY、WAV、MP3、診断音 |
| WAV/MP3 | 10〜100 / 50 | file playback |
| PLAY | OFF、10〜100 / 100 | MML PLAY |

WAV / MP3 の出力ceilingは PLAY の2倍です。Masterはすべてに共通して最後に適用されます。

`Key Click` は OFF / SOFT / CLASSIC / SHARP、`Startup WAV` は起動時の `STARTUP.WAV` を制御します。

### WAV / MP3 playback

`WAVPLAY "filename"` は拡張子だけでなく内容を判定します。PCM WAV と MP3（44.1 / 48 kHz、mono / stereo）をstreaming再生します。Files DIRECTORYでは対象を選び `P` で再生・停止できます。

MP3開始時は必要に応じて200 MHzを自動要求し、停止後に元のclockへ戻ります。

## 14. Wireless LAN

2.4 GHz WLANへ接続します。Wi-Fi master stateはsession-onlyで、登録profileがあっても起動時は必ずOFFです。

`Known Networks`では最大5件のSSIDを管理できます。各profileは個別にEnable / Disable、Delete、Connect Nowを実行できます。独立したChange Password項目はありません。同じSSIDを`Scan & Add Network`でもう一度選ぶと、IP取得まで接続できた後にpasswordを更新し、Enable／Disable状態は維持します。Disabled profileは情報を保持しますが、Known Networksの手動接続と自動接続の候補にはなりません。ただしScan & Addで明示的に選んだSSIDへの接続・更新は実施し、Disabledの設定を維持したまま接続します。接続中profileをDisableまたはDeleteすると切断しますが、別profileへ勝手に接続しません。

`Scan & Add Network`は周辺APを5秒間観測してRSSI順で表示し、選択したSSIDを空きslotへ登録します。一覧の`K`は登録済みSSID（Disabledも含む）、`*`はsecured APを示します。secured APのpassword入力文字は小型画面で確認できるよう、そのまま表示されます。入力中は周囲から見られない場所で操作してください。保存後のpasswordはKnown Networks、System Information、debug log、serial statusには表示されません。同じSSIDを再登録した場合は新しいslotを消費せずpasswordを更新し、Enabled状態を維持します。5件使用中の新規SSIDは拒否されるため、先に`Known Networks`で不要なprofileを削除します。

`Scan & Add Network`は、secured APではpassword入力後、open APでは入力なしで、そのSSIDへの接続とDHCPによるIP取得まで実行します。IP取得成功後にprofileを保存し、`CONNECTED - PROFILE SAVED`を表示して接続を維持します。

password誤りや接続timeoutの場合は、同じSSIDのまま`Retry Password`で再入力できます。DHCP／IP取得や接続開始の失敗は`Retry`で同じpasswordのまま再試行できます。`Cancel`またはEsc／BREAKで終了すると、新規profileは作成せず、既存profileとpasswordも変更しません。IP取得待ちの途中でも中断可能です。接続失敗・中断後やWi-FiをOFF／ONした際は、残る切断処理の完了を待ってから次の接続へ進みます。

Wi-FiをONにするか`Auto Connect Now`を選ぶと、5秒間の観測結果からstrongest Enabled AP、つまりEnabled profileをRSSIの強い順（同値なら小さいslot順）に試します。5秒の観測後、無線側のscanが続いている場合は`FINISHING WIFI SCAN...`を表示し、終了してから接続を開始します。終了待ちが10秒を超えると`WIFI SCAN FINISH TIMEOUT`を表示します。接続・認証・DHCPが失敗すると次候補へfallbackし、全候補の失敗時は最後の接続errorを表示します。Scanとその終了待ち、接続・認証、DHCP待ち、NTP同期はEscまたはBREAKで中断できます。Scan driverを物理的に即時停止できない場合も画面操作へ直ちに戻り、driver内のscanが終了するまでは再scanを`SCAN BUSY - TRY AGAIN`として拒否します。Wi-Fi masterは起動ごとにOFFへ戻り、profileだけが保存されます。

接続後はNTPとFirmwareのWeb更新を利用できます。接続できない場合はSSID、password、2.4 GHz、電波状態を確認します。

`Set NTP Server`で時刻serverを変更できます。`Auto Time: ON`による接続後の自動同期、または`Sync Time Now`が失敗すると、`NTP SYNC FAILED`画面に失敗理由と設定serverを表示します。Wi-Fiが接続中なら`WI-FI STILL CONNECTED`を表示し、接続は継続します。任意のkeyで元menuへ戻れます。NTP失敗では時刻を更新しません。同期中のEsc／BREAKは中断として扱い、失敗画面は表示しません。

## 15. Bluetooth Keyboard

Bluetooth Classic HID / BLE HID Keyboard に対応します。Pair、Reconnect、Disconnect、Forget、JIS / US layoutを選択できます。Paired DevicesにはKeyboardとして登録された機器だけを表示します。

Bluetoothはkeyboard入力とFilesのOPPファイル送受信に使用します。同時利用はできず、転送開始時に明示同意した場合だけkeyboardを一時切断し、終了後に再接続を試みます。

## 16. Web更新

### Wi-Fiから更新する

Wi-Fiへ接続し、Control Center → Firmware → Update via Webから正式版はStable Release、登録済みの開発配布を使う場合はDevelopment Buildを選びます。未保存programは先にSave / Discard / Cancelで保護します。Current／LatestのVersion・Buildを確認し、CancelからDownloadへ選択を移して取得します。

更新情報のEd25519署名は内蔵公開鍵で必ず検証し、成功時に緑色の `Signature: VERIFIED` を表示します。これは更新情報の真正性の確認です。UF2本体は受信後にSHA-256、サイズ、機種、製品ID、Version／Buildを照合します。署名なし・不一致・未知の鍵は拒否します。署名付きの正式更新情報を取得できない場合は、更新を始めずに停止します。

Development Buildは登録者向けの暗号化配布です。受信鍵の準備は管理者からの開発配布案内と[Web更新ガイド](v1.0-web-update-user-guide-ja.md)を参照してください。既存の登録済み鍵はそのまま使えます。

ダウンロード中はFlashを変更せず、SDへ逐次保存します。Esc／Tabで取り消せます。保存後にSD読戻し・UF2検査と更新準備を行い、最後にCancel／Update CPBを選びます。初期選択はCancelです。書き込み開始後は中止できません。WRITE／VERIFYと再起動が完了するまで電源・SDを維持してください。

HTTPSの証明書・ホスト名・有効期間も必須検証します。時刻が無効ならNTPを試し、失敗時は停止します。USB StorageへSDを渡している間、SD異常、通信断では更新を開始しません。通常SD更新・USB BOOTSELは復旧手段として利用できます。



## 17. File Transfer

SerialのFile TransferのtransportはAUTO、USB CDC、UART0です。Bluetooth OPPはFiles → Bluetooth Filesから操作します。

| Protocol | Send | Receive |
|---|---|---|
| XMODEM | single-file | single-file |
| YMODEM | single-file | single / multi-file batch |

通信設定で、次のUART baudとRX modeを選択できます。

- UART baud: 115200／230400／460800／921600
- UART RX mode: IRQまたはRP2350 RX-only DMA

DMAはRX時のCPU負荷を低減します。転送速度はPC側ソフトウェア、保存先、通信条件により変わります。

YMODEMはclassic stop-and-wait protocolなので、UARTそのものの理論速度よりACK、storage、sender gap等が律速になることがあります。

## 18. USB Storage

SDカードをPCへUSB Mass Storageとして公開します。開始前にprogramと設定を保存してください。MSC中はCPBからSDへ通常アクセスできず、CPU profile切替も拒否されます。

終了後はPC側で安全な取り外しを行い、CPBメニューから停止してSDを再mountします。

## 19. Firmware

FirmwareにはUpdate via Web、Update from SD、Enter BOOTSEL、Rebootがあります。Web更新は第16章、SD更新は導入マニュアルを参照してください。Enter BOOTSELはRPI-RP2 modeへ移行します。通常版UF2を使用します。

## 20. Power / CPU

| Profile | Clock | 用途 |
|---|---:|---|
| ECO | 75 MHz | 低消費電力 |
| NORMAL | 100 MHz | 軽量処理 |
| FULL | 150 MHz | 起動時既定、通常利用 |
| EXP | 200 MHz | 高負荷、MP3、実験的 |

CPU profile切替時に必要ならCYW43関連のWi-Fi / Bluetooth / Board LED serviceを停止・再初期化します。利用者が先に手動停止する必要はありません。USB Mass Storage中、PSRAM診断や競合処理中は安全のため切替を拒否します。

CPU profileは保存されず、再起動時は必ず150 MHzへ戻ります。

## 21. Board LED

Pico 2 W のLEDはCYW43 deviceを共有します。OFF、ON、HEARTBEATを選べます。HEARTBEATは約1秒ごとに120 ms点灯します。CPU profile切替後も必要に応じて復旧します。

## 22. System Information

表示項目:

- CPB version / Build
- CPU clock、uptime、last RUN time
- Current program、dirty marker
- Program lines / current line capacity
- Console、SD、battery、Wi-Fi、RTC
- PicoCalc PSRAM容量、PIO state machine、bus clock
- PSRAM aggregate allocation
- Editor History / Program Store / SD Cache
- Direct State / Compiled Cache
- SD cache hit / miss
- Compiled Cache VALID / EMPTY、hit / miss
- DirectState PSRAM / SRAM fallback state

PSRAMは複数の機能で共有して利用します。INTERNAL ProgramStoreは通常約2 MiBをclaimし、Editor History、SD Cache、DirectState、Compiled Cacheと同時利用できます。VMのhot opcode実行は内部SRAMで行います。System InformationにはKeyboard I2Cの状態、error／consecutive／recovery count、startup phase、BIOS報告、SDA／SCL状態も表示されます。本体キーボード障害の記録にはこれらとuptime、USB給電状態を使用してください。

## 23. PSRAM Diagnostics

| Test | 範囲 | 用途 |
|---|---|---|
| Quick | 1 MiB | 短時間の基本確認 |
| Full | 検出全容量 | 全領域の確認 |
| 3-pass stress | 検出全容量×3 | 安定性確認 |

診断はPSRAM内容を上書きするため、persistent clientが存在する場合は安全のため拒否されます。INTERNAL ProgramStoreがPSRAMを使用している場合やDirectStateが保持されている場合は、必要なprogramを保存してstorage modeを変更し、Direct variableは`CLEAR`してから実行します。

SD read cacheとCompiled Cacheはdisposable clientなので、診断前に解放できます。起動時probeは末尾16 bytesだけを使用し、その領域はallocatorから予約されています。

## 24. RMBASIC.CFG

設定はSD rootの`RMBASIC.CFG`へ保存されます。主なkeyは次のとおりです。

```ini
[ui]
program_storage=AUTO
execution_engine=VM
status=on
backlight=255
board_led=HEARTBEAT
theme=0
console_fg=FFFFFF
console_bg=000000
console=BOTH
runtime_screen=LEGACY
editor_screen=LEGACY
text16_font=SHINOGO16.CPF
input_mode=english
last_kana_mode=hiragana
program_input_mode=english
program_last_kana_mode=hiragana
selected_dictionary=SKK_M.CPD

[rtc]
rtc_source=AUTO
rtc_address=0x51

[audio]
audio_volume=70
wav_volume=50
play_volume=100
key_click=SOFT
startup_wav=off

[bluetooth]
keyboard_layout=JIS

[wifi]
wifi_enabled=off
wifi_auto_rtc=off
wifi_timezone_minutes=540
wifi_ntp_server=pool.ntp.org
wifi_profile1_enabled=on
wifi_profile1_ssid=HOME
wifi_profile1_password=xxxxxxxx
wifi_profile2_enabled=off
wifi_profile2_ssid=MOBILE
wifi_profile2_password=yyyyyyyy
# profile3～profile5も同形式

[fkeys]
F1=DEMO.BAS,run
```

input_modeとprogram_input_modeはenglish／hiragana／katakana／kana-kanji、last_kana_modeとprogram_last_kana_modeはhiragana／katakana／kana-kanjiです。既存input_mode／last_kana_modeはEditor設定、新しいprogram_input_mode／program_last_kana_modeはProgram Input設定です。旧CFGにProgram Input設定がなければEnglishから始めます。selected_dictionaryはSKK_M.CPDまたはSKK_L.CPDで、設定なし／未知値はMです。Editor表示と入力設定はControl Centerと共通の設定経路を使います。新しいBASIC promptは設定にかかわらずEnglishで始まり、Ctrl+Spaceによる切替をCFGへ保存しません。

設定ファイルの値にかかわらず、起動時はCPU 150 MHz、Wi-Fi OFFです。Wi-Fi接続先はprofileとして保存します。保存済みpasswordはKnown Networks、System Information、debug log、serialへ表示しません。Scan & Addで入力している間だけ文字がvisibleです。

## 25. Troubleshooting

### EditorでUndoできない

System InformationでPSRAMを確認します。`NOT AVAILABLE`なら編集自体は可能ですがUndo / Redoは使えません。PSRAM利用時は大規模INTERNAL ProgramStore等の他clientとのallocationも確認します。

### 長い行を入力できない

`BASIC>` promptは191文字です。2,047文字lineはFull-Screen Editor、SD／INTERNAL PSRAM ProgramStore、またはPCで編集して転送します。

### INTERNALが256行・191文字になっている

PSRAMが利用できずSRAM fallbackになっています。System InformationとPSRAM Diagnosticsで検出状態を確認します。PSRAM利用時のINTERNAL capacityは1,024行・2,047文字です。

### LISTが長くて止めたい

BREAK、Esc、Ctrl-Cのいずれかで停止できます。停止すると`[LIST BREAK]`を表示してpromptへ戻ります。

### SDでStorage Busyになる

音声、USB Storage、file transfer、診断など同時にSDを使う機能を停止します。Files previewとProgramStoreはlease競合を避ける設計です。

### MP3が再生できない

44.1 / 48 kHz、mono / stereoのMP3か確認します。USB Storageを停止し、SD mountとCPU切替errorを確認します。

### CPU profileを切り替えられない

USB Mass StorageまたはPSRAMの排他的診断処理を終了します。通常のWi-Fi / Bluetooth / LEDはprofile切替時に自動的に再初期化されます。

### Wi-FiまたはBluetoothが戻らない

profile切替後に数秒待ちます。再接続に失敗した場合は各メニューから再接続し、最後に再起動します。

### RTC N/A

source、I2C address、配線、電源を確認し、I2C SCANでdeviceを確認します。

### PDFと画面の表示が違う

PDF表紙とSystem InformationのVersionが一致していることを確認してください。

## 26. Structured programの作成・編集

Control CenterのEditor > New ProgramからClassic BASIC／Structured BASICを選びます。未保存sourceがあればSave／Discard／Cancelを選択します。Structured新規作成後はEditorが開きます。EDITは現在sourceをそのmodeで開きます。promptのNEWはClassicを作成します。

Editor上部に[CLASSIC]／[STRUCTURED]を表示します。StructuredのROWはsource位置です。番号付き入力dialogを表示せず、Enterはカーソルで分割、論理行頭Enterは前へ空行挿入、行頭Backspace／論理行末Deleteは前／次行と連結します。colonは自動挿入しません。行末Enterに限り自動indentを補助します（上記参照）。F5は空行挿入、F4/F9はUndo/Redo、F7はrow移動です。保存／再LOADで空行とindentを保持します。Tabはカーソルのlogical columnを基準に次の4文字区切りまでスペースを挿入します。Tab文字自体は保存しません。行長上限に収まらない場合は一部だけ挿入せず、元の行を保持します。

Structuredがactiveなとき、promptの10 PRINTなどの番号付き入力はSTRUCTURED PROGRAM - USE EDITORで拒否し、sourceを変更しません。Direct statementとREPL commandは利用できます。LISTとBAS保存に仮想番号は付きません。外部fileもLOAD可能ですが、Classic／Structuredの混在は拒否します。空／空行だけのfileは現在sessionのmodeを保持します。

PSRAM INTERNAL／SDは1024行×2047文字、SRAM fallbackは256行×191文字です。session recovery、USB Storageからの復帰、file／parent-directory rename、Storage切替でもmodeを維持します。

長いpathは表示幅に応じbasenameと末尾directoryを優先して..で省略します。表示だけの短縮であり、実際のpathとQuick Load assignmentは保持します。最下部F-keyはbasenameだけを表示します。

配布ZIPの`examples/structured/`にデモprogramがあります。内容と実行方法は`examples/README.md`を参照してください。

session metadataが破損し復元候補を検証できない場合、作業sourceをRECOVER0000.BASなどへ退避して空sessionを開始します。Filesから確認／LOADしてください。退避できなければsourceを削除せずerrorを返します。


## 27. STANDBYと更新時のsession

STANDBY、POWER／Alt+P、System → Power / CPU → STANDBY NOWでRAMを保持した待機に入ります。本体キーで復帰します。USB Storage所有中は先にPCで取り外し、CPBへ返してください。LCDとキーボードのバックライトを消し、LCDもDisplay OFF／Sleep INへ移行し、復帰時に内容と明るさを戻します。

Keyboard BIOS更新は通常利用の必須条件ではありません。STANDBYは完全電源断ではなく、消費電力の定量保証はしていません。

session形式はversion 2です。Compiled Cacheはformat 10で、session形式とは別物です。形式不一致・CRC不一致・ソース変更はcache missとなり再compileします。更新前は必要なBASと設定をSD／PCへ保存し、復元候補の内容を確認してから採用してください。USB Storageからの復帰は再indexとcache失効を行い、source modeを維持します。


## 28. Diagnostics / Last Error

Control CenterのDiagnostics > Last Error / System、またはREPLのDIAGNOSTICSで開きます。System Informationと同じcollector／snapshot／Serial rendererを使い、Last Errorを含むpageから表示します。左右でpage移動、Rでsnapshot refresh、SでUSB CDC送信、EscまたはEnterで戻ります。大量の行はwindowの48 columnsにwrapして26行ずつ表示します。

Last Error: None、またはtype、message、program、source mode、Classic line／Structured row、FUNCTION、call depth、最大4件の内側からのFUNCTION trace、IL PC、error時uptimeを表示します。traceが深い場合は省略を明示します。error発生後にsnapshotを取得すれば、その記録をそのままSerialへ出せます。

Audio powerはOff／On／Idle grace (10 sec)／Ramping up／Ramping downを現在状態から表示します。無音時は10秒後にPWM rampを使って音声出力をOFFにします。Keyboardはcached status／last I2C error／recovery countを表示し、diagnosticsのためのBIOS問い合わせ、scan、I2C resetは行いません。SD再mount、Wi-Fi変更、Audio停止／開始、Serial設定変更、CPU Clock変更も行いません。

USB CDCがhostにopenされていない場合やX/YMODEM等がSerialを所有中の場合は送信を拒否します。snapshotをrefreshしない限り表示と送信は同じ取得内容です。途中切断はreport不完全の案内を表示します。Wi-Fi password／token／API keyをcollectorへ入れません。BASIC sourceのliteralに認証情報がある可能性を考慮し、source本文を共有用Serial reportへ含めません。source previewはエラー発生時のconsoleに表示します。

Free RAM / Heap、詳細Reset Reason／Watchdog状態など、取得できない情報はN/Aと表示します。Last ErrorはBASICのcompile／runtimeを対象とし、REPLのLOAD失敗、Audio、Keyboard等の個別errorは既存の専用表示を使います。

## 29. 未保存Programの保護

EditorとREPL上部のprogram名に付く `*` は未保存変更を表します。カーソル移動、RUN、runtime errorだけでは未保存になりません。同じClassic lineの再入力や存在しないlineの削除も変更として扱いません。

NEW、LOAD、F1-F10 quick LOAD/RUN、Filesから別programを開く操作、Control Center / Program StorageのNew Programは、未保存のprogramがあれば次の確認を表示します。

| キー | 動作 |
|---|---|
| S: Save | 現在のprogramを保存してから操作します。未命名ならSave Asで名前を入力します |
| D: Discard | 確認した操作の成功時に現在の変更を破棄します。LOAD失敗時は元programと未保存状態を維持します |
| ESC: Cancel | 操作を中止し、元のprogram / Files画面へ戻ります |

保存失敗時はprogramと未保存状態を維持し、errorを表示します。通常のSAVE、EditorメニューのSave／Save Asで再保存できます。Save As先に既存programがあれば上書き確認を行います。

EditorのESC終了はsourceを現在のProgramStoreに保持します。既存のSave / Keep Unsaved / Cancelを使用し、Keep Unsavedを選んでもsourceを捨てません。Editor内で保存した状態へUndoしたときは未保存表示が消え、Redoすると再び表示します。未保存の状態でEditorを開き直した場合は、入室時より前の保存内容までは追跡しません。

SD backendのediting session（RMBASIC.SESと専用work file）を復旧に使用します。次回起動時に有効なsessionを復旧して案内し、未保存の復旧sourceがあればAUTORUNより優先します。これは通常のBAS保存とは別です。周期的なAutosaveはありません。INTERNAL SRAM / PSRAMのsourceは電源断後の復旧対象ではないので、必要なprogramはSAVEしてください。

REPLの `INFO` は現在の状態を短く表示します。`LASTERROR` は直近のCompile / Runtime / Direct errorを再表示します。詳細はDIAGNOSTICSまたはSystem Informationを開き、SでUSB Serial Reportを出力できます。両commandともBASIC program内のstatementとしては使用しません。

`DATE$()` / `TIME$()` と文字列関数の構文・errorはProgramming Reference Manualの「日時・文字列関数」を参照してください。

## 30. Numeric Types

Singleはsuffixなし、Doubleは`#`、Integerは`%`、Stringは`$`です。Direct scalarは全4型を保持し、`CLEAR`で消去します。Direct arrayはcommandごとにresetします。Stored DATA／READ／INPUT、Structured FUNCTION／LOCALにも対応します。詳細はProgramming ReferenceのData Typesを参照してください。PSRAMはDirectStateとCompiled Cacheに利用し、Double／Integerの実行時追加領域は必要時だけSRAMに確保します。SRAM不足はOUT OF MEMORYです。

## 31. BASIC data file I/O

OPEN/PRINT #/INPUT #/LINE INPUT #/EOF/CLOSEはSD rootのdata fileを操作します。同時4本。OUTPUTは正常CLOSE/ENDで置換し、BREAK/errorでは元fileを保護します。APPENDは書込済み部分をrollbackしません。稼働中program、共通予約file、BASIC1..4.TMP/BAKは保護されます。Directは複数prompt間でhandleを保持します。CLOSE/CLEAR/NEW/LOAD/RUN/errorで解放します。open中はSD leaseを保持するためUSB Storage/転送/画像/SD audio等の競合operationはbusyになります。USB Storage切替前にCLOSEし、Host所有中のOPENはerrorです。構文・CSV上限はProgramming Referenceを参照してください。Cache formatは10です。

## UTF-8ソースとDisplay設定

BASの文字列とコメントはUTF-8でLOAD／SAVE／RUNできます。容量制限はbyte単位、cursor移動とBackspace／DeleteはUnicode code point単位です。Line Editorの挿入・履歴・再描画、Full-Screen Editorの移動・分割・結合・Find・Goto・Undo／Redo・Save／Save As・wrapはUTF-8境界を保ちます。不正UTF-8は表示でreplacement placeholderとなり、編集しないbyteはSAVE時も保持します。

TEXT16ではASCIIとU+FF61〜U+FF9Fの半角カナ類=1 column、漢字・ひらがな・全角文字=2 columnsです。ｶﾞは2 code pointsで2 columns、ガは1 code pointで2 columnsです。たとえばABC日本語は9 columnsです。右端に全角が収まらない場合は次行へ送ります。LEGACYは各Unicode文字を1つの従来placeholderとして扱います。検索はUTF-8文字列を使えます。ローマ字かな入力を利用できます。単語単位のかな漢字変換を利用できます。PC作成のBASやSerial terminalのUTF-8入力も使用できます。結合文字・絵文字sequenceはcode pointごとの編集です。

### Control Center → Display

| 項目 | 設定と用途 |
|---|---|
| Runtime Screen Mode | LEGACY／TEXT16。REPLとBASIC実行画面の既定mode |
| Editor Screen Mode | LEGACY／TEXT16。Full-Screen Editorのコード表示部分の独立設定 |
| TEXT16 Font | /CPB/FONTS/内のCRC検証済みCPFを選択 |

Runtime LEGACY／Editor TEXT16、その逆の組合せも使用できます。RMBASIC.CFGへ保存され、再起動後も復元します。旧設定に項目がなければ両方LEGACY、Shinonome 16 Gothicが既定です。起動時のbannerは、Status Areaの直下にある本文の先頭行から表示します。BASICのSCREENMODEはRuntime Consoleの一時的な表示指定です。REPLのRUN／Direct命令を終了、停止、BREAK、unhandled errorで終えた後も、最後の表示modeと出力を保持して次のpromptを表示します。保存したRuntime Screen Modeは次のRUN開始時に適用し、Editor設定を変更しません。同じ表示modeへの再設定だけでは画面をclearしません。明示的なCLS／SCREENMODEのclear動作は従来どおりです。Control Centerは現在のLEGACY／TEXT16画面にwindowを重ね、背景の表示modeを変更しません。

TEXT16 runtimeは半角40／全角20 columns。Status Area 24pxとFunction Key Bar 8pxを維持し、両方有効なら本文18行です。EditorのTEXT16はコード表示部分だけに適用します。コードは16行、半角40／全角20 columnsで、上部のタイトル・位置情報・操作説明3行と下部の状態・メッセージ・ファンクション案内4行は従来の6×8表示です。下部の案内は上段F6〜F10、下段F1〜F5の2行で、LEGACYと同じ6×8・53列の位置・寸法・配色を使います。F6〜F10は本体ではShift+F1〜F5で操作します。

### 日本語フォントとcache

SD rootにCPB/FONTS directoryを作成し、SHINOGO16.CPF（Gothic）やSHINOMIN16.CPF（Mincho）を配置します。TEXT16 Font画面の上下で選択、Enterで確定、左右でpage移動、Rで再scan、Escで戻ります。header／version／mapping／CRC不正はINVALID表示となり選択できません。選択前のpreviewはありません。

フォントは最初のTEXT16使用時だけ検証・読込します。両modeがLEGACYなら起動時に読みません。PSRAM FULLでは選択フォント全体をcacheし、通常描画でSDにアクセスしません。LEGACY／TEXT16の切替で再読込せず、SDを外してもcache済みの日本語を表示できます。フォント変更・再起動後は再読込が必要です。

PSRAMなし／領域不足では約4 KiBのSRAM LRU cacheを使い、未cache glyphをSDから読みます。SDがない場合もcache済みglyphは表示でき、その他はplaceholderとなります。ASCIIはbuilt-inで使用できます。SD・PSRAM・フォントなしでも起動できます。

System Information／INFOにはRuntime／Editor mode、選択Font、status、cache方式、cache使用bytes、glyph count、load時間（us）、hits／misses、SD read countを表示します。表示はsnapshotのみで、新規フォント読込やSD scanを起動しません。PSRAMのFont Cache allocationも確認できます。PSRAM diagnosticはFont Cache等のclient使用中には拒否されます。
