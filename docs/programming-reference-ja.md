# Cala's Pokecom BASIC System
## Version 1.0
## Programming Reference Manual / プログラミング・リファレンスマニュアル

for ClockworkPi PicoCalc  
with Raspberry Pi Pico 2 W

Copyright (C) 2026 Cala Maclir

---

本書はCPB v1.0の言語仕様を説明します。Classic／Structuredの対応バッジ、例、期待結果を各項目に示します。LOAD／SAVEはProgram用REPL command、LOADIMAGE／SAVEIMAGEは画像用BASIC statement、SAVE IMAGEは互換構文です。

## 1. BASIC Language Overview

CPB BASICは行番号付きClassic program、行番号なしStructured program、即時実行するDirect modeを持ちます。Structured programはEditorで作成・編集します。

Classic BASICとStructured BASICは、用途に応じて選択できます。Structuredの編集ではTabでindent、Alt+U（Bluetooth keyboardはShift+Tabも可）でOutdent、Alt+Mで対応blockへ移動、Alt+RでEditorから直接RUNできます。詳細はSystem Manualを参照してください。

```basic
10 PRINT "HELLO"
20 END
```

- keywordとidentifierはcase-insensitiveです。
- statementはcolon（`:`）で区切れます。
- commentは `REM` またはapostrophe（`'`）から行末までです。
- Classicのline numberは0～2,147,483,647です。
- 同じline numberの入力は既存lineを置換します。line numberだけなら削除します。
- programの保存上限はProgram Storage backendに従います。PSRAM利用時のINTERNAL RAMとSDはともに1,024行・本文2,047 charactersです。PSRAMなしのINTERNAL SRAM fallbackは256行・本文191 charactersです。
- `EDIT`でFull-Screen BASIC Editorを開けます。PSRAM INTERNAL／SDの2,047文字lineはEditorまたはPCで編集できます。Direct modeと通常prompt入力は191文字です。

## 2. Lexical Elements

| 要素 | 構文／範囲 |
|---|---|
| decimal number | `12`、`-3.5`、`.25` |
| hexadecimal number | `&HFF`、`&h20`。0～0x7fffffff |
| string literal | `"TEXT"`。quoteのescape syntaxはありません |
| identifier | 英字または`_`で開始し、英数字・`_`を続け、末尾に`#`・`%`・`$`を付けられる |
| string variable | 末尾`$`。例：`NAME$` |
| separator | colon `:` |
| expression separator | comma `,` |
| PRINT separator | comma `,` またはsemicolon `;` |

## 3. Data Types、Variables、Arrays

suffixなしの数値はSingleです。4型は同じstemで共存できます。

| 型 | 名前／literal | 保存形式 | 表示精度 |
|---|---|---|---|
| Single | `A`, `1.25` | IEEE binary32 (`float`) | 最大7有効桁 |
| Double | `A#`, `1.25#`, `1e100#` | IEEE binary64 (`double`) | 最大17有効桁 |
| Integer | `A%`, `16777217%`, `-2147483648%` | signed int32 | 整数10進表記 |
| String | `A$` | 文字列 | 文字列をそのまま表示 |

### Numeric Types: range and precision

| 型 | 数値範囲の目安 | 10進有効桁 | 正確な整数の範囲 |
|---|---|---|---|
| Single（32-bit） | 約±3.4E38 | 約7桁 | ±16,777,216 |
| Double（64-bit） | 約±1.8E308 | 約15～16桁 | ±9,007,199,254,740,992 |
| Integer（32-bit signed） | -2147483648 ～ 2147483647 | 全整数を正確に保持 | 左記全範囲 |

浮動小数点の「正確な整数の範囲」は、その範囲のすべての整数を連続して表現できる境界です。Singleの16,777,217は16,777,216へ、Doubleの9,007,199,254,740,993は9,007,199,254,740,992へ丸められます。PRINT／STR$の最大17桁表示はDoubleの10進精度が17桁あるという意味ではなく、保存値の往復に必要な表記です。Stringは数値型ではなく、数値範囲はありません。

Integer arithmeticの範囲外はINTEGER OVERFLOWとなり、符号付きC++ overflowに依存しません。Single／Double arithmeticのoverflow／underflowはIEEE浮動小数点の動作です。Integerへの変換は有限性と範囲を確認してから0方向へ切り捨てます。

数値promotionは **Double > Single > Integer** です。Integer同士の`+ - * MOD`、整数除算・bit操作はIntegerを保持します。Integer同士でも`/`と`^`はSingleを返します。比較とlogical operatorの真偽値はSingleの-1／0です。

Double operandが式の後半に現れる場合も式全体をDoubleとして評価します。Double代入先、Double parameter、Double RETURN、CDBLのargumentはDouble contextです。例：`A=4097:B=4097:C#=A*B-16785408`のC#は1です。Single variableへすでに保存した丸め誤差は回復しません。CSNG／CINTは明示変換の境界です。

Integer literalの小数・指数表記は非対応で、範囲は-2147483648～2147483647です。Integer literalはfloatを経由せず保存します。suffixなしの大きなliteralはSingleで丸められるので、正確な整数には`%`を付けます。hex literalは0～0x7fffffffです。Integerへの代入／parameter／RETURN／READ／INPUTは有限性と範囲を確認後、0方向へ切り捨てます。範囲外・NaN／InfinityはINTEGER RANGE ERRORです。CINTとfloorを返すINTは異なります。

Double数学関数はDouble context／argumentでDouble精度を使います。PRINT／STR$も精度を保持します。INPUTは指定型へ読み込み、DATAの`#`／`%`はREADまで保持します。READは数値型間の変換を許し、数値とStringの混在はREAD TYPE MISMATCHです。数値と文字列を混在して演算することはできません。ただし `+` は文字列連結にも使用します。

```basic
10 A=12.5
20 NAME$="CPB"
30 PRINT NAME$+" ";A
```

### DIM

**分類** 宣言statement

**構文** `DIM name[,name...]` または `DIM name(size[,size])[,name(size[,size])]...`

**説明** 4型のscalar宣言と1D／2D array確保に対応します。scalar DIMは既存値を初期化しません。array名のsuffixで要素型を指定します。

**例**

```basic
10 DIM A(99),M$(9,9)
```

**制限**

| 種類 | 合計上限 |
|---|---:|
| numeric array payload（全数値型共有） | 64 KiB |
| Single / Integer only | 最大16,384 cells |
| Double only | 最大8,192 cells |
| string array cells | 512 |
| string array element | 127 characters |

添字は0から指定sizeまでです。`DIM A(9)`は10要素を確保します。添字とsizeは数値expressionです。Direct modeのarrayはcommand完了後にresetされます。

## 4. Operator Precedence

同じ優先順位のbinary operatorは左から評価されます。指数演算 `^` もVersion 0.93でも左結合です。

| 優先順位（高→低） | operator |
|---:|---|
| 1 | primary、function call、parentheses |
| 2 | unary `+`、`-`、`NOT` |
| 3 | `^` |
| 4 | `*`、`/`、`\`、`MOD` |
| 5 | `+`、`-` |
| 6 | `<<`、`>>` |
| 7 | `=`、`<>`、`<`、`<=`、`>`、`>=` |
| 8 | `AND` |
| 9 | `XOR` |
| 10 | `OR` |

comparisonの結果はTRUE=-1、FALSE=0です。`AND` / `OR` / `NOT` はlogical operator（0以外を真とする）です。`XOR` だけは32-bit bitwise operatorです。operandは数値でなければなりません。

### 整数除算・ビット演算

| operator | 例 | 結果・意味 |
|---|---|---|
| `\` | `17.9\5.2` / `-17\5` | 3 / -3。各operandを0方向に整数化してから整数除算 |
| `<<` | `1<<4` | 16。32ビットでwrapする左シフト |
| `>>` | `-9>>1` | -5。符号ビットを保持する算術右シフト |
| `XOR` | `5 XOR 3` | 6。32-bit bitwise XOR |

4種類ともoperandをfiniteか確認し、小数部を0方向に切り捨て、signed int32範囲を確認してから演算します。NaN、Infinity、範囲外は`INTEGER RANGE ERROR`です。floatでは`2147483647`も`2147483648`に丸められるため範囲外です。最大の入力可能な正整数floatは2147483520です。

整数化後の除数が0なら`DIVISION BY ZERO`、`-2147483648\-1`は`INTEGER OVERFLOW`です。shift countも同じ変換を適用し、整数化後が0～31でなければ`SHIFT COUNT ERROR`です。左シフト結果とXOR結果はtwo's-complementのsigned int32として解釈します。右シフトのcount=0は元の値です。

**保存精度：** Singleのvariable／arrayは32-bit floatとして保存します。`A%`とInteger arrayはint32を直接保存し、`16777217%`や`2147483647%`も厳密です。Doubleはdoubleを直接保存します。Integer同士の加減乗算、単項negation、ABS、左shift、FOR incrementの範囲外はINTEGER OVERFLOWです。Singleの左shiftは32-bit wrapを保持します。Integer MODは整数剰余、Single／Double MODはfmodです。

Classic / Structured / Direct modeで同じ意味です。`2+10\3*4`は14、`1+2<<3`は24、`1<<2+1`は8です。

## 5. Assignment、PRINT、INPUT

### LET / Assignment

**分類** Assignment Statement  
**構文** `[LET] variable=expression`  
**説明** scalar variableまたはarray elementへ代入します。LETは省略できます。

```basic
10 LET A=10
20 A$="PICO"
30 A(2)=A*2
```

### PRINT

**分類** Output Statement  
**構文** `PRINT [expression[;|, expression]...]`  
**説明** expressionをconsoleへ出力します。argumentなしは改行します。semicolonで後続出力を連結し、commaはtabulated fieldへ進めます。行末semicolonは改行しません。

```basic
10 PRINT "X=";12
20 PRINT "A","B","C"
30 PRINT SPC(3);"OK"
```

### INPUT

**分類** Input Statement  
**構文** `INPUT ["prompt";] variable`  
**説明** consoleから1個のscalar variableを読み込みます。variableの型に従って数値または文字列へ変換します。文字列入力はSystem → Input SettingsのProgram Input Modeで始まり、Ctrl+Spaceでかな漢字入力を切り替えます。数値入力はEnglishです。Editorの入力設定と、Englishで始まる新しいBASICプロンプトから独立しています。
**例** `INPUT "NAME";N$`

## 6. Conditional and Loops

### IF ... THEN ... ELSE

**分類** Conditional Statement  
**構文** `IF expression THEN statement-or-line [ELSE statement-or-line]`  
**説明** 数値expressionが真のときTHEN側、偽のときELSE側を実行します。THEN／ELSEの後にはline numberまたは1個のinline statementを置けます。

```basic
10 IF A>0 THEN PRINT "PLUS" ELSE PRINT "ZERO OR MINUS"
20 IF A=1 THEN 100
```

### FOR ... NEXT

**分類** Loop Statement  
**構文** `FOR variable=start TO limit [STEP increment]` / `NEXT [variable]`  
**説明** numeric loopです。STEP省略時は1です。  
**制限** compile時のnesting上限は16です。

```basic
10 FOR I=1 TO 10 STEP 2
20 PRINT I
30 NEXT I
```

### WHILE ... WEND

**分類** Loop Statement  
**構文** `WHILE expression` / `WEND`  
**説明** expressionが真の間、bodyを繰り返します。  
**制限** compile時のnesting上限は16です。

### DO ... LOOP [UNTIL]

**分類** Loop Statement  
**構文** `DO` / `LOOP [UNTIL expression]`  
**説明** UNTILなしでは無限loop、UNTILありではexpressionが真になるまで繰り返します。  
**制限** compile時のnesting上限は16です。

```basic
10 DO
20 K=INKEY
30 LOOP UNTIL K=27
```

## 7. Branch and Termination（番号分岐はClassic専用）

| 名称 | 分類 | 構文 | 説明 |
|---|---|---|---|
| GOTO | Branch | `GOTO line` | 指定lineへ移動 |
| GOSUB | Subroutine | `GOSUB line` | subroutineを呼び出す |
| RETURN | Subroutine | `RETURN` | GOSUBの呼出元へ戻る |
| ON GOTO | Branch | `ON expression GOTO line[,line...]` | 1始まりのselectorで移動先を選択 |
| ON GOSUB | Subroutine | `ON expression GOSUB line[,line...]` | 1始まりのselectorでsubroutineを選択 |
| END | Termination | `END` | programを通常終了 |
| STOP | Termination | `STOP` | programを停止 |

BREAKは実行中programを停止し、background audioも停止します。END、STOP、通常のruntime errorはbackground audioを自動停止しません。

## 8. Timing and Input

### SLEEP

**分類** Timing Statement  
**構文** `SLEEP milliseconds`  
**説明** 指定時間待機します。background serviceを継続し、BREAKを受け付けます。  
**例** `SLEEP 100`

### PAUSE

**分類** Input Statement  
**構文** `PAUSE`  
**説明** 画面を変更せず通常keyを待ちます。

### INKEY

**分類** Numeric Function  
**構文** `INKEY` または `INKEY()`  
**戻り値** 入力なしは0、入力ありはkey code。  
**説明** non-blockingでkeyを読みます。

### TIMER

**分類** Numeric Function  
**構文** `TIMER` または `TIMER()`  
**戻り値** system startからの経過時間。

### INKEY Key Code

| key | code |
|---|---:|
| Enter | 0x0A |
| Carriage Return | 0x0D |
| Escape | 0xB1 |
| Left | 0xB4 |
| Up | 0xB5 |
| Down | 0xB6 |
| Right | 0xB7 |
| Home | 0xD2 |
| Delete | 0xD4 |
| printable ASCII | ASCII code |

physical keyboardとBluetooth HID keyboardはCPBの共通input code体系へ変換されます。

## 9. Numeric Functions

| 名称 | 構文 | 戻り値・説明 |
|---|---|---|
| ABS | `ABS(x)` | absolute value |
| INT | `INT(x)` | integer directionへの変換 |
| VAL | `VAL(string$)` | stringを数値へ変換 |
| RND | `RND` / `RND()` | pseudo-random number |
| RNDI | `RNDI(limit)` | integer random value |
| SIN | `SIN(x)` | sine |
| COS | `COS(x)` | cosine |
| TAN | `TAN(x)` | tangent |
| SQR | `SQR(x)` | square root |
| ATN | `ATN(x)` | arctangent |
| LOG | `LOG(x)` | 常用対数（底10）。x > 0 |
| LN | `LN(x)` | 自然対数（底e）。x > 0 |
| ASIN | `ASIN(x)` | arcsine。-1 <= x <= 1、戻り値radian |
| ACOS | `ACOS(x)` | arccosine。-1 <= x <= 1、戻り値radian |
| ATAN2 | `ATAN2(y,x)` | 2引数arctangent。引数順Y,X、戻り値radian |
| EXP | `EXP(x)` | exponential |
| PI | `PI` / `PI()` | π |
| RAD | `RAD(degrees)` | degreeをradianへ変換 |
| DEG | `DEG(radians)` | radianをdegreeへ変換 |
| SGN | `SGN(x)` | sign（-1、0、1） |
| MIN | `MIN(a,b)` | 小さい方 |
| MAX | `MAX(a,b)` | 大きい方 |
| CLAMP | `CLAMP(value,low,high)` | rangeへclamp |
| TIMER | `TIMER` / `TIMER()` | elapsed timer |
| INKEY | `INKEY` / `INKEY()` | non-blocking key input |
| I2CREAD | `I2CREAD(address,register)` | I2C read value |
| PLAYING | `PLAYING()` | PLAYがactiveなら真 |
| POINT | `POINT(x,y)` | graphics pixelがnon-blackなら真 |

`LOG`は底10の常用対数、`LN`は自然対数です。

`LOG` / `LN`のx<=0、`ASIN` / `ACOS`の範囲外、これらの関数や`ATAN2`への非finite入力は`DOMAIN ERROR`です。`ATN(x)`は1引数arctangentです。`ATAN2(0,0)`は0となります（signed zeroは標準atan2に従います）。

functionを式として使用する場合、zero-argument function以外はparenthesesが必要です。

```basic
10 A=MAX(ABS(-5),INT(2.9))
20 PRINT SIN(RAD(90))
```

## 10. String Functions

| 名称 | 構文 | 戻り値・説明 |
|---|---|---|
| STR$ | `STR$(number)` | 数値の文字列表現 |
| LEN | `LEN(string$)` | character数 |
| CHR$ | `CHR$(code)` | codeから1文字を作る |
| ASC | `ASC(string$)` | 先頭文字のcode |
| LEFT$ | `LEFT$(string$,length)` | 左からlength文字 |
| RIGHT$ | `RIGHT$(string$,length)` | 右からlength文字 |
| MID$ | `MID$(string$,start[,length])` | startから部分文字列 |
| INSTR | `INSTR(string$,find$)` | 部分文字列の位置 |
| STRING$ | `STRING$(count,string$)` | stringをcount回反復 |
| SPC | `SPC(count)` | count個のspace |
| TAB | `TAB(column)` | PRINT用tabulation string |

```basic
10 A$=MID$("PICOCALC",5,4)
20 PRINT LEFT$(A$,2);STRING$(3,"!")
```

## 11. Graphics Reference

physical LCDは320×320 pixelです。virtual coordinateは`SCREEN`で定義し、縦横比を保ってLCD中央へmappingされます。

| 名称 | 構文 | 説明 |
|---|---|---|
| SCREEN | `SCREEN [width,height]` | virtual screenを設定。引数なしは640×480 |
| CLS | `CLS` | graphics screenをclear |
| COLOR | `COLOR palette` / `COLOR r,g,b` | drawing colorを設定 |
| COLORHSV | `COLORHSV h,s,v` | HSVからdrawing colorを設定 |
| PSET | `PSET x,y[,color]` | pixelを描く |
| LINE | `LINE x1,y1,x2,y2[,color]` | lineを描く |
| LINE | `LINE -x,y[,color]` | current graphics pointからlineを描く |
| CIRCLE | `CIRCLE x,y,r[,color]` | circleを描く |
| BOX | `BOX x1,y1,x2,y2[,filled[,color]]` | rectangleを描く |
| PAINT | `PAINT x,y[,color]` | closed regionをflood fill |
| POINT | `POINT(x,y)` | pixel query |
| FLUSH | `FLUSH` | graphics bufferをLCDへ反映 |
| GLOCATE | `GLOCATE x,y` | graphics text cursorを設定 |
| GPRINT | `GPRINT expression[,expression...]` | graphics textを描く |
| LOADIMAGE | `LOADIMAGE filename$[,x,y]` | 24-bit BMP読込 |
| SAVEIMAGE | `SAVEIMAGE filename$[,x1,y1,x2,y2]` | BMP保存・正式構文 |
| SAVE IMAGE | `SAVE IMAGE filename$[,x1,y1,x2,y2]` | SAVEIMAGEの互換構文 |

COLORのRGB componentは0～255、COLORHSVのhはdegree、s/vは0～1です。PAINTはfill対象が確定しない場合、または領域が大きい場合に時間を要します。

```basic
10 SCREEN 320,320:CLS
20 COLOR 255,255,255
30 LINE 0,0,319,319
40 CIRCLE 160,160,80
50 FLUSH
```

## 12. PCG Reference

### GDEF

**分類** Graphics Statement  
**構文** `GDEF "character"="hexdata"` / `GDEF "character"=""` / `GDEF CLEAR`  
**説明** printable ASCII 0x20～0x7Eに8×8 PCG glyphを定義します。

mono PCGは16 hex digits（8 rows×1 byte）です。bit 7がleft pixelです。set bitはcurrent COLOR、clear bitはbackgroundを描きます。

```basic
10 GDEF "A"="183C66667E666600"
20 GLOCATE 20,20:GPRINT "A"
```

128 hex digitsでは64個のpalette index byteによるindexed-color PCGです。index 0はtransparentです。

### GPALETTE

**分類** Graphics Statement  
**構文** `GPALETTE index,r,g,b` / `GPALETTE index,rgb24` / `GPALETTE RESET`  
**説明** indexed-color PCGのpaletteを設定します。indexは1～255です。

```basic
10 GPALETTE 8,18,38,84
20 GPALETTE 9,&H1ED6FF
30 GPALETTE RESET
```

## 13. Audio Reference

### BEEP

**分類** Audio Statement  
**構文** `BEEP frequency_hz,duration_ms`  
**範囲** frequency 20～20,000 Hz、duration 1～60,000 ms。  
**例** `BEEP 880,150`

### PLAY

**分類** Audio Statement  
**構文**

```text
PLAY voice1$[,voice2$[,voice3$]]
PLAY PAUSE
PLAY RESUME
PLAY WAIT
PLAY STOP
PLAYING()
```

最大3 voiceです。PLAYはbackgroundで開始します。PLAY WAITは完了まで待機します。PLAY STOPはMML playbackを停止します。

### MML

| token | 意味 |
|---|---|
| `Tn` | tempo、32～400 |
| `On` | octave、0～8 |
| `Ln` | default note length。1、2、4、8、16、32 |
| `Vn` | level、0～15 |
| `C D E F G A B` | note |
| `R` | rest |
| `#` / `+` | sharp |
| `-` | flat |
| `<` / `>` | octave down / up |
| number | note length |
| `.` | dotted note |

