# IncuNest user manual

Instructions for Use (IFU) of the IncuNest V19 neonatal incubator, written in Markdown and exported to Word and PDF.

Status: **draft**. Text marked `[PENDING: ...]` is waiting for a decision, a test or a firmware fix. The cover prints "DRAFT — not for clinical use" while `draft: true` in `metadata.yaml`.

## Layout

| Path | Content |
|---|---|
| `en/NN-*.md` | Chapters, joined in file-name order. `00-quick-guide.md` is the 2-page quick guide at the start of the manual. |
| `en/metadata.yaml` | Data printed on the cover, header, footer and back cover: product name, hardware and firmware versions, document reference, manufacturer, tutorials URL. |
| `en/img/` | Screenshots (`<name>_en.png`) and photos (`photo_*.jpg`). Stored with Git LFS. |
| `tools/export.py` | Exports Word and PDF to `build/`. |
| `tools/build_reference.py`, `tools/covers.py`, `tools/callouts.lua`, `tools/lo_pdf.py` | Page styles, cover and back cover (with the tutorials QR), warning/caution/note boxes and PENDING marks, PDF printing with LibreOffice. |
| `tools/assets/` | Logos for the covers. |
| `tools/capture.py`, `tools/captures.csv`, `tools/recipes.txt` | Screenshot capture from the touchscreen: the list of screenshots, and the touch sequences that set up each screen. |
| `build/` | Output. Not versioned; delete it at any time. |

Other languages go in `es/`, `fr/` and `pt/`, with the same file names, their own `metadata.yaml` and their own `img/` (`<name>_<lang>.png`). Translate only after the English text has been approved.

Working notes (reviews, open questions, bench lists) are **not** in this repository, which is public. They are kept privately by the manual's owner.

## Requirements

- Python 3 with `python-docx`, `PyYAML`, `Pillow` and `segno`.
- [pandoc](https://pandoc.org) (`winget install JohnMacFarlane.Pandoc`).
- LibreOffice, for the PDF.
- The covers use the Segoe UI fonts from `C:\Windows\Fonts`.

## Export

From `docs/manual/`:

```
python tools/export.py              # English, Word + PDF
python tools/export.py --lang es
python tools/export.py --no-pdf
```

Output in `build/`: `IncuNest_IFU_V19_<lang>.docx/.pdf`. The quick guide is not exported as a separate document: to keep it next to the incubator, print its 2 pages from the manual. Check that the quick guide still fits in 2 pages after any change to `00-quick-guide.md`.

## Screenshots

`capture.py` downloads the current screen from the touchscreen (`GET /debug/screenshot`) and saves it with the name the chapters use.

1. Flash the touchscreen with the screenshot build of the firmware: `pio run -e hmi_screenshots` in `Firmware/Display_HMI` (never in production units). It adds the simulated touches used by the automatic mode.
2. Connect a complete incubator: lamp, probes and humidifier connected, so that no alarm spoils the screenshots. No baby registered.
3. Set the web credentials of the touchscreen in `INCUNEST_WEB_USER` and `INCUNEST_WEB_PASS`, or type them when asked. They are never written to disk.
4. Run, from `docs/manual/tools/`:

```
python capture.py --check                          # check recipes.txt, no screen needed
python capture.py --mac <MAC> --auto               # automatic captures, then the manual ones
python capture.py --mac <MAC> --auto --only menu,settings_info
python capture.py --mac <MAC> --missing            # only images not taken yet
python capture.py --mac <MAC> --auto --lang es     # same captures in Spanish
```

`--debug` keeps a screenshot after every step in `build/recipe_debug/`, to see where a recipe goes wrong. Captures without a recipe are manual: the script says which screen to set up and waits for Enter. The rules for writing recipes are at the top of `recipes.txt`.

## New firmware or hardware version

1. Set the versions on the cover in `metadata.yaml` (`hardware`, `firmware`). Release versions are the last tag on `master`.
2. Flash that version (screenshot build) and repeat all the screenshots. Compare them with the previous ones and update the text where the screen has changed.
3. Check the alarm conditions in 10.7 and the values in chapter 9 against the firmware.
4. Search for `[PENDING` and close what the new version solves.
5. Export, review the PDF and commit.

## Publishing

Every time a version is shared, drafts included, raise `revision` and set `revision_date` in `metadata.yaml`: they identify the document on the cover, in the footer and on the back cover.

Before publishing: no `[PENDING` left, clinical review done, `draft: false`, `revision` and `revision_date` set in `metadata.yaml`, and the photos of the real unit in place of any provisional picture.
