<p align="center">
  <img src="resources/icons/judanotes.png" alt="JuDa Notes Logo" width="128" height="128" />
</p>

<h1 align="center">JuDa Notes</h1>

<p align="center">
  <strong>High-performance native desktop note-taking for graphics tablets, combining offline handwriting-to-font conversion, offline LaTeX math recognition, surgical erasing, and 2D/3D engineering diagrams.</strong>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square&logo=cplusplus&logoColor=white" alt="C++20" />
  <img src="https://img.shields.io/badge/Qt-6-41CD52?style=flat-square&logo=qt&logoColor=white" alt="Qt6" />
  <img src="https://img.shields.io/badge/ONNX%20Runtime-Offline%20AI-005CED?style=flat-square&logo=onnx&logoColor=white" alt="ONNX Runtime" />
  <img src="https://img.shields.io/badge/Platform-Linux%20(Wayland%20%2F%20X11)-FCC624?style=flat-square&logo=linux&logoColor=black" alt="Linux Wayland/X11" />
  <img src="https://img.shields.io/badge/License-MIT-blue?style=flat-square" alt="MIT License" />
</p>

---

<p align="center">
  <img src="docs/screenshot.png" alt="JuDa Notes Interface Showcase" width="95%" />
</p>

<p align="center">
  <em>JuDa Notes rendering natural handwriting typography (<b>Coming Soon</b>), contour word highlighting, 2D LaTeX math AST formulas with editable <code>\slot</code> placeholders, an embedded isometric patch, and a 2D Cartesian plot on a US Letter sheet.</em>
</p>

---

## Overview

**JuDa Notes** is a lightweight, hardware-friendly **C++20 + Qt6** desktop application built for university STEM coursework and technical note-taking with pen tablets (such as the Huion Inspiroy H640P) on Linux (**Wayland** & **X11**).

Unlike heavy Electron apps or cloud-locked tablet software, JuDa Notes runs **100% offline** using local ONNX neural models and a custom vector/cache engine so writing, selecting, zooming, and erasing remain fluid even on dense pages packed with ink, formulas, images, and imported PDFs.

---

## Key Features

### Intelligent Triple Pen System
- **Writing Pen (`1`):** Converts freehand notes offline into crisp, human-like fonts (full Spanish & Latin diacritic support: `á é í ó ú ü ñ ¿ ¡`). Automatically matches the visual scale of your handwriting using `tightBoundingRect` calibration, keeps paragraph font sizes consistent across consecutive lines with `±30%` hysteresis and stepped size tiers (`7.0`–`33.0 pt`), stitches incomplete words when you write tightly adjacent corrections, and isolates middle lines cleanly.
- **Free Pen (`2`):** Smooth, pressure-sensitive calligraphic ink with quadratic Bézier curve batching and configurable real-time smoothing — untouched by OCR for sketches and freehand graphs.
- **Math Pen (`9`):** Asynchronous offline formula recognition powered by **Pix2Text-MFR-1.5** (ONNX Runtime) paired with a custom 2D Math AST renderer (`MathLayout`). Supports integrals with bounds (`\int`, `\iint`, `\oint`), fractions, nth roots, summations/products, limits, matrices (`pmatrix`, `bmatrix`, `cases`), accents (`\vec`, `\hat`, `\bar`), subscripts/superscripts, Greek letters, and set notation — rendered directly in your chosen handwriting font with automatic `DejaVu Sans` glyph fallback for specialized Unicode symbols.

### Surgical Eraser & In-Place Slot Editing
- **Per-Character Text Eraser (`5`):** Erases individual letters inside converted words without wiping the whole line; re-writing next to the gap reconnects words naturally.
- **Per-Part Math Eraser & `\slot` Placeholders:** Erasing a single digit, limit, exponent, numerator, or denominator inside a formula replaces just that symbol with an editable `\slot` (`⬚`) placeholder (hidden automatically in PDF exports).
  - **Write directly over `\slot`** with **Math Pen (`9`)** or **Writing Pen (`1`)**, or **double-click** it to fill just that part in place.
  - **Drag protection:** Moving across a newly created `\slot` during the same eraser stroke preserves it; tapping it again cleanly removes the placeholder and any empty `_{}` / `^{}` script wrapper.