MMLは1 voiceあたり384 charactersまでです。

```basic
10 PLAY "T120O5L8V12 CDEFGAB>C","T120O4L4V8 CEGC"
20 PLAY WAIT
```

### WAV / MP3

| 名称 | 構文 | 説明 |
|---|---|---|
| WAVPLAY | `WAVPLAY "file"` | background WAV / MP3 playback開始 |
| WAVPAUSE | `WAVPAUSE` | playbackをpause |
| WAVRESUME | `WAVRESUME` | playbackをresume |
| WAVSTOP | `WAVSTOP` | playbackを停止 |

file内容からformatを判定します。対応formatは次のとおりです。

- RIFF/WAVE PCM（format 1）、8/16-bit、mono/stereo、11,025／22,050／44,100 Hz
- MP3、44,100／48,000 Hz、mono/stereo

compressed WAV、24-bit WAV、48 kHz WAV、対応外sample rateのMP3は対象外です。MP3再生時は必要に応じてCPU 200 MHzへ自動移行し、停止後に元のprofileへ戻ります。

BREAKはPLAY/WAVを停止します。END、STOP、通常のruntime error後もbackground audioは継続します。

## 14. I2C Reference

### I2C SCAN

**分類** I2C Statement  
**構文** `I2C SCAN`  
**説明** 7-bit addressをscanします。

### I2CREAD

**分類** Numeric Function  
**構文** `I2CREAD(address,register)`  
**説明** external I2Cから1 byteをreadします。

### I2CWRITE

**分類** I2C Statement  
**構文** `I2CWRITE address,register,value`  
**範囲** address 0x08～0x77、register 0～255、value 0～255。

```basic
10 I2C SCAN
20 V=I2CREAD(&H51,&H02)
30 I2CWRITE &H20,&H01,&HFF
```

## 15. Other BASIC Statements

| 名称 | 構文 | 説明 |
|---|---|---|
| LOCATE | `LOCATE column,row` | console text cursor位置を設定 |
| RANDOMIZE | `RANDOMIZE [seed]` | pseudo-random sequenceを初期化 |
| REM | `REM text` | comment |
| ' | `' text` | comment |

## 16. REPL Command Reference

以下はBASIC statementではなく、`BASIC>` promptで実行するREPL commandです。

| command | 構文 | 説明 |
|---|---|---|
| EDIT | `EDIT` | Full-Screen BASIC Editorを開く |
| LIST | `LIST` | current programを表示。BREAK／Esc／Ctrl-Cで途中停止 |
| RUN | `RUN` | current programを実行。開始時に`RUN...`を表示 |
| NEW | `NEW` | program、Direct scalar、current filenameをclear |
| CLEAR | `CLEAR` | Direct scalarをclear |
| CLS | `CLS` | console／graphics画面をclear |
| LOAD | `LOAD "name"` | BASIC sourceをload。開始時に`LOADING... (filename)`を表示 |
| SAVE | `SAVE` / `SAVE "name"` | current fileへsave／Save As |
| FILES | `FILES ["directory"]` | SDのBASIC一覧。省略時はroot、指定時は相対directory |
| DIR | `DIR ["directory"]` | SDのfile／directory一覧 |
| SD | `SD` / `SD STATUS` / `SD REMOUNT` | SD status／remount |
| SCREENSHOT | `SCREENSHOT ["name"]` | LCD BMPをSDへ保存 |
| XRECV | `XRECV "name"` | XMODEM receive |
| XSEND | `XSEND "name"` | XMODEM send |
| YRECV | `YRECV` | YMODEM receive |
| YSEND | `YSEND "name"` | YMODEM send |
| DATE | `DATE [yyyy-mm-dd]` | date表示／設定 |
| TIME | `TIME [hh:mm:ss]` | time表示／設定 |
| DATETIME | `DATETIME` | dateとtimeを表示 |
| SERIAL | `SERIAL ...` | serial route設定表示／変更 |
| CONSOLE | `CONSOLE LCD ONLY`等 | console mode変更 |
| PROFILE | `PROFILE ...` | execution profile表示／制御 |
| STANDBY | `STANDBY` | RAM保持待機 |
| MENU | `MENU` | Control Centerを開く |
| HELP | `HELP` | command概要 |

プログラムファイルはpromptの`LOAD`／`SAVE`で扱い、画像ファイルはBASICの`LOADIMAGE`／`SAVEIMAGE`で扱います。画像命令はprogram内でもpromptでも同じ構文を使えます。`SAVE IMAGE`は画像保存の互換構文です。`EDIT`はprogram内には記述できません。

数値配列はSingle・Double・Integerを合計したpayloadで64 KiB、文字列配列は別枠で64 KiBを共有します。必要量だけ内部SRAMへ確保し、ERASEとRUN終了で解放します。単一型だけならSingle／Integerは16,384要素、Doubleは8,192要素、Stringは512要素です。添字は0始まりなので、例えばIntegerの最大単一次元は `DIM A%(16383)` です。2次元は両次元の要素数の積で計算します。実際の空きSRAMによっては上限前にOUT OF MEMORYになります。PSRAMへ配列を逃がしません。

### Execution Engine: VM / Native

Control Center → Program → Execution Engineで、次回のstored-program RUNをVMまたはNativeに設定します。Classic／Structuredの言語モードとは独立です。初期値はVMで、設定の保存に成功すると再起動後も保持します。Direct入力とPROFILEはVMを使います。

Nativeは整数・Singleの演算や配列処理を生成コードで実行します。Doubleや型変換などは共通の処理を呼び出します。SDファイル命令はVMで処理し、次に生成済みの命令があればNativeを再開します。

生成コードは内部SRAMに確保し、上限は64 KiBです。全体を生成できない場合はループを優先します。RUN結果が `Engine: Hybrid` のときはVMと生成コードの両方を使用しています。`[IL]` は実行経路別の命令数、`Compiled` は生成コードの入口数です。実行方式とメモリ制約は[システムマニュアル](system-manual-ja.md)を参照してください。

### Program Storageとcompile

Stored programの初回`RUN`ではsourceをcompileし、PSRAMが利用できる場合はCompiled Program cacheへ保存します。同じsourceを再度`RUN`するとcacheを復元して内部SRAMのexecution workspaceへ展開します。VMはPSRAM上のopcodeを直接実行しません。sourceを編集、LOAD、NEW、storage mode切替した場合はrevisionが変化し、古いcacheは再利用されません。

Direct scalar stateもPSRAMへ保存できますが、Direct statement実行時は内部SRAM working copyへ復元して処理します。

## 17. Runtime Limits and Errors

Error表示にはCompile Error／Runtime Errorの種別、message、ClassicのBASIC行番号またはStructuredのsource row、取得可能な該当source本文を含みます。source previewは最大191文字で、省略を明示します。FUNCTION内部では関数名と呼出元row／depthを表示します。信頼できるcolumnと数値error codeは現行engineから取得できないため表示しません。

RUN失敗後もREPLへ戻ります。`EDIT`で変更していないerror rowへ移動し、`DIAGNOSTICS`でboot session内のLast Errorを確認できます。Last Errorは次の失敗で置換され、成功やBREAKでは残ります。BASICのsource／mode／filenameが変わった場合や保存元がなくなった場合、古い位置へは移動しません。SUBは現行言語では未対応です。GOSUBの呼出履歴はFUNCTION traceに含みません。

| resource | limit |
|---|---:|
| compiled operations | 1,536 |
| symbols | 64 |
| compiled line map | inline 256 + extended map up to program line count |
| FOR nesting | 16 |
| WHILE nesting | 16 |
| DO nesting | 16 |
| SELECT CASE nesting（Structured） | 16 |
| DATA items / program | 4,096（number/string pool制約も適用） |
| numeric array payload（全数値型共有） | 64 KiB |
| Single / Integer only | 最大16,384 cells |
| Double only | 最大8,192 cells |
| string array cells | 512 |
| string array element | 127 characters |
| MML per voice | 384 characters |
| INTERNAL program / PSRAM | 1,024 lines / 2,047 body chars |
| INTERNAL program / SRAM fallback | 256 lines / 191 body chars |
| SD program | 1,024 lines / 2,047 body chars |
| Direct / prompt input line | 191 body chars |

代表的なerror：

| category | 例 | 対処 |
|---|---|---|
| Compile | `SYNTAX ERROR`、`TYPE MISMATCH` | syntaxとdata typeを確認 |
| Control flow | `NEXT WITHOUT FOR`、`WEND WITHOUT WHILE` | pairを確認 |
| Resource | `PROGRAM TOO COMPLEX`、`TOO MANY VARIABLES` | programを分割、variableを削減 |
| Storage | `LINE TOO LONG FOR INTERNAL PSRAM`、`LINE TOO LONG FOR SRAM FALLBACK`、`PROGRAM TOO LARGE FOR INTERNAL MODE` | current backend capacityを確認。PSRAM利用時のINTERNALは1024×2047 |
| I/O | transfer timeout、SD mount failure | route、cable、SD状態を確認 |

## 18. Quick Reference

命令・関数・演算子・REPL commandの一覧は第23章「Quick Reference（alphabetical）」を参照してください。実行例は各命令の個別リファレンスと`examples/`にあります。

## 19. Structured BASIC

LOADは空行を除く全行に番号があればClassic、全行に番号がなければStructuredと判定します。混在はMIXED SOURCE MODEで拒否し、現在sourceを保持します。空／空行だけのfileは現在sessionのmodeを保持します。Structured保存は行番号を付けず、空行・indent・本文を保持します（改行はLF）。LISTも番号なしです。StructuredではGOTO、GOSUB、ON GOTO/GOSUBを使用できません。Direct modeは即時実行できます。Classicでは番号入力による編集、行番号への分岐、GOSUBからのRETURNを利用できます。

THEN直後が行末なら複数行IFです。statementが続けばsingle-line IFです。

```basic
SCORE=75
IF SCORE>=100 THEN
    PRINT "CLEAR"
