# Shinonome / 東雲 0.9.11

16-dot GothicをCPBの標準日本語フォント、16-dot Minchoを選択可能な追加フォントに使用します。ASCII表示はfirmware内の既存フォントを優先します。

## 出典と許諾

信頼できるDebian upstream source archiveから原本を取得しました。

- Upstream: http://openlab.ring.gr.jp/efont/shinonome/
- Source: https://deb.debian.org/debian/pool/main/x/xfonts-shinonome/xfonts-shinonome_0.9.11.orig.tar.gz
- Archive SHA-256: `b5527bbd77a4d8df66c938015c3c85f75da488cfd4d3d9366f6563b090b32895`
- Version: 0.9.11

原文LICENSEは全フォントデータ・ドキュメント・スクリプトをPublic Domainとし、改変、他形式への変換、組み込み、再配布を明示的に許可しています。AUTHORS記載の制作者は権利を行使しないとしています。今回のCPF変換、SD用フォントのbundle配布はこの許諾範囲です。無保証です。原本のLICENSE／AUTHORSをEUC-JPで保存し、同一内容のUTF-8版も添付しました。BDFのCOPYRIGHT／COMMENTはそのまま保存しています。16-dot主要制作者は古川泰之氏、/efont/関連の表示および元のjiskan16由来表示はAUTHORS／BDFを参照してください。

| Source | 用途 |
|---|---|
| shnmk16.bdf | JIS X 0208 16×16 Gothic |
| shnmk16min.bdf | JIS X 0208 16×16 Mincho |
| shnm8x16r.bdf | JIS X 0201 8×16 |

## 再生成

Python標準ライブラリのみで、repository rootから実行します。

```sh
python3 tools/build_cpf16.py --standard
python3 tools/build_cpf16.py --check-standard
```

`fonts/CPB/FONTS/manifest.json`にglyph数、mapping数、file size、CRC32、欠落数、SHA-256を記録します。生成物は日時・絶対pathを含まず、同じ原本からbyte一致で再生成できます。原本と生成物を同じライセンス表示とともに配布します。生成物にCPB本体のBSDライセンスを適用してはいません。
