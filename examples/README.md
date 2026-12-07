# Examples

`examples/` は **Cala's Pokecom BASIC の利用者向けデモプログラム**です。
このdirectoryはpublic repositoryとRelease packageへ公開します。
回帰テスト、性能測定、意図的なエラー／BREAK確認などのdevelopment専用fixtureは含めません。

| Folder | Purpose | Programs |
|---|---|---|
| `basic/` | 基本構文・主要機能の導入 | `hello.bas`, `v06_features.bas` |
| `graphics/` | 2D graphics／3D描画 | `graphics.bas`, `Lissajous_Gallery.BAS`, `3dhat.bas`, `3dhat_mesh.bas` |
| `fractals/` | Mandelbrot／Julia等の描画・text表現 | `mandel_graphics.bas`, `julia_graphics.bas`, `mandel_text.bas`, `picocalc_mand.bas` |
| `music/` | MML／複数voice | `CPB_BACH_MEGADEMO.BAS` |
| `showcase/` | 複数機能を組み合わせた大規模demo | `CPB_V085_LONG_LINE_MEGADEMO.BAS` |
| `structured/` | Structured BASICの正常終了例 | `square.bas`, `wrap.bas`, `local_scope.bas`, `global_scope.bas`, `factorial.bas`, `block_if.bas` |

## Structured BASIC expected results

| File | Expected |
|---|---|
| `structured/square.bas` | `144` |
| `structured/wrap.bas` | `[CPB]` |
| `structured/local_scope.bas` | `16` / `100` |
| `structured/global_scope.bas` | `10` / `30` / `30` |
| `structured/factorial.bas` | `120` |
| `structured/block_if.bas` | `GOOD` |

BAS fileはdirectory構造を保ったままFAT32 SDへcopyし、Filesまたは`LOAD`から実行できます。
Graphics／3D／audio系はPicoCalc実機のdisplay／audio hardwareを使用します。

`showcase/CPB_V085_LONG_LINE_MEGADEMO.BAS` のline 100 bodyは2,047 charactersです。
長いsourceを含むためSD CARDまたはINTERNAL PSRAM backendでの利用を推奨します。
`RMBASIC.CFG` は設定例としてrootに残しています。