ELSEIF SCORE>=50 THEN
    PRINT "GOOD"
ELSE
    PRINT "TRY AGAIN"
END IF
```

ELSEIFは複数、ELSEは省略可能です。IFは入れ子にでき、FOR/NEXT、WHILE/WEND、DO/LOOP、DO WHILE/LOOP、DO/LOOP UNTILと組み合わせられます。blockの欠落／二重ELSE／ELSE後ELSEIF／loop境界の交差はcompile errorです。keywordは大文字小文字を区別せず、indentは任意です。

### EXIT FOR / EXIT DO（Structured専用）

`EXIT FOR`は実行中の最内側FORから対応するNEXTの直後へ移ります。`EXIT DO`は最内側DOから対応するLOOPの直後へ移ります。IFやSELECT CASE内、FUNCTION内でも利用できます。EXIT対象のloopがない場合は`EXIT FOR WITHOUT FOR`／`EXIT DO WITHOUT DO`です。EXIT WHILE、EXIT FUNCTIONは未対応です。

```basic
DO
    FOR I=1 TO 10
        IF I=3 THEN EXIT DO
    NEXT I
LOOP
FOR J=1 TO 3
    PRINT J
NEXT J
```

EXIT DOは対象DOの内側で作られたFOR frameをすべて破棄します。FUNCTION内から呼出し元のFOR frameを終了することはできません。上の例ではI=3でDOを抜け、後続のFORが1、2、3を表示します。ClassicはGOTO等を使用してください。

### SELECT CASE / CASE / CASE ELSE / END SELECT（Structured専用）

`SELECT CASE expression`の選択式は数値または文字列です。開始時に一度だけ評価し、最初に一致したCASEのbodyだけを実行します。body終了後はEND SELECTの直後へ進み、次のCASEへのfallthroughはありません。

```basic
SELECT CASE SCORE
CASE 1,2,3
    PRINT "LOW"
CASE 4 TO 10,20
    PRINT "HIGH"
CASE ELSE
    PRINT "OTHER"
END SELECT
```

CASEにはliteralのみ指定できます。数値のdecimal、符号、指数表記、`&H`、引用符付き文字列を使用でき、commaで候補を並べられます。数値rangeは`low TO high`で両端を含み、exact値と混在できます。low>highのrangeは一致しません。文字列range、CASE IS、比較演算子による条件、variableやfunction呼出しを含むCASE式は未対応です。選択式とCASEの型は一致させてください。

CASE ELSEは省略可能で、最大1回・最後に置きます。CASE ELSEがなく、どれにも一致しなければEND SELECTの後へ進みます。少なくとも1つのCASEが必要です。SELECT CASEは16段まで入れ子にでき、IF／FOR／WHILE／DO／FUNCTIONと組み合わせられます。CASE・END SELECTによる他block境界の交差はcompile errorです。

Full-Screen EditorのAlt+MはSELECT CASEとEND SELECTを往復し、CASE／CASE ELSEからそのSELECT CASEへ移動します。文字列やREMのkeyword、SELECTORやCASEVALUEなどidentifierの一部は対象になりません。

### FUNCTION / END FUNCTION / RETURN

```basic
PRINT SQUARE(12)
FUNCTION SQUARE(X)
    RETURN X*X
END FUNCTION

FUNCTION WRAP$(S$)
    RETURN "["+S$+"]"
END FUNCTION
PRINT WRAP$("CPB")
```

FUNCTIONはStructured top-levelだけに置けます。定義より前から呼べます。definition bodyはmain実行で飛び越します。名前末尾で返値型を指定します（通常名Single、# Double、% Integer、$ String）。parameterも同じ型規則で値渡しです。括弧はzero-argument呼出しにも必要です。argument数／型とRETURN expressionの型はcompile時に検査します。

数値localの初期値は0、文字列localは空です。OPTION EXPLICITを指定していない場合、parameter、代入先、未宣言の参照は関数localとなり、関数ごと／呼出しごとに独立します。同名globalを暗黙に参照しません。

```basic
SCORE=0
FUNCTION ADD_SCORE(POINT)
    GLOBAL SCORE
    SCORE=SCORE+POINT
    RETURN SCORE
END FUNCTION
PRINT ADD_SCORE(10)
PRINT ADD_SCORE(20)
PRINT SCORE
```

GLOBALはFUNCTION body先頭の実行statementより前に宣言し、read/write両方へ適用します。複数名はGLOBAL SCORE,NAME$のようにcommaで区切ります。commentと空行は実行statementではありません。parameter/localとGLOBALの同名は拒否します。関数内arrayは非対応です。

RETURN expressionはFUNCTION内専用です。数値／文字列の型は一致させてください。RETURNなし、expressionなしはcompile errorです。RETURNを通らずEND FUNCTIONに到達するとFUNCTION RETURN MISSINGになります。Classic RETURNはGOSUBから戻ります。

関数名はcase-insensitiveで、FとF$は同一base nameです。duplicate、builtinとのbase-name衝突、同base-name scalarとの曖昧性は拒否します。Structured identifierは最大16文字です。

| 制限 | 値 |
|---|---:|
| FUNCTION数 | 32 |
| parameter数／関数 | 8 |
| scalar local数／関数（parameterを含む） | 128 |
| nested call／recursion depth | 16 |
| string local／parameter／return | 127文字 |
| global symbol数 | 64 |

再帰を利用できます。17段目はFUNCTION CALL DEPTH、SRAM不足はOUT OF MEMORYとなります。大きいstring frameでは16段より前にSRAM不足となる場合があります。BREAK／runtime error／通常return後にframeは解放されます。

```basic
FUNCTION FACT(N)
    IF N<=1 THEN
        RETURN 1
    END IF
    RETURN N*FACT(N-1)
END FUNCTION
PRINT FACT(5)
```

期待値は120です。Structured errorはAT ROWを表示し、関数内ではIN FUNCTION、CALLED FROM ROWとDEPTHも表示します。ROWはsource中の位置であり、BASICの分岐行番号ではありません。Classic errorはINに続けてBASIC行番号を表示します。


## 20. 実装上限と非対応構文

| 項目 | 制限 |
|---|---|
| IL命令 | 1,536 slots |
| literal string pool | 6,144 bytes |
| global symbol | 64 |
| identifier | 最大16文字 |
| source容量 | PSRAM INTERNAL／SDは1024×2047、SRAM fallbackは256×191 |
| prompt／Direct入力 | 191文字 |

ソース容量内でもIL／pool上限に達する場合があります。BAS保存はLF改行です。パスはSDルート相対で区切りを含め79文字です。PSRAMなしではEditor履歴を利用できません。

FUNCTION内のlocal配列、GLOBAL配列アクセス、SUB、labels、STATIC、optional parameter、overload、moduleは非対応です。TRACE／Debuggerには対応していません。BASIC File I/OはSD上のCSV／text fileを扱います。Native実行方式は以下のとおりです。

## 21. DATA / READ / RESTORE（Classic / Structured）

stored program内で、program全体に1本のDATA streamを定義します。DATA itemはdecimal、符号付き数値、指数表記、`&H`による数値literal、引用符付き文字列literalに限定します。`DATA A+1`、`DATA SIN(1)`、`DATA PI`、引用符のない`DATA HELLO`はcompile errorです。空文字列`""`、引用符内のcommaやspaceを利用できます。文字列の引用符・数値書式は既存literalと同じです。

```basic
10 DATA -1,2.5,1.0E3,&H10,"A,B",""
20 READ A,B,C,D,S$,T$
30 PRINT A;B;C;D;S$;T$
40 RESTORE
50 READ A
60 PRINT A
```

ClassicではBASIC行番号順、Structuredでは論理source row順に全DATAを収集します。DATAには実行時opcodeがなく、IFの不成立やloopの未実行に影響されません。StructuredのDATAはprogram scopeに限り、FUNCTION内部には書けません。program scopeのIF／loop内に置かれた定義もsource順に収集します。

`READ A,B,C$`は順にitemを読み、数値variableには数値、文字列variableには文字列だけを代入します。数値型間は代入先の型へ変換し、数値と文字列の相互変換はしません。型不一致は`READ TYPE MISMATCH`、item不足は`OUT OF DATA`です。既存DIMした1次元／2次元配列への`READ A(I),B$(I,J)`を利用できます。FUNCTIONではscalar local、GLOBAL宣言済みscalarへREADできますが、FUNCTION内配列は非対応です。cursorは関数間でもprogram全体で共有します。

`RESTORE`は引数なしで先頭へ戻します。`RESTORE 1000`、label、function指定はsyntax errorです。RUNごとに先頭から開始し、repeated RUN、cache-hit RUN、BREAK／runtime error後のRUNでも同じです。READ成功時だけcursorを進め、実行時cursorはcacheへ保存しません。

DATA／READ／RESTOREはDirect modeでは`DATA/READ/RESTORE REQUIRE STORED PROGRAM`です。前回RUNしたstreamへの接続やcursorの共有は行いません。DATA item上限は4096で、既存number pool 1536／string pool 6144 bytesの上限とSRAM容量も適用されます。tableは1 itemあたり2 bytesのdynamic allocationで、DATAなしなら0 bytesです。

BASICはVMまたはNativeで実行します。Single／Double／Integerは、それぞれの精度と丸め規則に従って評価します。PROFILE COUNTは機構確認用、通常速度はPROFILE OFFで測定してください。RUNの表示時間は実際のEngineの実行時間で、compile-onlyやcache-onlyの時間を示しません。

## 22. Statement / Function / REPL 個別リファレンス

この章は言語要素を、検索しやすい独立entryとしてまとめたものです。各枠の「対応」はstored programで利用できることを示します。REPL commandの「共通」は、どちらのprogram modeを編集中でも`BASIC>` promptから利用できることを示します。Direct modeの例外は本文に記します。

### Assignment / LET

> **対応モード:** Classic=対応 / Structured=対応

**分類:** 代入statement。**構文:** `[LET] variable=expression`。scalarまたはarray elementへ値を保存します。

```basic
10 TEMP=23.5
20 LET LABEL$="ROOM"
30 PRINT LABEL$;"=";TEMP
```

期待結果は`ROOM=23.5`です。Direct modeでも利用できます。

### PRINT

> **対応モード:** Classic=対応 / Structured=対応

**分類:** 出力statement。**構文:** `PRINT [expression[;|, expression]...]`。semicolonは連結、commaは次のfieldへ進みます。

```basic
10 TEMP=23.5
20 PRINT "TEMPERATURE=";TEMP;" C"
```

期待結果は`TEMPERATURE=23.5 C`です。Direct modeでも利用できます。

### INPUT

> **対応モード:** Classic=対応 / Structured=対応

**分類:** 入力statement。**構文:** `INPUT ["prompt";] variable`。scalarを1個入力します。

```basic
INPUT "TARGET TEMP";T
PRINT "SET=";T
```

Structured例です。入力した値が`SET=`に続いて表示されます。Direct modeでも利用できます。

数値はEnglish入力、文字列はControl Center → System → Input Settings → Program Input ModeのEnglish／Hiragana／Katakana／Kana Kanjiで始まります。Editor Input Modeとは独立です。文字列INPUTのCtrl+SpaceはEnglishからKana Kanjiへ、かなモードからEnglishへ切り替え、その専用設定へ反映します。数値INPUTではEnglishを維持します。Kana KanjiのSpaceで単語候補を表示し、未確定中のF1〜F5はひらがな／カタカナ／半角カタカナ／全角元ローマ字／半角元ローマ字へ切り替えます。候補のEnterは確定だけを行い、独立した次のEnterが回答送信です。完了・取消・BREAK・Runtime Error後の新しいBASIC promptはEnglishで始まり、必要ならCtrl+Spaceで日本語を使えます。辞書配置、送り仮名変換の範囲と失敗時の読み保護は[日本語表示と入力](#日本語表示と入力)を参照してください。

文字列INPUTには、保存されたProgram Input Modeで最初のキーを押す前から入力専用の案内を表示します。未確定入力がない間は `F1 EN/KANA F6 HIRA/KATA`（F6は本体Shift+F1）、未確定入力・候補選択中は `F1 HIRA F2 KATA F3 H-KANA F4 F-ALPHA F5 H-ALPHA` です。Ctrl+Space、確定・取消、候補の開閉に追従し、候補選択中は入力カーソルを隠します。数値INPUTと英語固定dialogにはかな用の案内を出しません。

通常のFunction Key Barを非表示にしている場合や図形描画後も、文字列INPUTの間だけ下端8pxを予約します。通常バーの設定を変えず、入力開始位置が下端にある場合は通常のスクロールで位置を確保します。終了・取消・BREAK・errorでは候補を閉じて保存領域の所有権とカーソルを戻し、通常バーの表示設定へ復帰します。実行が続く間はQuick Loadを新しく描画・実行せず、BASICプロンプトへ戻ってからREPLが通常案内を管理します。


### DIM

> **対応モード:** Classic=対応 / Structured=対応

**分類:** 宣言statement。**構文:** `DIM name[,name...]` または `DIM name(size[,size])[,name(...)]...`。4型のscalar宣言、1D/2D配列確保に対応します。scalar DIMは宣言のみで既存値を初期化しません。

```basic
10 DIM SAMPLE(9)
20 SAMPLE(0)=42
30 PRINT SAMPLE(0)
```

期待結果は`42`です。FUNCTION内の配列は非対応です。

### REM / apostrophe comment

> **対応モード:** Classic=対応 / Structured=対応

**分類:** comment。**構文:** `REM text`または`' text`。

