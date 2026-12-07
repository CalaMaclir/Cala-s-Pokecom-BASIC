# Cala's Pokecom BASIC Version 1.0

v1.00 supports signed Web updates, SRAM arrays and hybrid VM/Native execution. The firmware and distribution filenames identify this version as `1.0`.

For ClockworkPi PicoCalc with Raspberry Pi Pico 2 W. Copyright (C) 2026 Cala Maclir.

Single, Double, Integer and String, numeric formatting, array management, declarations and SD CSV I/O are available. See the [release checklist](docs/release/v1.0-release-checklist.md) for hardware acceptance and publication status.

[日本語](README.md) | [Public releases](https://github.com/CalaMaclir/Cala-s-Pokecom-BASIC/releases)

## Install and run

Extract the complete `CPokecombasic-v1.0-build<number>-pico2w-stable.zip`. Flash build/CPokecombasic.uf2 using BOOTSEL. On Windows, keep flash-cpb.cmd at ZIP root and UF2 in build/, put picotool.exe on PATH, close serial terminals and return USB Storage to CPB before updating. flash-cpb.cmd is included only in the complete ZIP, not as a standalone release asset.

At BASIC>, enter:

```basic
10 PRINT "HELLO CPB"
20 END
RUN
SAVE "HELLO"
```

For Structured BASIC, choose Control Center → Editor → New Program → Structured BASIC. Edit this source, open the Editor menu with HOME (PicoCalc Shift+Tab) or Alt+C, choose Save, exit with Esc and RUN; the result is 144.

```basic
PRINT SQUARE(12)
FUNCTION SQUARE(X)
    RETURN X*X
END FUNCTION
```

## Features

LOADIMAGE / SAVEIMAGE and the SAVE IMAGE compatibility alias work in both stored BASIC modes. INFO / LASTERROR are REPL commands. DATE$() / TIME$(), TRIM$ / LTRIM$ / RTRIM$ / REPLACE$ / SPACE$ are available. NEW / LOAD / Files / quick keys share Save / Discard / Cancel protection.

The Native engine can execute compiled numeric code alongside VM services for SD file I/O in the same RUN. It prioritizes loops when compiling a whole program would exceed the available code space.

Classic and Structured BASIC support block control, DATA/READ/RESTORE, numeric and string functions. LOG is base 10; LN is the natural logarithm. Single is the default numeric type; # selects Double and % selects Integer. PRINT USING, FORMAT$, REDIM, ERASE, CONST, OPTION EXPLICIT and SD CSV I/O are available.

Keyboard-I2C diagnostics/passive recovery and storage/standby ownership checks are available. Wi-Fi supports up to five Enabled/Disabled profiles, deletion, a five-second scan observation, strongest-known-AP selection with fallback, and ESC/BREAK cancellation. Password entry is visible while typing on the small screen; stored passwords are not displayed by menus or diagnostics. Master Wi-Fi always starts OFF.

Each new BASIC prompt starts with English keyboard input: after Japanese or fullwidth input in the Editor or a program, type LIST/RUN immediately. Ctrl+Space switches English directly to Kana Kanji, or kana to English; the next prompt starts English again. The same shortcut is available in the Editor and string INPUT. Prompt switching is local to the input session; Editor Input Mode and Program Input Mode remain independent saved settings under Control Center → System → Input Settings. Numeric INPUT and settings dialogs use English. Japanese source, display, storage, history and completed UTF-8 serial input remain supported.

Romaji input supports Hiragana, Katakana and word-level Kana Kanji in the Editor, string INPUT and an explicitly switched BASIC prompt. Select Kana Kanji from the Editor's HOME/Alt+C → Input Mode. Copy dictionaries/CPB from the normal ZIP to the SD root (/CPB/DICT/SKK_M.CPD). The optional L dictionary kit supplies /CPB/DICT/SKK_L.CPD; choose Dictionary in the Editor menu or System → Input Settings. Old dictionaries retain exact-reading conversion; updated dictionaries add okuri entries. Type nihongo, Space, then Enter to insert 日本語; taberu/kaku/yomu also offer 食べる/書く/読む. Okuri conversion joins dictionary stems and the entered suffix, without full inflection analysis, context analysis, phrase segmentation or learning.

While composing, unshifted F1–F5 select Hiragana, Katakana, halfwidth Katakana, fullwidth original Roman text, and original ASCII. Enter confirms only; Esc returns candidates to the reading, then cancels it on the next independent press. Without a composition Editor F1 saves the program; Ctrl+Space switches English/Kana Kanji. The empty English BASIC prompt retains F1–F10 Quick Load/Run, while kana input displays dedicated IME function labels. The input cursor is hidden during candidate selection. Save and Save As remain in the Editor popup menu. Ctrl+A moves to line start. PicoCalc uses Shift+F1 through Shift+F5 for F6 through F10. In Files, HOME/Alt+C/Tab opens an operation popup; choose Go to Root to return to the SD root. Existing file shortcuts remain available.

Dictionary selection displays validation progress inside its window and supports Esc cancellation before applying the new choice. Standard M/L dictionaries are checked against fixed firmware SHA-256 identities. Older or modified dictionaries pass the full structural validation before use. Candidate overlays preserve the display outside their window.

REPL program and Direct execution retain their final display mode and output. The saved Runtime Screen Mode applies when the next RUN starts. Setting the same display mode again does not clear the screen.

Files → Bluetooth Files sends and receives one saved SD file using Classic OPP. Transfers are limited to 32MiB and existing ASCII path rules. Send, receive, overwrite and numeric pairing confirmations start at Cancel. Bluetooth keyboards require explicit consent for a temporary disconnect. BASIC/editor state is preserved; receiving UF2 does not update firmware. Interoperability depends on the peer OS, adapter and settings. See the [operation guide](docs/system-manual-ja.md).

## Storage and limits

| Backend | Source rows | Characters per row |
|---|---:|---:|
| INTERNAL PSRAM / SD | 1024 | 2047 |
| INTERNAL SRAM fallback | 256 | 191 |

Prompt/Direct input remains 191 characters. Editor Undo/Redo needs PSRAM and a 256 KiB history allocation. Structured numbers (00001  code) are display-only; continuation number fields are blank and saved BAS/LIST are unnumbered. Tab inserts spaces to four-column stops.

FUNCTION: 32 functions, 8 parameters, 128 scalar locals including parameters, call depth16, strings127 characters, globals64. IL1536 slots and string pool6144 bytes can limit programs before source capacity. Large string frames may exhaust SRAM before depth16. Arrays inside functions, SUB, labels and STATIC are unsupported.

To upgrade from v0.94, back up BASIC files and RMBASIC.CFG, then flash the v1.00 UF2 through USB BOOTSEL. For later updates, use signed Web updates or the SD update option. Session metadata uses version 2; Compiled Cache format 10 is separate and old/corrupt entries become misses. Routine SD erasure is unnecessary. Standby preserves RAM and is not power-off. Keyboard BIOS updating is not an installation requirement.

## Manuals and samples

[Japanese manual index](docs/manual-ja.md). PDFs are stored in docs/ and included in the complete Actions build artifact ZIP.

- [Install (Japanese)](docs/install-manual-ja.md) / [v1.0 PDF](docs/Cala-Pokecom-BASIC-v1.0-Install-Manual-ja.pdf)
- [System (Japanese)](docs/system-manual-ja.md) / [v1.0 PDF](docs/Cala-Pokecom-BASIC-v1.0-System-Manual-ja.pdf)
- [Programming Reference (Japanese)](docs/programming-reference-ja.md) / [v1.0 PDF](docs/Cala-Pokecom-BASIC-v1.0-Programming-Reference-ja.pdf)
- [Release notes](docs/release/v1.0-release-notes.md)
- [Known limitations](docs/release/v1.0-known-limitations.md)
- [Examples and expected results](examples/README.md)

Release assets: complete Actions ZIP, identical standalone normal UF2, three Japanese PDFs and SHA256SUMS.txt. The updater is provided only within the complete ZIP.

## Build and license

Use Pico SDK2.3.1 and pinned CMake dependencies.

```sh
export PICO_SDK_PATH=/path/to/pico-sdk
cmake -S . -B build -G Ninja -DPICO_BOARD=pico2_w
cmake --build build
```

[BSD 3-Clause](LICENSE). Preserve third_party/minimp3/LICENSE (CC0) and upstream dependencies' notices. See [third-party notices](docs/THIRD_PARTY_NOTICES.md).


## Development rules

See the [release notes](docs/release/v1.0-release-notes.md) for the supported features and current limitations.
