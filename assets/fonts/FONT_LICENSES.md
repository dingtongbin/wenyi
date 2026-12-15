# Bundled font assets

These fonts are deterministic test fixtures for the
`wenyi_windows_font_corpus` gate. They are not required by the shipped runtime
library, which keeps its embedded OFL fallback face and does not open these
files at run time.

## Fonts

| File | Upstream source | Copyright | License | SHA-256 |
| --- | --- | --- | --- | --- |
| `NotoSansSC-Corpus.ttf` | <https://github.com/google/fonts/tree/main/ofl/notosanssc> | Copyright 2014-2021 Adobe, Reserved Font Name 'Source' | `NotoSansSC-OFL.txt` | `516dd68adfb9bd25d06be3b335610bb210d0c7226fbc45bd9b8348f686bfb8d5` |
| `NotoSansArabic-Corpus.ttf` | <https://github.com/google/fonts/tree/main/ofl/notosansarabic> | Copyright 2022 The Noto Project Authors | `NotoSansArabic-OFL.txt` | `a941560597f3ae3f16ce1ff6e05ef2d7d1497929ad7b270e739f2e45202e8efc` |
| `NotoEmoji-Corpus.ttf` | <https://github.com/google/fonts/tree/main/ofl/notoemoji> | Copyright 2013 Google LLC | `NotoEmoji-OFL.txt` | `5ace3d2345bf1744f0901ef1bd829b5aec1c21072c0c88dcd2d3ad312858c40d` |

Upstream source files and their SHA-256:

| Source file | SHA-256 |
| --- | --- |
| `NotoSansSC[wght].ttf` (variable) | `a3041811a78c361b1de50f953c805e0244951c21c5bd412f7232ef0d899af0da` |
| `NotoSansArabic[wdth,wght].ttf` (variable) | `63111b5b2e074dd48cc67692e0a2726d86ee94c1c37fe8598257b7b4e87e869e` |
| `NotoEmoji[wght].ttf` (variable) | `de6c18832938afc99caf132b39d6a30a19bac7f2e812e28db2535b4608d27551` |

All three bundled files are corpus subsets built with fontTools 4.63.0. The
subsets keep the shaping tables (`--layout-features=*`); the renderer now
initializes the ICU loader when a font is created, which fixed a lazy-init race
that previously made Arabic shaping alternate between joined and isolated forms
across processes. After that fix the three subsets render deterministically.

Font preparation (fontTools 4.63.0, run from a staging directory):

```text
python -m fontTools.varLib.instancer NotoSansSC-VF.ttf wght=400 -o NotoSansSC-400.ttf
python -m fontTools.subset NotoSansSC-400.ttf --text-file=corpus/cjk.txt \
  --layout-features=* --output-file=NotoSansSC-Corpus.ttf

python -m fontTools.varLib.instancer NotoSansArabic-VF.ttf wght=400 wdth=100 \
  -o NotoSansArabic-400.ttf
python -m fontTools.subset NotoSansArabic-400.ttf --text-file=corpus/arabic.txt \
  --layout-features=* --output-file=NotoSansArabic-Corpus.ttf

python -m fontTools.subset NotoEmoji-VF.ttf \
  --text-file=corpus/symbols.txt --text-file=corpus/emoji.txt \
  --output-file=NotoEmoji-Corpus.ttf
```

## Corpus text

The corpus text files are recorded so the gate output can identify the exact
input bytes:

| File | SHA-256 |
| --- | --- |
| `corpus/cjk.txt` | `16603eb703a221c2e92ac59c5dfe3b4575b2104535bdf4996ea6bd8124579a30` |
| `corpus/arabic.txt` | `034b2089c49526b29b5d4a471cbf2186c2802b67d6fd5b53dd460055fc57d6f8` |
| `corpus/symbols.txt` | `8eb89f222db7e80242aaac99dccf7985d3c46d353688c743196b87db672ff8fc` |
| `corpus/emoji.txt` | `fe73335e3e67d88d0aecf8f1a3c9f38426e36c2054ad81747756f0907a078382` |

The gate verifies every bundled font digest before loading it and writes the
same file names and digests into `build/debug/font_corpus/corpus.json`; the
installed-font mode is the separate `--installed` fallback test.