```basic
10 REM SENSOR WARM-UP
20 ' WAIT 100 MS
30 SLEEP 100
```

commentは実行されません。文字列内の`REM`やapostropheはcomment開始として扱いません。

### Single-line IF

> **対応モード:** Classic=対応 / Structured=対応

**分類:** 条件statement。**構文:** `IF condition THEN statement-or-line [ELSE statement-or-line]`。

```basic
10 A=3
20 IF A>0 THEN PRINT "PLUS" ELSE PRINT "NOT PLUS"
```

期待結果は`PLUS`です。StructuredでもstatementがTHENの後に続く場合はsingle-line形式です。Structuredからline numberへ分岐はできません。

### Block IF / ELSEIF / ELSE / END IF

> **対応モード:** Classic=非対応 / Structured=対応

**分類:** Structured条件block。THEN直後を行末にし、必要に応じて`ELSEIF`と`ELSE`を置きます。

```basic
SCORE=75
IF SCORE>=80 THEN
    PRINT "A"
ELSEIF SCORE>=60 THEN
    PRINT "B"
ELSE
    PRINT "C"
END IF
```

期待結果は`B`です。Classicではsingle-line IFを使用します。

### FOR / NEXT

> **対応モード:** Classic=対応 / Structured=対応

**分類:** count loop。**構文:** `FOR variable=start TO limit [STEP increment]` / `NEXT [variable]`。

```basic
FOR I=1 TO 5 STEP 2
    PRINT I
NEXT I
```

期待結果は1、3、5です。Classicでは各行に行番号を付けます。nesting上限は16です。

### WHILE / WEND

> **対応モード:** Classic=対応 / Structured=対応

**分類:** 前判定loop。**構文:** `WHILE condition` / `WEND`。

```basic
N=1
WHILE N<=3
    PRINT N
    N=N+1
WEND
```

期待結果は1、2、3です。

### DO / LOOP

> **対応モード:** Classic=対応 / Structured=対応

**分類:** loop。**構文:** `DO` / `LOOP [UNTIL condition]`。

```basic
DO
    K=INKEY
LOOP UNTIL K=27
PRINT "ESC"
```

Escape code 27を受け取るとloopを抜けます。PicoCalcの実際のEscape codeはkey-code表も確認してください。

### EXIT FOR

> **対応モード:** Classic=非対応 / Structured=対応

**分類:** loop脱出。**構文:** `EXIT FOR`。最内側FORの直後へ進みます。

```basic
FOR I=1 TO 10
    IF I=4 THEN EXIT FOR
NEXT I
PRINT "STOP=";I
```

期待結果は`STOP=4`です。Classicでは条件分岐とline branchを使用します。

### EXIT DO

> **対応モード:** Classic=非対応 / Structured=対応

**分類:** loop脱出。**構文:** `EXIT DO`。最内側DOの直後へ進み、そのDO内で作られた内側FOR frameも安全に破棄します。

```basic
DO
    FOR I=1 TO 10
        IF I=3 THEN EXIT DO
    NEXT I
LOOP
FOR J=1 TO 3
    PRINT J
NEXT J
```

期待結果は1、2、3です。後続FORが正常に動くことが利用者から見たcleanupの効果です。

### GOTO

> **対応モード:** Classic=対応 / Structured=非対応

**分類:** line branch。**構文:** `GOTO line`。

```basic
10 PRINT "START"
20 GOTO 40
30 PRINT "SKIP"
40 PRINT "END"
```

`START`と`END`を表示します。Structuredで`GOTO`はcompile errorです。

### GOSUB

> **対応モード:** Classic=対応 / Structured=非対応

**分類:** line subroutine。**構文:** `GOSUB line`。

```basic
10 GOSUB 100
20 END
100 PRINT "SUB"
110 RETURN
```

期待結果は`SUB`です。StructuredではFUNCTIONを使用します。

### RETURN - Classic GOSUB return

> **対応モード:** Classic=対応 / Structured=非対応

**分類:** subroutine復帰。**構文:** `RETURN`。直近のClassic `GOSUB`呼出元へ戻ります。

```basic
10 GOSUB 100
20 PRINT "BACK":END
100 PRINT "CALL"
110 RETURN
```

`CALL`、`BACK`の順に表示します。StructuredのRETURN expressionとは別の構文です。

### ON ... GOTO

> **対応モード:** Classic=対応 / Structured=非対応

**分類:** selector branch。**構文:** `ON expression GOTO line[,line...]`。selectorは1始まりです。

```basic
10 N=2
20 ON N GOTO 100,200,300
100 PRINT "ONE":END
200 PRINT "TWO":END
300 PRINT "THREE":END
```

期待結果は`TWO`です。

### ON ... GOSUB

> **対応モード:** Classic=対応 / Structured=非対応

**分類:** selector subroutine。**構文:** `ON expression GOSUB line[,line...]`。

```basic
10 N=1
20 ON N GOSUB 100,200
30 PRINT "DONE":END
100 PRINT "A":RETURN
200 PRINT "B":RETURN
```

期待結果は`A`、`DONE`です。

### SELECT CASE

> **対応モード:** Classic=非対応 / Structured=対応

**分類:** 複数分岐block。**構文:** `SELECT CASE expression`。

```basic
CHOICE=4
SELECT CASE CHOICE
CASE 1
    PRINT "START"
CASE 2,3
    PRINT "SETTINGS"
CASE 4 TO 9
    PRINT "SENSOR RANGE"
CASE ELSE
    PRINT "UNKNOWN"
END SELECT
```

期待結果は`SENSOR RANGE`です。selectorは1回だけ評価されます。

### CASE

> **対応モード:** Classic=非対応 / Structured=対応

**分類:** SELECT条件。**構文:** `CASE literal[,literal|low TO high...]`。

```basic
SELECT CASE CODE
CASE 1,2,3
    PRINT "LOW"
CASE 10 TO 20
    PRINT "MID"
END SELECT
```

値listと両端を含むrangeを利用できます。variable、function call、`CASE IS`、文字列rangeは非対応です。

### CASE ELSE

> **対応モード:** Classic=非対応 / Structured=対応

**分類:** SELECT既定分岐。どのCASEにも一致しない場合に実行します。

```basic
SELECT CASE MODE
CASE 1
    PRINT "AUTO"
CASE ELSE
    PRINT "MANUAL"
END SELECT
```

MODEが1以外なら`MANUAL`です。1つだけ、最後に置きます。

### END SELECT

> **対応モード:** Classic=非対応 / Structured=対応

**分類:** SELECT終端。

```basic
SELECT CASE 1
CASE 1
    PRINT "OK"
END SELECT
```

期待結果は`OK`です。対応するSELECTがない場合はcompile errorです。

### FUNCTION

> **対応モード:** Classic=非対応 / Structured=対応

**分類:** user function定義。**構文:** `FUNCTION name([parameters])`。functionとparameterの型は名前末尾で指定します（通常名Single、`#` Double、`%` Integer、`$` String）。

```basic
PRINT SQUARE(12)
FUNCTION SQUARE(X)
    RETURN X*X
END FUNCTION
```

期待結果は`144`です。定義前から呼べ、再帰も利用できます。

### END FUNCTION

> **対応モード:** Classic=非対応 / Structured=対応

**分類:** FUNCTION終端。

```basic
PRINT WRAP$("CPB")
FUNCTION WRAP$(S$)
    RETURN "["+S$+"]"
END FUNCTION
```

期待結果は`[CPB]`です。FUNCTIONを入れ子にはできません。

### GLOBAL

> **対応モード:** Classic=非対応 / Structured=対応

**分類:** FUNCTION内global宣言。**構文:** `GLOBAL name[,name...]`。実行statementより前に置きます。

```basic
TOTAL=10
PRINT ADD(5)
FUNCTION ADD(X)
    GLOBAL TOTAL
    TOTAL=TOTAL+X
    RETURN TOTAL
END FUNCTION
```

期待結果は`15`です。FUNCTION外、local／parameterとの同名、array accessは非対応です。

### RETURN expression - Structured FUNCTION return

> **対応モード:** Classic=非対応 / Structured=対応

**分類:** FUNCTION返値。**構文:** `RETURN expression`。

```basic
PRINT FACT(5)
FUNCTION FACT(N)
    IF N<=1 THEN RETURN 1
    RETURN N*FACT(N-1)
END FUNCTION
```

期待結果は`120`です。型はFUNCTION名の数値／文字列型と一致させます。Classicの引数なしRETURNとは別です。

### DATA

> **対応モード:** Classic=対応 / Structured=対応

**分類:** literal data。**構文:** `DATA literal[,literal...]`。Direct modeは非対応です。

```basic
10 DATA 10,20,"READY"
20 READ A,B,S$
30 PRINT A+B;" ";S$
```

期待結果は`30 READY`です。`DATA A+1`のようなexpressionは使えません。

### READ

> **対応モード:** Classic=対応 / Structured=対応

**分類:** DATA読出し。**構文:** `READ variable[,variable...]`。Direct modeは非対応です。

```basic
DATA 2,4,6
FOR I=1 TO 3
    READ V
    PRINT V
NEXT I
```

期待結果は2、4、6です。型不一致は`READ TYPE MISMATCH`、不足は`OUT OF DATA`です。

### RESTORE

> **対応モード:** Classic=対応 / Structured=対応

**分類:** DATA cursor reset。**構文:** `RESTORE`。Direct modeは非対応です。

```basic
DATA 7,8
READ A
RESTORE
READ B
PRINT A;B
```

期待結果は7、7です。`RESTORE 100`などline指定は非対応です。

### END

> **対応モード:** Classic=対応 / Structured=対応

**分類:** program終了。

```basic
10 PRINT "DONE"
20 END
30 PRINT "NO"
```

`DONE`だけを表示します。background audioは自動停止しません。

### STOP

> **対応モード:** Classic=対応 / Structured=対応

**分類:** program停止。ENDと同じくprogramを終了します。

```basic
PRINT "BEFORE"
STOP
PRINT "AFTER"
```

`BEFORE`だけを表示します。BREAKとは異なりbackground audioを自動停止しません。

### SLEEP

> **対応モード:** Classic=対応 / Structured=対応

**分類:** timing statement。**構文:** `SLEEP milliseconds`。

```basic
10 PRINT "WAIT"
20 SLEEP 500
30 PRINT "GO"
```

約0.5秒待ちます。待機中もbackground serviceとBREAK受付を継続します。

### PAUSE

> **対応モード:** Classic=対応 / Structured=対応

**分類:** key wait statement。

```basic
PRINT "PRESS A KEY"
PAUSE
PRINT "CONTINUE"
```

通常keyを受け取るまで画面を保ちます。

### RANDOMIZE

> **対応モード:** Classic=対応 / Structured=対応

**分類:** random初期化。**構文:** `RANDOMIZE [seed]`。

```basic
10 RANDOMIZE 123
20 PRINT RNDI(10)
```

同じseedは再現可能なpseudo-random sequenceの確認に使えます。

### LOCATE

> **対応モード:** Classic=対応 / Structured=対応

**分類:** console cursor。**構文:** `LOCATE column,row`。

```basic
10 LOCATE 5,3
20 PRINT "STATUS"
```

text cursorを指定位置へ移して表示します。

### SCREEN

> **対応モード:** Classic=対応 / Structured=対応

**分類:** graphics設定。**構文:** `SCREEN [width,height]`。引数なしは640×480 virtual coordinateです。

```basic
10 SCREEN 320,320
20 CLS
```

320×320 virtual screenを設定し、画面を消去します。

### CLS statement

> **対応モード:** Classic=対応 / Structured=対応

**分類:** graphics clear。

```basic
10 COLOR 255,255,255
20 PSET 10,10
30 CLS
```

graphics screenをclearします。`BASIC>`のREPL `CLS`も画面clearですが、entry pointが異なります。

### COLOR

> **対応モード:** Classic=対応 / Structured=対応

**分類:** drawing color。**構文:** `COLOR palette`または`COLOR r,g,b`。

```basic
10 COLOR 255,0,0
20 LINE 0,0,100,0
```

赤いlineを描きます。componentは0～255です。

### COLORHSV

> **対応モード:** Classic=対応 / Structured=対応

**分類:** HSV drawing color。**構文:** `COLORHSV h,s,v`。

```basic
10 COLORHSV 120,1,1
20 CIRCLE 80,80,30
```

緑系のcircleを描きます。hはdegree、s/vは0～1です。

### PSET

> **対応モード:** Classic=対応 / Structured=対応

**分類:** pixel描画。**構文:** `PSET x,y[,color]`。

```basic
10 SCREEN 320,320
20 PSET 160,160
30 FLUSH
```

画面中央に1 pixelを描いて反映します。

### LINE

> **対応モード:** Classic=対応 / Structured=対応

**分類:** line描画。**構文:** `LINE x1,y1,x2,y2[,color]`または`LINE -x,y[,color]`。

```basic
10 LINE 10,10,100,10
20 LINE -100,100
```

2本目はcurrent graphics pointから描きます。

### CIRCLE

> **対応モード:** Classic=対応 / Structured=対応

**分類:** circle描画。**構文:** `CIRCLE x,y,r[,color]`。

```basic
10 CIRCLE 160,160,60
20 FLUSH
```

中央に半径60のcircleを描きます。

### BOX

> **対応モード:** Classic=対応 / Structured=対応

**分類:** rectangle描画。**構文:** `BOX x1,y1,x2,y2[,filled[,color]]`。

