# CPF16 v1

> 形式記録。現行版での導入手順は[マニュアル一覧](../../../manual-ja.md)から確認できます。

拡張子 `.CPF`、1bit bitmap、code point lookup用の形式です。headerとmapping整数はlittle-endian、bitmap rowはMSB-left／big-endianです。UTF-8 byte列をmapping keyにはしません。

| Byte offset | Size | 内容 |
|---|---|---|
| 0 | 8 | `CPF16` + NUL×3 |
| 8 | 2 | format version = 1 |
| 10 | 2 | header size = 128 |
| 12 | 4 | flags = 0（未知flagは拒否） |
| 16 | 4 | glyph count、1〜65536 |
| 20 | 4 | mapping offset = 128 |
| 24 | 4 | bitmap offset = 128 + glyph count×12 |
| 28 | 4 | file size、上限3 MiB |
| 32 | 4 | CRC32、当fieldを0としてfile全体を計算 |
| 36 | 4 | half width=8、full width=16、height=16、reserved=0 |
| 40 | 48 | font name、printable ASCII、NUL終端・残り0 |
| 88 | 16 | style、printable ASCII、NUL終端・残り0 |
| 104 | 24 | reserved=0 |

mapping recordは12 bytes: Unicode scalar u32、絶対bitmap offset u32、pixel width u8（8／16）、reserved 3 bytes（0）。code point昇順・重複禁止、surrogateは禁止します。bitmapはmapping順に連続配置し、8×16は16 bytes、16×16は32 bytes。余剰byteは拒否します。CRC32はIEEE polynomial 0xEDB88320、initial/final XOR 0xFFFFFFFFです。

Firmwareはheader、境界、全file CRC、各mapping、bitmap領域を検証した後のみ使用します。PC validatorも同条件です。BMPの257個のpage boundary（1028 bytes）からmappingのbinary searchへ進み、supplementary領域もbinary searchです。SRAM LRUの64項目を確認した後のmap探索は線形ではありません。

既存のStage 3表示幅はASCII=1、非ASCII=2 columnsです。8pxの非ASCII字形も2 columnsの左側に配置し、この形式のpixel widthでEditor／runtimeの幅仕様を変更しません。