- **Segmented Stroke Eraser:** Splits hand-drawn strokes cleanly at the exact circle intersection points (`Diminuto 1.5 pt`, `Fino 4 pt`, `Medio 10 pt`, `Grande 18 pt`, `Extra 28 pt`, or `[` / `]`), backed by a visible dashed radius ring and single-glyph targeting in fine/tiny modes.

### Highlighters, Geometry & Mixed-Grid Paper
- **Dual Highlighters:**
  - **Word Highlighter (`3`):** Wraps recognized words and titles in an organic **per-glyph contour glow** matching each character's outline rather than rigid rectangular blocks.
  - **Free Highlighter (`4`):** Translucent freehand marker rendered beneath ink and converted text.
- **US Letter Paper + Mixed Patches:** Blank US Letter pages by default (with per-page switching to **Grid**, **Ruled**, or **Isometric**), plus draggable **Isometric Patches** and **Grid Patches** you can drop onto any corner of a blank sheet.
- **1-Click Shapes & Coordinate Planes:** Straight lines (`Shift` 15° snap), single/double arrows, rectangles, ellipses/circles, **full 4-quadrant 2D Cartesian planes (`±X, ±Y`)**, and **3D coordinate axes (`X, Y, Z`)**.

### Notebooks, Images, PDF & Performance
- **Portable `.jdnote` Format:** Open, structured JSON notebook container storing ink strokes, converted text, LaTeX math items, word contour highlights, embedded images, PDF page backgrounds, grid patches, bookmarks, and `#tags`.
- **Image & Selective PDF Workflows:** Insert images from disk or clipboard (`Ctrl+V`), resize/drag them seamlessly; import specific pages or ranges (e.g. `1, 3-5`) from any PDF via Poppler Qt6; export the entire notebook cleanly to **PDF**.
- **Organizer Dock (`F9`):** Subject folders, live numbered page thumbnails, bookmarked page titles, `#tags`, and instant full-text search across notes and formulas.
- **Zero-Lag Canvas Engine:** Offscreen HiDPI `QPixmap` page cache with **in-place clipped dirty-rect patching** during eraser drags, cached drag-overlay `QPixmap` blitting for zero-latency lasso moves, bounded AST/contour caches, and Fit-to-Page / Fit-to-Width zoom (`40%`–`400%`).

---

## Built-in Fonts & Offline AI Engines

| Component | Details | License |
| --- | --- | --- |
| **Coming Soon (Default)** | Upright monoline print matching natural student handwriting (customized with closed triangular `4` glyph) | Apache-2.0 |
| **Handwriting Alternates** | *Caveat*, *Kalam Light*, *Annie Use Your Telescope*, *Shadows Into Light Two* | SIL OFL 1.1 |
| **Latin HTR Model** | `latin_ppocrv5_rec.onnx` (PaddlePaddle PP-OCRv5 Mobile Latin) | Apache-2.0 |
| **Math OCR Model** | `Pix2Text-MFR-1.5` (`encoder_model.onnx` + `decoder_model.onnx`) | MIT |

---

## Keyboard Shortcuts

| Shortcut | Action |
| --- | --- |
| `1` | Writing Pen (auto-converts handwriting to selected font) |
| `2` | Free Pen (pressure-sensitive calligraphic ink) |
| `9` | Math Pen (auto-converts equations, integrals, limits, fractions) |
| `3` | Word / Title Contour Highlighter |
| `4` | Free Highlighter |
| `5` | Surgical Eraser (`[` / `]` to adjust radius) |
| `6` | Lasso Selection (select, drag, resize, recolor, `Del` to remove) |
| `7` | Pan / Move Page |
| `8` | Keyboard Text Tool |
| `Ctrl+B` | Convert selected strokes / page to text |
| `Ctrl+M` | Convert selected strokes / page to math formula |
| `Ctrl+L` | Smooth & level handwritten strokes without OCR |
| `Ctrl+O` / `Ctrl+S` | Open / Save `.jdnote` notebook |
| `Ctrl+C` / `Ctrl+V` | Copy / Paste selection or clipboard image |
| `Ctrl+Z` / `Ctrl+Y` | Undo / Redo (`QUndoStack` snapshots) |
| `Ctrl + Scroll` | Smooth zoom (`40%` – `400%`) |
| `F9` | Toggle Organizer sidebar |