```basic
10 BOX 20,20,120,80,1
20 FLUSH
```

filled rectangleを描きます。

### PAINT

> **対応モード:** Classic=対応 / Structured=対応

**分類:** flood fill。**構文:** `PAINT x,y[,color]`。

```basic
10 CIRCLE 100,100,40
20 PAINT 100,100
30 FLUSH
```

閉じたcircle内部を塗ります。広い領域では時間がかかる場合があります。

### FLUSH

> **対応モード:** Classic=対応 / Structured=対応

**分類:** graphics反映。

```basic
10 PSET 1,1
20 FLUSH
```

buffered graphicsをLCDへ反映します。

### GLOCATE

> **対応モード:** Classic=対応 / Structured=対応

**分類:** graphics text cursor。**構文:** `GLOCATE x,y`。

```basic
10 GLOCATE 20,30
20 GPRINT "TEMP 23.5C"
```

graphics画面の指定位置へ文字を描きます。

### GPRINT

> **対応モード:** Classic=対応 / Structured=対応

**分類:** graphics text。**構文:** `GPRINT expression[,expression...]`。

```basic
10 GLOCATE 8,8
20 GPRINT "X=",42
```

graphics fontで`X=`と42を描きます。

### GDEF

> **対応モード:** Classic=対応 / Structured=対応

**分類:** PCG定義。**構文:** `GDEF "character"="hexdata"`、空文字で解除、`GDEF CLEAR`で全解除。

```basic
10 GDEF "A"="183C66667E666600"
20 GLOCATE 20,20:GPRINT "A"
```

printable ASCIIに8×8 mono glyphを定義して描きます。

### GPALETTE

> **対応モード:** Classic=対応 / Structured=対応

**分類:** PCG palette。**構文:** `GPALETTE index,r,g,b`、`GPALETTE index,rgb24`、`GPALETTE RESET`。

```basic
10 GPALETTE 8,18,38,84
20 GPALETTE 9,&H1ED6FF
```

indexed-color PCG用paletteを設定します。indexは1～255です。

### LOADIMAGE

> **対応モード:** Classic=対応 / Structured=対応

**分類:** 画像用BASIC statement。

**Syntax:** `LOADIMAGE filename$[,x,y]`

**Parameters:** `filename$`はファイル名を返す文字列式です。`x,y`は画像の左上の物理LCD座標です。両方省略した場合は0,0です。片方だけの指定はエラーです。有限で32-bit signed integerの範囲にある数値を指定し、小数は0方向に切り捨てます。

**Description:** SD CardのBMP画像を等倍で描画します。ファイル名には`A$+".BMP"`等の文字列式を使えます。描画色`COLOR`は読み込み後に復元します。`POINT`の画素状態にも反映します。

**Supported image format:** 24-bit uncompressed BMP（BI_RGB、planes=1、DIB header=40/108/124 bytes）。BGR色順、4-byte row alignment、bottom-upとtop-downに対応します。JPEG、PNG、16/32-bit、palette、compressionは非対応です。

**Coordinate behavior:** 320×320 LCDの範囲からはみ出す部分をclippingします。負の座標も許可します。全体が画面外なら描画しませんが、formatとfile sizeは検証します。`SCREEN`の仮想座標変換・拡大縮小は画像I/Oには適用しません。`SAVEIMAGE`の保存領域と同じ物理pixelです。

**File paths:** 画像I/Oは共通FilesystemのSD root基準です。`images/PHOTO.BMP`と`/images/PHOTO.BMP`は同じfileです。Filesで表示中のdirectory、loaded programのdirectoryを暗黙のcurrent directoryとして使いません。path全体は拡張子込み79文字まで、空白を含む名前も利用できます。`.`／`..`、重複separator、backslashは共通ルールで拒否します。`.bmp`等の大文字小文字を問わず拡張子を認識し、末尾が`.BMP`以外なら`.BMP`を補完します。`PHOTO.PNG`は`PHOTO.PNG.BMP`となるため、未対応形式の検査では実際に開くfile名に注意してください。Internal storageはprogram用RAM領域であり、画像fileの保存先にはなりません。

**Error behavior:** missing fileは`IMAGE FILE NOT FOUND`、短いheaderは`INVALID BMP HEADER`、signature不一致は`UNSUPPORTED IMAGE FORMAT`、非対応BMPは`UNSUPPORTED BMP FORMAT`、dimension／offset／size不正は`INVALID BMP SIZE`、payload不足は`TRUNCATED BMP`、seek／read失敗は`IMAGE READ ERROR`です。argumentの不足／型違いは`LOADIMAGE: ARGUMENT COUNT`／`FILENAME REQUIRED`／`BAD COORDINATE`です。SD未使用・USB Host所有・Storage busyは既存storage errorを返します。headerと全payloadの長さを最初の描画前に検証します。実際の読込中にSDが外れた場合等は、すでに描画した部分が残る場合があります。

**Example（Structured）:**

```basic
CLS
LOADIMAGE "PHOTO.BMP", 0, 0
```

**Example（Classic）:**

```basic
10 CLS
20 LOADIMAGE "TEST.BMP",0,0
30 SAVEIMAGE "COPY.BMP"
40 END
```

### SAVEIMAGE / SAVE IMAGE

> **対応モード:** Classic=対応 / Structured=対応

**分類:** 画像用BASIC statement。

**Syntax:** `SAVEIMAGE filename$[,x1,y1,x2,y2]`

**Parameters:** `filename$`は文字列式です。省略時は物理LCDの0,0～319,319を保存します。領域を指定する場合は4座標をすべて指定します。両端を含み、逆順の座標は入れ替え、画面外部分はclippingします。交差しない領域は`BAD SCREENSHOT REGION`です。座標は有限32-bit signed integerの数値で、小数は0方向へ切り捨てます。

**Description:** 現在のLCDの表示内容（text/statusを含む）をSDへ24-bit uncompressed、bottom-up BMPで保存します。既存fileは上書きします。filenameの補完、SD root基準のpath、storage ownershipは`LOADIMAGE`と同じです。空白・directory・先頭`/`のpathは共通Filesystemで扱います。

**Compatibility:** `SAVEIMAGE`が正式・推奨構文です。`SAVE IMAGE`は互換構文として使え、compile時に同じstatement（GSAVE）へ正規化します。保存本体は共通で、実行時warningはありません。program保存はREPLの`SAVE`を使います。

**Error behavior:** 引数の数、filename型、領域の型／範囲の異常は`SAVEIMAGE: ARGUMENT COUNT`／`FILENAME REQUIRED`／`BAD REGION`です。file open失敗は`CANNOT OPEN FILE`、書込／LCD読出し／close失敗は`SCREENSHOT WRITE ERROR`です。失敗した場合は不完全なfileが残る場合があります。

**Example（Structured / round-trip）:**

```basic
SCREEN 320,320
CLS
COLOR 255,64,0
BOX 20,20,120,80,1
SAVEIMAGE "SCREEN.BMP"
CLS
LOADIMAGE "SCREEN.BMP",0,0
PAUSE
```

**Example（Classic / compatibility）:**

```basic
10 SCREEN 320,320
20 CIRCLE 160,160,80
30 SAVE IMAGE "CIRCLE"
40 CLS
50 LOADIMAGE "CIRCLE.BMP",0,0
60 PAUSE
70 END
```

実機での一括確認sampleは`examples/v094/image-roundtrip-structured.bas`と`examples/v094/image-roundtrip-classic.bas`です。

### BEEP

> **対応モード:** Classic=対応 / Structured=対応

**分類:** tone出力。**構文:** `BEEP frequency_hz,duration_ms`。

```basic
10 BEEP 880,150
```

880 Hzを約150 ms再生します。音量設定と実機speakerにより聞こえ方は異なります。

### PLAY

> **対応モード:** Classic=対応 / Structured=対応

**分類:** MML playback。**構文:** `PLAY voice1$[,voice2$[,voice3$]]`。

```basic
10 PLAY "T120O5L8 CDEFG"
20 PLAY WAIT
```

短いmelodyを開始して完了を待ちます。`PLAY PAUSE`、`PLAY RESUME`、`PLAY STOP`も使用できます。

### WAVPLAY

> **対応モード:** Classic=対応 / Structured=対応

**分類:** audio file playback。**構文:** `WAVPLAY "file"`。

```basic
10 WAVPLAY "ALERT.WAV"
20 PRINT "PLAYING"
```

WAVまたはMP3をbackground再生します。file、SD、format、音量により結果は異なります。

### WAVPAUSE

> **対応モード:** Classic=対応 / Structured=対応

**分類:** audio pause。

```basic
10 WAVPLAY "MUSIC.MP3"
20 SLEEP 1000
30 WAVPAUSE
```

再生中fileをpauseします。対象fileがない場合の状態は実行環境に依存します。

### WAVRESUME

> **対応モード:** Classic=対応 / Structured=対応

**分類:** audio resume。

```basic
10 WAVPLAY "MUSIC.MP3"
20 WAVPAUSE
30 WAVRESUME
```

pauseしたfile再生を再開します。

### WAVSTOP

> **対応モード:** Classic=対応 / Structured=対応

**分類:** audio stop。

```basic
10 WAVPLAY "MUSIC.MP3"
20 SLEEP 500
30 WAVSTOP
```

file playbackを停止します。

### I2C SCAN

> **対応モード:** Classic=対応 / Structured=対応

**分類:** I2C statement。外部I2C busの7-bit addressをscanします。

```basic
10 I2C SCAN
```

検出addressがconsoleへ表示されます。接続device、配線、電源により結果は異なります。

### I2CWRITE

> **対応モード:** Classic=対応 / Structured=対応

**分類:** I2C write。**構文:** `I2CWRITE address,register,value`。

```basic
10 I2CWRITE &H20,&H01,&HFF
```

1 byteを書きます。addressは0x08～0x77、register/valueは0～255です。対象deviceのdatasheetを確認してください。

### Operators \\, <<, >>, XOR

> **対応モード:** Classic=対応 / Structured=対応

**分類:** int32 semanticsを使うoperator。結果はsingle-precision floatへ戻ります。

```basic
10 PRINT 17\5
20 PRINT 1<<4
30 PRINT -9>>1
40 PRINT 5 XOR 3
```

期待結果は3、16、-5、6です。真のINTEGER型や`A%`はなく、2^24を超える整数は低位bitを保持できない場合があります。Direct modeでも利用できます。

### ABS

> **対応モード:** Classic=対応 / Structured=対応

**分類:** numeric function。**構文:** `ABS(x)`。絶対値を返します。

```basic
10 PRINT ABS(-12.5)
```

期待結果は`12.5`です。

### INT

> **対応モード:** Classic=対応 / Structured=対応

**分類:** numeric function。**構文:** `INT(x)`。実装の整数方向へ変換します。

```basic
10 PRINT INT(3.9)
```

期待結果は整数化された3です。

### VAL

> **対応モード:** Classic=対応 / Structured=対応

**分類:** conversion function。**構文:** `VAL(string$)`。

```basic
10 A=VAL("12.5")
20 PRINT A+1
```

期待結果は`13.5`です。

### STR$

> **対応モード:** Classic=対応 / Structured=対応

**分類:** conversion function。**構文:** `STR$(number)`。

```basic
10 S$="V="+STR$(42)
20 PRINT S$
```

数値を文字列へ変換して`V=42`を表示します。

### LEN

> **対応モード:** Classic=対応 / Structured=対応

**分類:** string function。**構文:** `LEN(string$)`。

```basic
10 PRINT LEN("PICOCALC")
```

期待結果は`8`です。

UTF-8ではbyte数ではなくUnicode code point数を使用します。位置は1-originです。

### CHR$

> **対応モード:** Classic=対応 / Structured=対応

**分類:** string function。**構文:** `CHR$(code)`。

```basic
10 PRINT CHR$(65)
```

期待結果は`A`です。

### ASC

> **対応モード:** Classic=対応 / Structured=対応

**分類:** numeric string function。**構文:** `ASC(string$)`。

```basic
10 PRINT ASC("A")
```

期待結果は`65`です。

### LEFT$

> **対応モード:** Classic=対応 / Structured=対応

**分類:** string function。**構文:** `LEFT$(string$,length)`。

```basic
10 PRINT LEFT$("PICOCALC",4)
```

期待結果は`PICO`です。

UTF-8ではbyte数ではなくUnicode code point数を使用します。位置は1-originです。

### RIGHT$

> **対応モード:** Classic=対応 / Structured=対応

**分類:** string function。**構文:** `RIGHT$(string$,length)`。

```basic
10 PRINT RIGHT$("PICOCALC",4)
```

期待結果は`CALC`です。

UTF-8ではbyte数ではなくUnicode code point数を使用します。位置は1-originです。

### MID$

> **対応モード:** Classic=対応 / Structured=対応

**分類:** string function。**構文:** `MID$(string$,start[,length])`。

```basic
10 PRINT MID$("PICOCALC",5,4)
```

期待結果は`CALC`です。

UTF-8ではbyte数ではなくUnicode code point数を使用します。位置は1-originです。

### INSTR

> **対応モード:** Classic=対応 / Structured=対応

**分類:** string search。**構文:** `INSTR(string$,find$)`。

```basic
10 PRINT INSTR("SENSOR=OK","OK")
```

部分文字列の位置を返します。見つからない場合は0です。

UTF-8ではbyte数ではなくUnicode code point数を使用します。位置は1-originです。

### STRING$

> **対応モード:** Classic=対応 / Structured=対応

**分類:** string repeat。**構文:** `STRING$(count,string$)`。

```basic
10 PRINT STRING$(5,"-")
```

期待結果は`-----`です。

### SPC

> **対応モード:** Classic=対応 / Structured=対応

**分類:** spacing function。**構文:** `SPC(count)`。

```basic
10 PRINT "A";SPC(3);"B"
```

AとBの間へ3 spaceを入れます。

### TAB

> **対応モード:** Classic=対応 / Structured=対応

**分類:** PRINT用tab function。**構文:** `TAB(column)`。

```basic
10 PRINT "ID";TAB(10);"VALUE"
```

VALUEを指定columnへ配置します。

### RND

> **対応モード:** Classic=対応 / Structured=対応

**分類:** pseudo-random function。**構文:** `RND`または`RND()`。

```basic
10 RANDOMIZE 123
20 PRINT RND
```

pseudo-random numberを返します。再現性が必要なら先にseedを指定します。

### RNDI

> **対応モード:** Classic=対応 / Structured=対応

**分類:** integer random function。**構文:** `RNDI(limit)`。

