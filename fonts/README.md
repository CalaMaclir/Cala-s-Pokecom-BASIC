# TEXT16 SD fonts

`CPB` directoryをSD rootへコピーしてください。配置は `/CPB/FONTS/SHINOGO16.CPF` と `/CPB/FONTS/SHINOMIN16.CPF` です。既定はShinonome 16 Gothicです。フォント全体はUF2に含みません。

Control Center → DisplayでRuntimeとEditorのLEGACY／TEXT16を独立設定し、TEXT16 Fontで有効なCPFを選択します。両方LEGACYなら起動時のフォント読込はありません。最初にTEXT16を使う際に検証・読込します。PSRAM FULLならSDを外してもロード済みフォントを使用できます。PSRAMなし／領域不足はSRAM LRU、SD miss時はplaceholderです。

追加フォントは `tools/build_cpf16.py` で変換した有効なCPF16 v1を同じdirectoryへ置いてください。ASCIIはbuilt-in、非ASCIIは2 columnsという表示幅は維持します。

```sh
python3 tools/build_cpf16.py input.bdf -o CUSTOM.CPF --name "Custom 16" --style "Gothic"
python3 tools/build_cpf16.py --validate CUSTOM.CPF
```

元BDFは8／16×16、baseline 14px、descender 2pxに収まるものを使います。TTF／OTFは直接入力できません。Unicode mapping、CRC、file size不一致のファイルは選択できません。

許諾・出典・原本は [Shinonome notices](../third_party/shinonome/README.md) を参照してください。