---

## System Requirements & Installation

### 1. Install Dependencies

**Arch Linux / Manjaro**
```bash
sudo pacman -S cmake ninja gcc qt6-base qt6-svg poppler-qt6 onnxruntime-cpu
```

**Ubuntu / Debian (24.04+)**
```bash
sudo apt install cmake ninja-build g++ pkg-config qt6-base-dev qt6-svg-dev libpoppler-qt6-dev libonnxruntime-dev
```

**Fedora**
```bash
sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel qt6-qtsvg-devel poppler-qt6-devel onnxruntime-devel
```

### 2. Build, Run Tests & Install

```bash
git clone git@github.com:juda-dev/judaNotes.git
cd judaNotes

cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"

# Run the automated unit & integration suite (offscreen Qt6)
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure -V

# System-wide install (binary, desktop entry, icons, MIME type, fonts, ONNX models)
sudo cmake --install build --prefix /usr/local
sudo update-desktop-database /usr/local/share/applications
sudo update-mime-database /usr/local/share/mime
sudo gtk-update-icon-cache -f -t /usr/local/share/icons/hicolor
```

Launch `judanotes` from your application launcher or run:
```bash
judanotes [optional_notebook.jdnote]
```

---

## Project Structure

```text
judaNotes/
├── CMakeLists.txt
├── docs/
│   └── screenshot.png              # Application showcase screenshot
├── resources/
│   ├── fonts/                      # Coming Soon (default), Caveat, Kalam, Annie, Shadows
│   ├── icons/                      # SVG + multi-resolution PNG app icons (48–512 px)
│   ├── models/                     # Offline PaddleOCR Latin & Pix2Text-MFR-1.5 ONNX models
│   ├── judanotes.desktop           # XDG desktop entry
│   └── judanotes-mime.xml          # .jdnote MIME registration
├── src/
│   ├── main.cpp                    # App entry point, bundled font & icon loader
│   ├── io/NotebookIO.{h,cpp}       # .jdnote JSON serialization, Poppler PDF import/export
│   ├── ml/HandwritingRecognizer.*  # Line grouping, OCR rasterization, ONNX CTC decoding
│   ├── ml/MathRecognizer.*         # 2D equation clustering, MFR ONNX inference, cleanup
│   ├── model/NoteTypes.h           # Core Stroke, TextItem, MathItem, WordHighlight types
│   ├── model/Beautifier.*          # Stroke smoothing, contour highlights, 2D/3D planes
│   ├── model/MathLayout.*          # LaTeX parser, 2D AST layout, hit targets, \slot editing
│   └── ui/
│       ├── CanvasWidget.{h,cpp}    # HiDPI page cache, clipped patching, fast lasso/eraser
│       └── MainWindow.{h,cpp}      # Compact toolbars, organizer dock, zoom bar, shortcuts
└── tests/
    └── test_judanotes.cpp          # 12 automated unit, ONNX OCR, AST & benchmark tests
```

---

## Credits & Third-Party Licenses

- **JuDa Notes Source Code:** [MIT License](LICENSE) — Copyright © 2026 Juan David Arboleda Vallecilla.
- **Latin Handwriting Model (`latin_ppocrv5_rec.onnx`):** [PaddlePaddle / latin_PP-OCRv5_mobile_rec_onnx](https://huggingface.co/PaddlePaddle/latin_PP-OCRv5_mobile_rec_onnx) (**Apache-2.0**).
- **Math Formula Recognition (`models/math/`):** [breezedeus / pix2text-mfr-1.5](https://huggingface.co/breezedeus/pix2text-mfr-1.5) (**MIT License**).
- **Fonts:** *Coming Soon* (**Apache-2.0**, with closed `4` glyph modification for JuDa Notes); *Caveat*, *Kalam Light*, *Annie Use Your Telescope*, and *Shadows Into Light Two* via Google Fonts (**SIL Open Font License 1.1**).