```basic
10 PRINT RNDI(6)+1
```

サイコロ用途の1～6を作る例です。

### SIN

> **対応モード:** Classic=対応 / Structured=対応

**分類:** trigonometric function。**構文:** `SIN(radians)`。

```basic
10 PRINT SIN(RAD(90))
```

期待結果は丸め誤差を除き1です。

### COS

> **対応モード:** Classic=対応 / Structured=対応

**分類:** trigonometric function。**構文:** `COS(radians)`。

```basic
10 PRINT COS(0)
```

期待結果は1です。

### TAN

> **対応モード:** Classic=対応 / Structured=対応

**分類:** trigonometric function。**構文:** `TAN(radians)`。

```basic
10 PRINT TAN(RAD(45))
```

期待結果は丸め誤差を除き1です。

### SQR

> **対応モード:** Classic=対応 / Structured=対応

**分類:** square-root function。**構文:** `SQR(x)`。

```basic
10 PRINT SQR(81)
```

期待結果は9です。

### ATN

> **対応モード:** Classic=対応 / Structured=対応

**分類:** 1引数arctangent。**構文:** `ATN(x)`。

```basic
10 PRINT DEG(ATN(1))
```

期待結果は約45です。quadrantを区別する場合は`ATAN2(y,x)`を使います。

### LOG

> **対応モード:** Classic=対応 / Structured=対応

**分類:** base-10 logarithm。**構文:** `LOG(x)`、x>0。

```basic
10 PRINT LOG(1000)
```

期待結果は3です。

### LN

> **対応モード:** Classic=対応 / Structured=対応

**分類:** natural logarithm。**構文:** `LN(x)`、x>0。

```basic
10 PRINT LN(EXP(1))
```

期待結果は丸め誤差を除き1です。

### ASIN

> **対応モード:** Classic=対応 / Structured=対応

**分類:** arcsine。**構文:** `ASIN(x)`、-1～1、戻り値radian。

```basic
10 PRINT DEG(ASIN(1))
```

期待結果は90です。範囲外は`DOMAIN ERROR`です。

### ACOS

> **対応モード:** Classic=対応 / Structured=対応

**分類:** arccosine。**構文:** `ACOS(x)`、-1～1、戻り値radian。

```basic
10 PRINT DEG(ACOS(0))
```

期待結果は90です。範囲外は`DOMAIN ERROR`です。

### ATAN2

> **対応モード:** Classic=対応 / Structured=対応

**分類:** 2引数arctangent。**構文:** `ATAN2(y,x)`。引数順はY、Xです。

```basic
10 Y=1:X=-1
20 PRINT DEG(ATAN2(Y,X))
```

期待結果は約135です。ATNは1引数でquadrant情報を持ちません。

### EXP

> **対応モード:** Classic=対応 / Structured=対応

**分類:** exponential function。**構文:** `EXP(x)`。

```basic
10 PRINT EXP(0)
```

期待結果は1です。

### PI

> **対応モード:** Classic=対応 / Structured=対応

**分類:** numeric constant function。**構文:** `PI`または`PI()`。

```basic
10 PRINT 2*PI
```

円周率の2倍を表示します。

### RAD

> **対応モード:** Classic=対応 / Structured=対応

**分類:** angle conversion。**構文:** `RAD(degrees)`。

```basic
10 PRINT SIN(RAD(30))
```

期待結果は約0.5です。

### DEG

> **対応モード:** Classic=対応 / Structured=対応

**分類:** angle conversion。**構文:** `DEG(radians)`。

```basic
10 PRINT DEG(PI)
```

期待結果は約180です。

### SGN

> **対応モード:** Classic=対応 / Structured=対応

**分類:** sign function。**構文:** `SGN(x)`。

```basic
10 PRINT SGN(-8);SGN(0);SGN(8)
```

期待結果は-1、0、1です。

### MIN

> **対応モード:** Classic=対応 / Structured=対応

**分類:** numeric function。**構文:** `MIN(a,b)`。

```basic
10 PRINT MIN(23,18)
```

期待結果は18です。

### MAX

> **対応モード:** Classic=対応 / Structured=対応

**分類:** numeric function。**構文:** `MAX(a,b)`。

```basic
10 PRINT MAX(23,18)
```

期待結果は23です。

### CLAMP

> **対応モード:** Classic=対応 / Structured=対応

**分類:** range function。**構文:** `CLAMP(value,low,high)`。

```basic
10 SENSOR=120
20 PRINT CLAMP(SENSOR,0,100)
```

期待結果は100です。meter値の上限・下限処理に使えます。

### TIMER

> **対応モード:** Classic=対応 / Structured=対応

**分類:** elapsed-time function。**構文:** `TIMER`または`TIMER()`。

```basic
10 T=TIMER
20 FOR I=1 TO 1000:NEXT I
30 PRINT TIMER-T
```

処理時間測定の例です。値は実機、clock、処理内容により異なります。

### INKEY

> **対応モード:** Classic=対応 / Structured=対応

**分類:** non-blocking key input。**構文:** `INKEY`または`INKEY()`。

```basic
DO
    K=INKEY
LOOP UNTIL K<>0
PRINT K
```

keyが押されるまでpollし、そのcodeを表示します。終了keyは実際のkey-code表を確認してください。

### I2CREAD

> **対応モード:** Classic=対応 / Structured=対応

**分類:** I2C numeric function。**構文:** `I2CREAD(address,register)`。

```basic
10 SEC=I2CREAD(&H51,&H02)
20 PRINT SEC
```

RTC register読出し例です。device、register map、配線により結果は異なります。

### PLAYING

> **対応モード:** Classic=対応 / Structured=対応

**分類:** audio state function。**構文:** `PLAYING()`。

```basic
10 PLAY "T120O5L4 C"
20 IF PLAYING() THEN PRINT "PLAYING"
```

MML playbackがactiveなら真を返します。

### POINT

> **対応モード:** Classic=対応 / Structured=対応

**分類:** graphics query。**構文:** `POINT(x,y)`。

```basic
10 PSET 10,10
20 PRINT POINT(10,10)
```

pixelがnon-blackなら真を返します。

### EDIT

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。**構文:** `EDIT`。

```text
BASIC> EDIT
```

current programをFull-Screen Editorで開きます。空promptのAlt+Eも同じです。EditorではHOME（本体Shift+Tab）／Alt+Cでメニューを開き、Display、Input Mode、Dictionary、Save、Save As、Gotoを操作します。未確定がないときF1はSave（未命名ならSave As）、Shift+F1（F6）はひらがな／カタカナ、Ctrl+Aは行頭移動です。Ctrl+SpaceはEnglishからKana Kanjiへ、かなモードからEnglishへ直接切り替えます。未確定中はShiftなしF1〜F5で文字種を切り替えます。Input Mode → Kana Kanjiを選び、Spaceで候補、Enterで確定します。Editor Input Modeは再入場時にも保持し、Program Input Modeと独立です。Editor終了後の新しいBASIC promptはEnglishで開始し、そのpromptのCtrl+Space切替はEditor設定を変更しません。直近のCompile／Runtime Errorとsourceが一致する場合、該当Classic行番号／Structured rowへ移動します。変更済み、Direct実行、sourceなし、保存元削除済みの場合は通常位置で開きます。

### LIST

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。**構文:** `LIST`。

```text
BASIC> LIST
```

current sourceを表示します。Structuredは行番号なしです。BREAK／Esc／Ctrl-Cで途中停止できます。

### RUN

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。**構文:** `RUN`。

```text
BASIC> RUN
RUN...
```

current programをcompileして実行します。空promptのAlt+Rも同じです。

### NEW

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。

```text
BASIC> NEW
OK
```

current programとDirect variablesをclearし、Classicのuntitled programを開始します。Structured新規作成はControl Centerから行います。

### CLEAR

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。

```text
BASIC> CLEAR
OK (DIRECT VARIABLES CLEARED)
```

Direct variablesだけをclearし、stored sourceは保持します。

### CLS command

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。

```text
BASIC> CLS
```

console／graphics screenをclearします。

### LOAD

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。**構文:** `LOAD "name"`。

```text
BASIC> LOAD "GAMES/DEMO"
```

SDからsourceを読み、全非空行の行番号有無でClassic／Structuredを判定します。SD環境により結果は異なります。

### SAVE command

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。**構文:** `SAVE`または`SAVE "name"`。

```text
BASIC> SAVE "TEST"
```

current sourceをSDへ保存します。BASIC statementの`SAVE IMAGE`とは別です。

### FILES

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。**構文:** `FILES ["directory"]`。

```text
BASIC> FILES "GAMES"
```

指定directoryのBASIC programを一覧表示します。HOME（本体Shift+Tab）／Alt+Cで一覧上の操作メニューを開きます。SDルートへ戻るにはGo to Rootを選びます。Escでメニューを閉じるとdirectory、選択、scrollを復元し、既存のLoad／Run／EditやQuick Load登録shortcutも利用できます。

### DIR

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。**構文:** `DIR ["directory"]`。

```text
BASIC> DIR "MUSIC"
```

指定directoryのfile／directoryを一覧表示します。

### SD

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。**構文:** `SD [STATUS|REMOUNT]`。

```text
BASIC> SD STATUS
```

SD状態を表示します。`SD REMOUNT`は明示的な再mountを試みます。

### SCREENSHOT

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。**構文:** `SCREENSHOT ["name"]`。

```text
BASIC> SCREENSHOT "RESULT"
```

LCDをBMPとしてSDへ保存します。Alt+Sは自動名で同種の保存を行います。

### XRECV

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL transfer command。**構文:** `XRECV "name"`。

```text
BASIC> XRECV "DATA.BAS"
```

XMODEMで1 fileを受信します。接続先とsender設定により結果は異なります。

### XSEND

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL transfer command。**構文:** `XSEND "name"`。

```text
BASIC> XSEND "DATA.BAS"
```

XMODEMで1 fileを送信します。

### YRECV

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL transfer command。**構文:** `YRECV`。

```text
BASIC> YRECV
```

YMODEMでsingle／batch fileを受信します。

### YSEND

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL transfer command。**構文:** `YSEND "name"`。

```text
BASIC> YSEND "RESULT.BAS"
```

YMODEMで1 fileを送信します。

### DATE

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL clock command。**構文:** `DATE [yyyy-mm-dd]`。

```text
BASIC> DATE 2026-10-03
```

dateを表示または設定します。RTC構成により結果は異なります。

### TIME

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL clock command。**構文:** `TIME [hh:mm:ss]`。

```text
BASIC> TIME 21:30:00
```

timeを表示または設定します。

### DATETIME

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL clock command。**構文:** `DATETIME [YYYYMMDDHHMMSS]`。

```text
BASIC> DATETIME
```

dateとtimeを表示します。14桁指定で一括設定もできます。

### SERIAL

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL console command。**構文:** `SERIAL [ON|OFF|ONLY]`。

```text
BASIC> SERIAL ON
```

LCD＋serial、LCD only、serial onlyを切り替えます。

### CONSOLE

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL console command。**構文:** `CONSOLE LCD|BOTH|SERIAL`。

```text
BASIC> CONSOLE BOTH
```

console output先を明示します。

### PROFILE

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL diagnostic command。**構文:** `PROFILE OFF|COUNT|TIME|SHOW|RESET`。

```text
BASIC> PROFILE COUNT
BASIC> RUN
BASIC> PROFILE SHOW
```

VM実行profileを取得します。通常速度は`PROFILE OFF`で測定します。

### STANDBY

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL power command。BASIC statementではありません。

```text
BASIC> STANDBY
STANDBY - PRESS ANY KEY TO WAKE
```

RAMを保持してLCDを消灯します。USB Storage所有中は拒否されます。

### MENU

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。

```text
BASIC> MENU
```

Control Centerを開きます。空promptのHOMEまたはAlt+Cも同じです。

### DIAGNOSTICS

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。**構文:** `DIAGNOSTICS`。

```text
BASIC> DIAGNOSTICS
```

Last Errorを含むSystem Informationの共通snapshotを開きます。左右でpage移動、Rでrefresh、SでUSB CDCへreport送信、Escで戻ります。未発生時はLast Error: Noneです。詳しい操作と診断内容はSystem Manualを参照してください。

### HELP

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。

```text
BASIC> HELP
```

主要commandとshortcutの概要をconsoleへ表示します。

## 22.1. 日時・文字列関数

日時・文字列関数はClassic / Structured / Directで利用できます。文字列の保存長制限は他の文字列操作と共通です。

### DATE$

> **対応モード:** Classic=対応 / Structured=対応

**分類:** BASIC function。  
**Syntax:** `DATE$()`  
**Parameters:** なし  
**Return value:** YYYY-MM-DD形式の10文字  
**Description:** 既存RTC / software clockの日付を読みます。NTP接続は開始しません。括弧が必須で、括弧なしのDATE$変数は使えます。

**Example:**

```basic
10 PRINT DATE$()
```

**Error behavior:** 引数があるとARGUMENT COUNT。時刻を取得できない場合はRTC NOT AVAILABLE。

### TIME$

> **対応モード:** Classic=対応 / Structured=対応

**分類:** BASIC function。  
**Syntax:** `TIME$()`  
**Parameters:** なし  
**Return value:** HH:MM:SS形式の8文字、24時間制  
**Description:** DATE$()と同じ時計と設定済みtimezoneを使い、再変換しません。括弧なしのTIME$変数は使えます。

**Example:**

```basic
10 PRINT TIME$()
```

**Error behavior:** 引数があるとARGUMENT COUNT。時刻を取得できない場合はRTC NOT AVAILABLE。

### TRIM$

> **対応モード:** Classic=対応 / Structured=対応

**分類:** BASIC function。  
**Syntax:** `TRIM$(text$)`  
**Parameters:** text$: 文字列  
**Return value:** 両端の空白を除いた文字列  
**Description:** ASCIIのspace・tab・CR・LF・VT・FFを両端から除きます。途中の空白は保持します。空文字列と空白のみの場合は空文字列になります。

**Example:**

```basic
10 PRINT "["+TRIM$("  CPB  ")+"]"
```

**Error behavior:** 引数数はARGUMENT COUNT、型はTYPE MISMATCH、191文字超はSTRING TOO LONG。

### LTRIM$

> **対応モード:** Classic=対応 / Structured=対応

**分類:** BASIC function。  
**Syntax:** `LTRIM$(text$)`  
**Parameters:** text$: 文字列  
**Return value:** 先頭の空白を除いた文字列  
**Description:** TRIM$と同じASCII空白を先頭から除き、末尾と途中は保持します。

