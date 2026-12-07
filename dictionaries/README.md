# CPBかな漢字変換辞書

通常配布物の `dictionaries/CPB` フォルダーをSD rootへコピーし、`/CPB/DICT/SKK_M.CPD` を配置してください。日本語fontは `fonts/CPB/FONTS` から配置します。Editor HOME／Alt+C → Input Mode → Kana Kanjiで日本語入力を設定し、`nihongo` → Space → 日本語 → Enterで確定できます。

EditorメニューまたはControl Center → System → Input Settings → DictionaryでM／Lを選びます。Mは標準辞書です。Lを使う場合は、追加L辞書キットの `CPB` をSD rootへコピーして `/CPB/DICT/SKK_L.CPD` を配置してください。追加キットにfirmwareやfontは含みません。選択した辞書が利用不能な場合も、読みを保持してかな入力を続けられます。

公式SKK辞書の送りなし項目と、対応する送りあり項目をUTF-8のCPBDICT v1へ変換しています。読み全体の完全一致候補を先に、かな語幹と送り仮名prefixの候補を後に表示します。`taberu` → 食べる、`kaku` → 書く、`yomu` → 読むを変換できます。候補へ入力した送り仮名を連結する単語変換であり、文脈解析やすべての活用の保証はありません。

旧Stage 8のCPBDICT v1辞書でも送りなし変換を利用できます。送り仮名付きの変換には、送りあり項目を収録した更新済みM／L辞書が必要です。同じfilenameでも旧辞書には送りあり項目がありません。

| 固定辞書 | 送りなしkey | 送りありkey | 候補数 | 生成物byte数 |
|---|---:|---:|---:|---:|
| M | 6,474 | 1,412 | 12,174 | 385,022 |
| L | 131,829 | 15,663 | 203,524 | 8,486,398 |

原本・COPYING・出典は `third_party/skk` にあります。M／Lの原本commitはともに `0a164e6b990c5eb5b59eb7d8789f08865dc2f644` で固定し、生成にネットワークを使用しません。原本と変換後の辞書はGPL-2.0-or-laterです。firmware／fontの既存licenseはそれぞれのnoticeを参照してください。SD fileとして分離したことだけを理由に配布義務がなくなるとは扱いません。

再生成と検証は完全なsource treeで行います。

```sh
python3 tools/build_cpd.py --build-standard
python3 tools/build_cpd.py --check-standard
python3 tools/build_cpd.py --build-large
python3 tools/build_cpd.py --check-large
```

原本はEUC-JPで保持し、PC上の変換器がUTF-8へdecodeします。UTF-8原本を指定する場合は `--encoding utf-8` を使用します。各manifestには原本commit／Git blob／SHA256、converter hash、設定、生成物hash／サイズ、送りあり／送りなしの収録数と除外理由を記録します。

注釈は除去し、重複候補は原本の最初の出現順を維持します。数値読み、非対応の読み、式・escape・送り仮名blockを含むentryは除外します。数値候補、制御文字、空候補、長さ上限を超える候補も挿入しません。変換器は式を実行せず、SKK構文の断片を文字列として収録しません。

初回のCRC・全record検証と、その後の索引検索を分けています。辞書をPCで書き換える場合はUSB Storageの明示的なhandoffを使い、CPBへ戻して再mountまたは再起動してください。使用中の外部書換えを自動検知する保証はありません。