**Example:**

```basic
10 PRINT "["+LTRIM$("  CPB  ")+"]"
```

**Error behavior:** TRIM$と同じ引数数・型・結果長のerrorです。

### RTRIM$

> **対応モード:** Classic=対応 / Structured=対応

**分類:** BASIC function。  
**Syntax:** `RTRIM$(text$)`  
**Parameters:** text$: 文字列  
**Return value:** 末尾の空白を除いた文字列  
**Description:** TRIM$と同じASCII空白を末尾から除き、先頭と途中は保持します。

**Example:**

```basic
10 PRINT "["+RTRIM$("  CPB  ")+"]"
```

**Error behavior:** TRIM$と同じ引数数・型・結果長のerrorです。

### REPLACE$

> **対応モード:** Classic=対応 / Structured=対応

**分類:** BASIC function。  
**Syntax:** `REPLACE$(text$,find$,replacement$)`  
**Parameters:** 3引数はすべて文字列  
**Return value:** 置換後の文字列  
**Description:** 大文字小文字を区別し、左から非重複で全置換します。空のfind$は無変更、空のreplacement$は削除です。置換結果は再検索しません。

**Example:**

```basic
10 PRINT REPLACE$("banana","an","X")
```

**Error behavior:** 引数数はARGUMENT COUNT、型はTYPE MISMATCH、191文字超はSTRING TOO LONG。

### SPACE$

> **対応モード:** Classic=対応 / Structured=対応

**分類:** BASIC function。  
**Syntax:** `SPACE$(count)`  
**Parameters:** count: 0以上192未満の有限数値。小数部は切り捨て  
**Return value:** count個のASCII space  
**Description:** 0なら空文字列、最大191文字です。SPC / STRING$は変更しません。

**Example:**

```basic
10 PRINT "A"+SPACE$(3)+"B"
```

**Error behavior:** 引数数はARGUMENT COUNT、型はTYPE MISMATCH、負数・非有限値・192以上はBAD COUNT。

## 22.2. 共通REPL commands

INFO / LASTERRORはClassic / Structured共通です。Programを変更せず、REPLから現在の状態や記録済みerrorを確認します。以下のcommandを保存済みBASIC source内のstatementとして使うことはできません。

### INFO

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。  
**Syntax:** `INFO`  
**Parameters:** なし  
**Return value:** なし  
**Description:** System Information共通のcollectorからversion / mode / program / memory / SD / Wi-Fi / audioを表示。heap取得不可はN/A。状態は変更しません。

**Example:**

```text
BASIC> INFO
```

**Error behavior:** snapshot確保不可はOUT OF MEMORY。program / Last Errorは保持します。

### LASTERROR

> **対応モード:** Classic=共通 / Structured=共通

**分類:** REPL command（BASIC statement不可）。  
**Syntax:** `LASTERROR`  
**Parameters:** なし  
**Return value:** なし  
**Description:** 既存Last Error記録のtype、message、program、source mode、Classic line / Structured row、FUNCTIONと取得済みtraceを表示します。Compile / Runtime / Directが対象です。成功やBREAKでは過去のerror記録を消しません。DIAGNOSTICS / Serialと同じreportを使用し、ソース本文は転送しません。

**Example:**

```text
BASIC> RUN
BASIC> LASTERROR
```

**Error behavior:** 記録がなければNo error recorded.。snapshot用memoryを確保できなければOUT OF MEMORY。programと記録を変更しません。



## 22.3. Formatting, Arrays, Declarations, File I/O

pictureは`0.00`固定小数、`###.##`最小幅、`000`zero fill、`+0.00`符号、`#,##0`3桁group、`0.000E+00`/`0.000E-00`指数です。小数0..17桁、整数欄1..32桁。桁あふれは幅を拡張して表示し値を切りません。丸めはC libraryのround-to-nearest（tie-to-even）に従います。user pictureをprintf formatとして実行しません。String保存上限は既存127bytesです。

### PRINT USING

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `PRINT USING picture$; value[,value...]`

**Description:** 数値をpictureで整形します。semicolonは連続表示、commaは既存14桁tab stop。末尾semicolonは改行抑制（末尾commaは改行）。

**Example (Structured):**

```basic
PRINT USING "0.00";1.25#
```

**Expected:** 1.25。Classicでは各行へ行番号を付けます。

**Error behavior:** BAD FORMAT / TYPE MISMATCH / NONFINITE FORMAT VALUE。

### FORMAT$

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `FORMAT$(number,picture$)`

**Description:** Single/Double/Integerから整形Stringを返します。Doubleは15桁以上を保持します。

**Example (Structured):**

```basic
PRINT FORMAT$(3.141592653589793#,"0.000000000000000")
```

**Expected:** 3.141592653589793。Classicでは各行へ行番号を付けます。

**Error behavior:** BAD FORMAT / TYPE MISMATCH / NONFINITE FORMAT VALUE。

### REDIM

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `REDIM name(size[,size])[,name(...)]...`

**Description:** 4型の配列を再確保し全要素を0/空文字にします。既存値は破棄。未定義arrayも確保できます。PRESERVEは非対応。

**Example (Structured):**

```basic
DIM A#(10)
A#(1)=9#
REDIM A#(20)
PRINT A#(1);":";UBOUND(A#)
```

**Expected:** 0:20。Classicでは各行へ行番号を付けます。

**Error behavior:** BAD DIMENSION / ARRAY MEMORY FULL / OUT OF MEMORY。

### ERASE

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `ERASE name[,name...]`

**Description:** 4型配列を解放し未定義へ戻します。対象arrayの領域を解放し、共有budgetへ返します。再DIM可能。

**Example (Structured):**

```basic
DIM A%(2)
ERASE A%
DIM A%(1)
PRINT A%(0)
```

**Expected:** 0。Classicでは各行へ行番号を付けます。

**Error behavior:** UNDEF'D ARRAY。

### LBOUND

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `LBOUND(array[,dimension])`

**Description:** 1D/2D arrayの下限0を返します。dimension省略=1、有効範囲1..array次元数。

**Example (Structured):**

```basic
DIM A(10)
PRINT LBOUND(A)
```

**Expected:** 0。Classicでは各行へ行番号を付けます。

**Error behavior:** UNDEF'D ARRAY / BAD DIMENSION NUMBER。

### UBOUND

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `UBOUND(array[,dimension])`

**Description:** 上限indexを返します。DIM A(10)は0..10の11要素です。

**Example (Structured):**

```basic
DIM A#(2,3)
PRINT UBOUND(A#,2)
```

**Expected:** 3。Classicでは各行へ行番号を付けます。

**Error behavior:** UNDEF'D ARRAY / BAD DIMENSION NUMBER。

### CONST

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `CONST name=constant-expression`

**Description:** stored programで4型の定数を宣言。literal、先行CONST、定数演算と純粋数学/変換を利用できます。runtime variable・RND・TIMER・user FUNCTIONは不可。代入・INPUT・READ・FOR対象はcompile error。FUNCTION内CONSTはそのscopeのみ。

**Example (Structured):**

```basic
CONST PI#=3.141592653589793#
CONST TITLE$="HEL"+"LO"
PRINT TITLE$;":";PI#
```

**Expected:** HELLO:3.141592653589793。Classicでは各行へ行番号を付けます。

**Error behavior:** CONST IS READ ONLY / CONST REQUIRES CONSTANT EXPRESSION / DUPLICATE CONST。

### OPTION EXPLICIT

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `OPTION EXPLICIT`

**Description:** stored programの最初のstatementに記述し未宣言variableをcompile errorにします。DIM scalar/array、CONST、FUNCTION parameter、LOCALが宣言。scalarとarrayは別宣言。GLOBALは先行global scalar宣言が必要。Direct非対応。

**Example (Structured):**

```basic
OPTION EXPLICIT
DIM TOTAL%
TOTAL%=16777217%
PRINT TOTAL%
```

**Expected:** 16777217。Classicでは各行へ行番号を付けます。

**Error behavior:** UNDECLARED VARIABLE / MUST BE FIRST。

### OPEN

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `OPEN filename$ FOR INPUT|OUTPUT|APPEND AS #number`

**Description:** SD root基準の共通正規化path。同時4本、#1..#4。INPUT=read、OUTPUT=置換、APPEND=追記。稼働中programや予約/staging fileは保護。重複path/handleを拒否。OUTPUTはSafeFileWriterでCLOSE/正常終了時commit。

**Example (Structured):**

```basic
OPEN "DATA.CSV" FOR OUTPUT AS #1
PRINT #1,42%
CLOSE #1
```

**Expected:** DATA.CSVへ42を保存。Classicでは各行へ行番号を付けます。

**Error behavior:** BAD FILE NUMBER / FILE ALREADY OPEN / BAD OR PROTECTED FILENAME / FILE NOT FOUND / SD CARD OWNED BY USB HOST / STORAGE BUSY / SD OPEN ERROR。

### CLOSE

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `CLOSE #number / CLOSE`

**Description:** 指定handle、または全handleを閉じます。正常終了でも自動CLOSE。BREAK/errorはOUTPUTをabortし元fileを保護。APPENDは書込済み部分をrollbackしません。Direct成功時はhandleを保持し、CLOSE/CLEAR/NEW/LOAD/RUN/errorで解放。

**Example (Structured):**

```basic
OPEN "DATA.CSV" FOR OUTPUT AS #1
PRINT #1,42%
CLOSE
```

**Expected:** 全handle解放。Classicでは各行へ行番号を付けます。

**Error behavior:** FILE NOT OPEN / SD WRITE ERROR / SD READ ERROR。

### PRINT #

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `PRINT #number,value[,value...]`

**Description:** 1行のCSVを保存。数値はSingle9桁、Double17桁、Integer10進。Stringは常にquoteし内側quoteを二重化。comma/spaceを保持。最大8fields、1record2063bytes。改行入りStringは不可。console PRINTとseparator意味が異なります。

**Example (Structured):**

```basic
OPEN "DATA.CSV" FOR OUTPUT AS #1
PRINT #1,16777217%,"A,B"
CLOSE
```

**Expected:** 16777217,"A,B" を1行保存。Classicでは各行へ行番号を付けます。

**Error behavior:** FILE NOT OPEN FOR OUTPUT / FILE FIELD LIMIT / FILE LINE TOO LONG / MULTILINE CSV NOT SUPPORTED / SD WRITE ERROR。

### INPUT #

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `INPUT #number,variable[,variable...]`

**Description:** 1physical recordをscalarへ読みます。4型を直接parse、Double/IntegerをSingle経由にしません。quoted spaces/escaped quoteを保持、unquoted外側spaceをtrim。最大8fields、各String127bytes。field数は完全一致。後続fieldでerrorの場合、先行variableへの代入は残ります。

**Example (Structured):**

```basic
OPEN "DATA.CSV" FOR INPUT AS #1
INPUT #1,I%,S$
PRINT I%;":";S$
CLOSE
```

**Expected:** 上のPRINT #例から16777217:A,B。Classicでは各行へ行番号を付けます。

**Error behavior:** FILE NOT OPEN FOR INPUT / MALFORMED CSV / MALFORMED NUMERIC INPUT / INTEGER RANGE ERROR / FILE FIELD COUNT MISMATCH / INPUT PAST END OF FILE。

### LINE INPUT #

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `LINE INPUT #number,string-variable`

**Description:** CSV decodeせず1行をStringへ保存。CR/LFは取り除きます。最大127bytes。NUL/過長lineはerror。

**Example (Structured):**

```basic
OPEN "DATA.CSV" FOR INPUT AS #1
LINE INPUT #1,S$
PRINT S$
CLOSE
```

**Expected:** 元のCSV行を表示。Classicでは各行へ行番号を付けます。

**Error behavior:** LINE INPUT REQUIRES STRING / FILE FIELD TOO LONG / INPUT PAST END OF FILE。

### EOF

> **対応モード:** Classic=対応 / Structured=対応

**Syntax:** `EOF(number)`

**Description:** INPUT fileの終端でBASIC真-1、それ以外0。1byte peekして戻すため未読dataを消費しません。

**Example (Structured):**

```basic
OPEN "DATA.CSV" FOR INPUT AS #1
PRINT EOF(1)
CLOSE
```

**Expected:** nonempty fileなら0。Classicでは各行へ行番号を付けます。

**Error behavior:** FILE NOT OPEN FOR INPUT / BAD FILE NUMBER / SD READ ERROR。

## Error Handling / Unicode Console

内部encodingはUTF-8です。`LEN`、`LEFT$`、`RIGHT$`、`MID$`、`INSTR`はUnicode code point単位で、位置は1-originです。結合文字・絵文字の結合sequenceはgraphemeとしてまとめません。保存容量、source行本文、runtime stringの容量はbyte単位です。runtime stringは終端を含む128 bytes（本文127 bytes）、UTF-8は途中で切らず格納します。不正sequenceは原byteを保持し、文字操作では不正byteを1文字、表示ではreplacement placeholderとして安全に処理します。

`ASC`はASCIIおよび単独8bit byte用途を維持します。UTF-8の複数byte文字には`ASC REQUIRES 8BIT CHARACTER`（ERR=5）です。`CHR$`は従来の整数下位8bitを1byteにします。128〜255はUnicode文字encodingではありません。

## 日本語表示と入力

| 表示mode | ASCII | unsupported Unicode | 行幅 |
|---|---|---|---|
| LEGACY | 5×7 glyph / 6×8 cell | 1 code pointに1 dummy glyph | 53 cell |
| TEXT16 | 8×16 built-in cell | SDの16×16日本語glyph、未収録はplaceholder | 半角40 / 全角20 |

Status Areaは従来の24pixel、Function Key Barは8pixelを保ちます。両方有効なTEXT16 runtime本文は18行です。起動時のbannerは本文の先頭行から表示します。幅判定はASCIIとU+FF61〜U+FF9F=半角、その他の非ASCII=全角です。SDの `/CPB/FONTS/SHINOGO16.CPF` を用いて日本語を表示します。Control Center → DisplayでRuntime／Editorの表示modeとフォントを設定できます。PSRAM FULL cacheは通常描画でSDを使わず、PSRAMなしではSRAM LRUとSDを使います。フォント未配置／未収録字形はplaceholderです。Line Editor／Full-Screen Editorは文字単位の移動・削除・検索・wrapに対応し、LOAD／SAVEでUTF-8を保持します。半角ｶﾞは2 code points／2 columns、ガは1 code point／2 columnsです。結合文字単位の編集は未対応です。

ローマ字かな入力とSD辞書の単語単位かな漢字変換はEditor、文字列keyboard INPUT、Ctrl+Spaceで切り替えたBASIC promptで利用できます。Control Center → System → Input SettingsのEditor Input ModeとProgram Input Modeは独立で、English／Hiragana／Katakana／Kana Kanjiを選びます。新しいBASIC promptはEnglishで開始し、数値INPUTもEnglishです。Ctrl+SpaceはEnglishからKana Kanjiへ、かなモードからEnglishへ切り替えます。promptの切替は入力sessionだけの状態で、保存済みEditor／Program Input設定を変更しません。Editor／文字列INPUTでは変更をそれぞれの設定へ反映します。

Editor／INPUT終了、END／STOP、BREAK、Runtime Error、Files／設定終了後も、新しいpromptへ直ちにASCII commandを入力できます。日本語source、UTF-8文字列、保存／読込、historyとSerialの完成UTF-8を置換しません。LINE INPUT #はSD読込で、keyboard入力ではありません。Ctrl+Spaceを未確定中に押すとmodeは切り替わりますが、自動確定せず、読み・元ローマ字・文字種Formを保持し、候補からは読みへ戻ります。Englishで次のASCII文字を入力すると、保持した読みとその文字を容量確認後にまとめて挿入します。Kana Kanjiへ戻すだけなら読みを再変換できます。同じ押下のrepeatで反転を繰り返しません。数値INPUTとEnglish専用dialogでは日本語へ切り替えません。

未確定中のShiftなしF1〜F5はひらがな／カタカナ／半角カタカナ／全角元ローマ字／半角元ローマ字です。BASIC promptでは、かなモードまたは未確定入力がある間にEditorと同じ文字種function案内を表示し、F1〜F10のQuick Loadを実行しません。Englishかつ未確定入力がない状態へ戻すと通常のQuick Load案内へ戻ります。未確定表示と候補窓は表示modeを変えずに重ね、候補選択中はpromptの点滅cursorを消します。Kana KanjiのSpaceで候補、Enterで確定し、入力欄の終了は独立した次のEnterです。候補Escで読みへ戻し、次の独立したEscで未確定を取り消します。取消・候補移動・文字種変更だけでは本文／dirtyを変更しません。完成文字列のUTF-8 byte容量を事前検査して一括挿入し、容量不足や辞書失敗時は読みと元の本文を保持します。

標準Mは `/CPB/DICT/SKK_M.CPD`、任意の追加Lは `/CPB/DICT/SKK_L.CPD` へ配置し、EditorメニューのDictionaryまたはSystem → Input Settings → Dictionaryで主辞書を選びます。送り仮名付き変換には更新した辞書が必要で、旧CPBDICT v1の送りなし変換は利用できます。`taberu`／`kaku`／`yomu`をSpace変換すると「食べる」／「書く」／「読む」も選べます。読み全体の完全一致を先に、その後は語幹の長い順、同じkeyは原辞書順で候補を並べ、完成文字列の重複を除きます。

起動後の入力待ちに選択辞書だけを小分けに先行準備します。未完了なら初回変換で途中の検証を引き継ぎ、明示的な辞書選択では全fileを検証します。標準M／LのSHA-256がfirmwareの照合値と一致した場合は配布時の構造検証結果を利用し、旧辞書・自作辞書・一致しない辞書はCRCと全構造を検証します。Dictionary windowは検証段階と百分率を表示し、Escで取り消せます。初回変換に残った検証も `DICTIONARY CHECK` 窓に表示し、Escで読みへ戻れます。取消や失敗では元の選択と読みを保持し、検証完了後だけ新しい辞書を適用します。

送りありkeyで得た語幹へ入力の送り仮名をそのまま連結する単語変換です。境界候補により意図しない活用形が候補に混じる場合があります。厳密なSKK送り仮名block照合、完全な活用解析、文脈解析、連文節変換、学習、ユーザー辞書／単語登録は行いません。完成候補は最大192 UTF-8 bytes、候補pageは8件です。語幹＋送り仮名が上限を越える候補は全体を除外し、切り詰めて確定しません。1検索の候補参照が4,096件を越える場合は変換を中止して読みを保持します。未完成のローマ字suffixがある間は送りあり候補を追加しません。

### ON ERROR GOTO

> **対応モード:** Classic=対応 / Structured=非対応

**分類:** runtime error trap。**構文:** `ON ERROR GOTO line` / `ON ERROR GOTO 0`。stored Classic program用でDirect modeは非対応です。0でtrapを解除します。handler内の再errorは同じhandlerで再捕捉せず、従来のruntime error表示で終了します。BREAK、END、STOPはtrapしません。内部IL不整合は復帰せず終了します。

```basic
10 ON ERROR GOTO 100
20 A=1/0
30 PRINT "CONTINUE"
40 END
100 PRINT ERR;":";ERL
110 RESUME NEXT
```

期待結果は`11:20`、`CONTINUE`です。

### RESUME

> **対応モード:** Classic=対応 / Structured=非対応

**構文:** `RESUME` / `RESUME NEXT` / `RESUME line`。error発生文を再実行、次のstatementへ進む、指定行へ進む、の順です。同一行のcolon区切りもstatementとして扱います。expression stack、FOR、GOSUB深度をerror発生前へ戻します。handler外は`RESUME WITHOUT ERROR`（ERR=20）です。解除後のRESUMEも無効です。

```basic
10 ON ERROR GOTO 100
20 A=1/B
30 PRINT A
40 END
100 B=2
110 RESUME
```

期待結果は`0.5`です。

### TRY

> **対応モード:** Classic=非対応 / Structured=対応

**構文:** `TRY` / `CATCH` / `END TRY`。共通runtime error基盤で最内側の未処理TRYが捕捉します。nested TRY、FUNCTION、recursionから外側への伝播に対応します。最大16の実行中TRYです。FUNCTIONは最大16呼出深度です。正常終了はCATCHを飛ばします。FINALLY、CATCH条件、SUBは非対応です。

```basic
TRY
    A=1/0
CATCH
    PRINT ERR
END TRY
PRINT "CONTINUE"
```

期待結果は`11`、`CONTINUE`です。

### CATCH

> **対応モード:** Classic=非対応 / Structured=対応

**構文:** `CATCH`。TRYごとに1つ必要です。CATCH内でのerrorは外側のTRYへ伝播し、外側がなければruntime errorで終了します。ERRは最新error、ERLは0です。診断内部にはphysical source row、PC、FUNCTION traceを保持します。

```basic
TRY
    PRINT SQR(-1)
CATCH
    PRINT ERR
END TRY
```

期待結果は`5`です。

### END TRY

> **対応モード:** Classic=非対応 / Structured=対応

**構文:** `END TRY`。TRY scopeを閉じます。RETURN／EXIT FOR／EXIT DOでscopeを離れる場合もhandlerを解放します。END／STOP／BREAK／unhandled errorでRUN-local handlerを破棄します。

```basic
TRY
    PRINT "OK"
CATCH
    PRINT "ERROR"
END TRY
```

期待結果は`OK`です。

### ERR

> **対応モード:** Classic=対応 / Structured=対応

**分類:** zero-argument numeric function。**構文:** `ERR` / `ERR()`。各RUNの初期値は0、捕捉後は最新error codeを保持します。message本文は既存の診断と同じです。

| Code | 意味 |
|---|---|
| 0 | errorなし |
| 1 | その他のruntime error |
| 4 | OUT OF DATA |
| 5 | domain / invalid string argument / Unicode ASC |
| 6 | numeric / stack overflow |
| 7 | out of memory / array capacity |
| 9 | subscript / array dimension |
| 11 | division by zero |
| 13 | type mismatch |
| 20 | RESUME WITHOUT ERROR |
| 52 | file / CSV error |
| 255 | 内部IL不整合（捕捉しない） |

```basic
10 PRINT ERR
```

期待結果は`0`です。番号は安定した分類です。分類されていない追加エラーは1を使用します。

### ERL

> **対応モード:** Classic=対応 / Structured=対応

**分類:** zero-argument numeric function。**構文:** `ERL` / `ERL()`。Classicのerror source行番号を返します。Structuredおよびerrorなしは0です。内部source rowと公開Classic行番号を混同しません。

```basic
10 ON ERROR GOTO 100
20 A=1/0
30 END
100 PRINT ERL
110 RESUME NEXT
```

期待結果は`20`です。

### SCREENMODE

> **対応モード:** Classic=対応 / Structured=対応

**分類:** Runtime Console表示命令。**構文:** `SCREENMODE LEGACY` / `SCREENMODE TEXT16`。mode指定は可読keywordです。同じmodeへの指定でも本文をclearし、HOMEへ戻ります。MODE変更はRuntime Consoleだけに適用し、Editor／Control Center設定と恒久設定を変更しません。REPLのRUN／Direct終了、END／STOP／BREAK／unhandled error後は最後の表示modeと出力を保持します。Control CenterのRuntime Screen Modeは次のRUN開始時に適用します。未設定の既定値はLEGACYです。

```basic
10 SCREENMODE LEGACY
20 PRINT "ABC日本語"
30 SCREENMODE TEXT16
40 PRINT "ABC日本語"
50 PAUSE
60 END
```

LCDのTEXT16はSDのCPFフォントから日本語を16×16で表示します。フォント未配置／未収録字形は16×16 placeholderです。LEGACYは各Unicode文字を6×8 placeholderで表示します。Serialは元UTF-8 byteを出力します。PAUSEで表示を確認し、キーで終了しても最後のTEXT16表示と出力を残して次のpromptへ戻ります。表示modeの同値再設定による消去と、明示的なSCREENMODE命令のclear動作は別です。

## 23. Quick Reference（alphabetical）

### Statements

`Assignment / LET`、`BEEP`、`Block IF / ELSEIF / ELSE / END IF`、`BOX`、`CASE`、`CASE ELSE`、`CIRCLE`、`CLOSE`、`CLS statement`、`COLOR`、`COLORHSV`、`CONST`、`DATA`、`DIM`、`DO / LOOP`、`END`、`END FUNCTION`、`END SELECT`、`ERASE`、`EXIT DO`、`EXIT FOR`、`FLUSH`、`FOR / NEXT`、`FUNCTION`、`GDEF`、`GLOBAL`、`GLOCATE`、`GOSUB`、`GOTO`、`GPALETTE`、`GPRINT`、`I2C SCAN`、`I2CWRITE`、`INPUT`、`INPUT #`、`LINE`、`LINE INPUT #`、`LOADIMAGE`、`LOCAL`、`LOCATE`、`ON ... GOSUB`、`ON ... GOTO`、`OPEN`、`OPTION EXPLICIT`、`PAINT`、`PAUSE`、`PLAY`、`PRINT`、`PRINT #`、`PRINT USING`、`PSET`、`RANDOMIZE`、`READ`、`REDIM`、`REM / apostrophe comment`、`RESTORE`、`RETURN - Classic GOSUB return`、`RETURN expression - Structured FUNCTION return`、`SAVEIMAGE / SAVE IMAGE`、`SCREEN`、`SELECT CASE`、`Single-line IF`、`SLEEP`、`STOP`、`WAVPAUSE`、`WAVPLAY`、`WAVRESUME`、`WAVSTOP`、`WHILE / WEND`

### Functions

`ABS`、`ACOS`、`ASC`、`ASIN`、`ATAN2`、`ATN`、`CDBL`、`CHR$`、`CINT`、`CLAMP`、`COS`、`CSNG`、`DATE$`、`DEG`、`EOF`、`EXP`、`FORMAT$`、`I2CREAD`、`INKEY`、`INSTR`、`INT`、`LBOUND`、`LEFT$`、`LEN`、`LN`、`LOG`、`LTRIM$`、`MAX`、`MID$`、`MIN`、`PI`、`PLAYING`、`POINT`、`RAD`、`REPLACE$`、`RIGHT$`、`RND`、`RNDI`、`RTRIM$`、`SGN`、`SIN`、`SPACE$`、`SPC`、`SQR`、`STR$`、`STRING$`、`TAB`、`TAN`、`TIME$`、`TIMER`、`TRIM$`、`UBOUND`、`VAL`

### Operators

算術: `+`、`-`、`*`、`/`、`^`、`MOD`、整数除算`\`。shift／bit: `<<`、`>>`、`XOR`。比較: `=`、`<>`、`<`、`<=`、`>`、`>=`。logical: `NOT`、`AND`、`OR`。整数除算・ビット演算の例は「Operators \\, <<, >>, XOR」を参照してください。

### REPL commands

`CLEAR`、`CLS command`、`CONSOLE`、`DATE`、`DATETIME`、`DIAGNOSTICS`、`DIR`、`EDIT`、`FILES`、`HELP`、`INFO`、`LASTERROR`、`LIST`、`LOAD`、`MENU`、`NEW`、`PROFILE`、`RUN`、`SAVE command`、`SCREENSHOT`、`SD`、`SERIAL`、`STANDBY`、`TIME`、`XRECV`、`XSEND`、`YRECV`、`YSEND`

## 24. 型変換・local宣言

### LOCAL

> **対応モード:** Classic=非対応 / Structured=対応

**構文:** `LOCAL name[,name...]`。FUNCTION body先頭、実行statementより前に置きます。suffixで各local型を指定します。初期値は数値0／空文字列。parameter／GLOBALと同名、配列、initializerは非対応です。

```basic
FUNCTION BUMP%(N%)
LOCAL X%,D#
X%=N%+1%
D#=1#/3#
RETURN X%
END FUNCTION
PRINT BUMP%(16777217%)
```

期待結果は16777218です。

### CDBL

> **対応モード:** Classic=対応 / Structured=対応

`CDBL(expression)`はDoubleへ変換します。argument式もDouble contextで評価します。

```basic
10 PRINT CDBL(1/3)
```

期待結果は0.33333333333333331です。

### CSNG

> **対応モード:** Classic=対応 / Structured=対応

`CSNG(expression)`はSingleへ変換し、binary32へ丸めます。

```basic
10 PRINT CSNG(1#/3#)
```

期待結果は0.3333333です。

### CINT

> **対応モード:** Classic=対応 / Structured=対応

`CINT(expression)`は有限性とint32範囲を確認して0方向へ切り捨てます。INT(-1.9#)は-2、CINT(-1.9#)は-1です。

```basic
10 PRINT CINT(-1.9#)
```

期待結果は-1です。

Error / Consoleの参照項目は `ON ERROR GOTO`、`RESUME`、`TRY`、`CATCH`、`END TRY`、`ERR`、`ERL`、`SCREENMODE` です。
