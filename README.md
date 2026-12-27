<p align="center">
  <img src="resources/icons/judanotes.png" alt="JuDa Notes Logo" width="128" height="128" />
</p>

<h1 align="center">JuDa Notes</h1>

<p align="center">
  <strong>High-performance native desktop note-taking for graphics tablets — featuring a unified in-window Constructor (Text, Formula, Table &amp; 2D/3D Plane modes), floating reference pins, offline handwriting &amp; math AI, live Hunspell spellchecking, multi-notebook tabs, and a compact ZIP+WebP <code>.jdnote</code> format.</strong>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square&logo=cplusplus&logoColor=white" alt="C++20" />
  <img src="https://img.shields.io/badge/Qt-6-41CD52?style=flat-square&logo=qt&logoColor=white" alt="Qt6" />
  <img src="https://img.shields.io/badge/ONNX%20Runtime-Offline%20AI-005CED?style=flat-square&logo=onnx&logoColor=white" alt="ONNX Runtime" />
  <img src="https://img.shields.io/badge/Hunspell-ES__CO%20%2F%20EN__US-7B61FF?style=flat-square" alt="Hunspell ES/EN" />
  <img src="https://img.shields.io/badge/Platform-Linux%20(Wayland%20%2F%20X11)-FCC624?style=flat-square&logo=linux&logoColor=black" alt="Linux Wayland/X11" />
  <img src="https://img.shields.io/badge/License-MIT-blue?style=flat-square" alt="MIT License" />
</p>

---

<p align="center">
  <img src="docs/screenshot.png" alt="JuDa Notes Main Workspace Showcase" width="96%" />
</p>

<p align="center">
  <em>Unified in-window <b>Constructor</b> in <b>Formula Mode</b> (<b>Modo: Texto · Fórmula · Tabla · Plano</b>) with custom <b>Constructor</b> and <b>Mover</b> hand/watch icons, the horizontal <b>JuDa Notes · JuanA</b> signature banner, pinned compact <b>Plantillas y Vectores</b> drawer, a floating 3× HiDPI reference pin (<b>Electromag · P.1</b>) carried over from another notebook tab, contour word highlighting, custom <b>Coming Soon</b> glyphs (<code>4</code>, <code>7</code>, <code>Z</code>, <code>q</code>, <code>I</code>, <code>J</code>, <code>ñ</code>, <code>Φ</code>), 1 cm left binding margin, midpoint ruler, and multi-notebook tabs.</em>
</p>

---

## Interface Gallery

<table>
  <tr>
    <td width="50%" align="center">
      <img src="docs/screenshot-table-builder.png" alt="Table Builder Mode with mixed Text and Math cells" width="100%" /><br/>
      <em><b>Table Builder Mode (<code>▦ Tabla</code>)</b> — Mixed rich text and auto-scaled LaTeX math cells (<code>F3·C2</code>), dynamic row/column controls, zebra stripes &amp; header tint, draggable canvas pill, default-open <b>✎ Lápiz</b> ink pad, and shared <b>Plantillas y Vectores</b> drawer.</em>
    </td>
    <td width="50%" align="center">
      <img src="docs/screenshot-text-builder.png" alt="Text Builder with Live Spellcheck" width="100%" /><br/>
      <em><b>Text Builder Mode (<code>✍ Texto</code>)</b> — Live red wavy Hunspell underlines (<code>admini-tea</code>, <code>establee</code>), 1-click <b>✓ Corregir</b> with atomic undo, <b>aa auto</b> mid-sentence case normalization, and full-width handwriting ink pad.</em>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <img src="docs/screenshot-plane-builder.png" alt="Unified 2D/3D Plane Builder" width="100%" /><br/>
      <em><b>Unified 2D/3D Plane Builder (<code>❖ Plano</code>)</b> — Live-scaled Cartesian plots with custom ticks, units, labeled coordinate points, vector arrows, <b>✓ Fijar</b> staging, and the compact <b>Ejes, Líneas y Puntos</b> side inspector.</em>
    </td>
    <td width="50%" align="center">
      <img src="docs/screenshot-symbols.png" alt="Searchable Math Symbols Drawer with classic serifed Phi" width="100%" /><br/>
      <em><b>Searchable Symbols Drawer (<code>θ Símb.</code>)</b> — Compact 2-column grid with instant filtering and the custom classic serifed electric-flux symbol <b><code>Φ</code> (<code>U+03A6</code>)</b> rendered natively from <b>Coming Soon</b>.</em>
    </td>
  </tr>
</table>

---

## Overview

**JuDa Notes** is a lightweight, responsive **C++20 + Qt6** desktop note-taking studio tailored for university STEM courses and daily use with pen tablets (such as the **Huion Inspiroy H640P**) on Linux (**Wayland** & **X11**).

Everything runs **100% offline** using local ONNX Runtime models, Hunspell dictionaries (`es_CO` / `en_US`), and a custom HiDPI caching canvas — keeping drawing, dragging, zooming, erasing, and tab switching fluid even on image-heavy notebooks.

---

## Key Features

### Unified In-Window Constructor (`Constructor ▾`)
Instead of juggling separate toolbar buttons or modal pop-ups, a single **`Constructor ▾`** button (styled with a custom hand-with-stylus icon) opens a docked workspace directly beneath the full US Letter sheet, paired with a compact **`Modo: [✍ Texto] [∑ Fórmula] [▦ Tabla] [❖ Plano]`** switcher strip:
- **Zero-Loss Mode Switching & Atomic Commit:** switch freely between Text, Formula, Table, and Plane at any time — existing work auto-stages cleanly on the sheet as draggable **live overlays** (`Aquí` placeholder scaled to your selected font preset). Click any staged block on the canvas to jump right back into its matching editor, swap its kind without losing other blocks, and commit the entire session as **one atomic `Ctrl+Z` action**. Active builder sessions persist independently across notebook tab switches.
- **Streamlined `Constructor ▾` Dropdown:** **`✎ Editar selección (texto, fórmula, tabla o plano)…`** (smartly opens the matching builder for the selected item), **`▦ Pedazo Isométrico`**, **`⊞ Pedazo Cuadriculado`**, and **`Imán a cuadrícula (18 pt)`**.
- **Formula Mode (`∑ Fórmula`):**
  - Full-width collapsible handwriting ink pad (`✎ Lápiz`) with improved parenthesis/digit geometry (preventing `3` and `9` from being misread as `)`).
  - Live LaTeX AST preview with atomic drag-selection highlight, `\left`/`\right` delimiter targets, color-preserving inner-sign selection, automatic parenthesizing when raising multi-term selections to an exponent, smart empty-wrapper erase, and per-term color selection.
  - **Bidirectional Slot Navigation (`⏮ Ant.` / `Sig. ⏭`):** exits sub-blocks (subscripts, exponents, roots, fractions) back to the central baseline before advancing matrix cells, and stays at the end of the formula instead of wrapping back to index 0; `\frac` preview insertion keeps the caret safely aligned.
  - **Sticky Compact Templates Drawer (`⊞ Plant.`) & Symbols Drawer (`θ Símb.`):** **`Básico / Vectores`** (including strict `<` / `>` operators) and **`Cálculo / Matrices`** tabs stay permanently pinned above tight `20 px` button rows with independent scroll areas; the searchable 2-column symbols drawer features full-name tooltips and the native classic serifed **`Φ`** (`Flujo eléctr.`) icon.
- **Table Mode (`▦ Tabla`):**
  - Build structured study tables directly on the sheet with **mixed rich Text and LaTeX Math cells** (toggle **`✍ Texto`** / **`∑ Fórmula`** per cell; math auto-scales cleanly inside narrow cells).
  - **Adaptive Layout:** dynamic **`Filas`** / **`Cols`** `−/+` controls, water-fill proportional column shrinking and downward text wrapping within the printable width (respecting the 1 cm left margin), optional **`Encab.`** header row, **`Bordes`**, **`Franjas`** zebra striping, and **`Opciones ▾`** (insert/remove row or column at active cell, left/center/right alignment, header tint color, and table width presets).
  - **Fast Editing & Navigation:** click any table cell directly on the sheet or move with **`← ↑ ↓ →`** / `Tab` / `Shift+Tab`, reposition via the **`⠿ Tabla · arrastra`** pill, toggle **`✎ Lápiz`** (open by default in Table Mode), and share the docked **`⊞ Plant.`** / **`θ Símb.`** drawers. Fully saved in `.jdnote`, exported to PDF, and indexed by **`Buscar`** (`Ctrl+F`).
- **Text Mode (`✍ Texto`):**
  - Wide WYSIWYG rich-color editor (select words to recolor inline) paired with a full-width handwriting ink pad and preset font sizes (`Mini 10 pt` to `Grande 30 pt`).
  - **Live Hunspell Spellchecker (`es_CO` / `en_US`):** real-time red wavy underlines (editor-only, never exported), right-click suggestions menu, and 1-click **`✓ Corregir`** (minimal prefix/suffix diff preserves inline colors and supports atomic `Ctrl+Z`).
  - **Smart OCR Cleanup:** rejoins multi-split words (`con fi gu ra cion` → `configuración`), repairs stray OCR hyphens (`admini-tea` → `administra`), overrides archaic `es_CO` verb collisions (`establee` → `establece`), normalizes punctuation spacing (`Sesión:Estable,admini` → `Sesión: Estable, admini`), and splices single missing letters directly inside words without adding spaces (`Estable|e` + `C` → `Establece`).
  - **`aa auto` Mid-Sentence Case Guard:** automatically lowercases spurious OCR initial capitals mid-sentence while keeping sentence starts, proper nouns (`Andrés`, `Sofía`, `Colombia`, `Bogotá`, `Monday`, `Paris`), unknown surnames (`Gauss`, `Fourier`, `Euler`), acronyms (`TCP`, `LVK`), ALL-CAPS words, SI units (`Hz`, `Pa`), and all manual keyboard typing untouched.
- **Unified 2D / 3D Plane Mode (`❖ Plano`):**
  - Single docked bar switching seamlessly between **2D** and **3D** modes with a compact **`Ejes, Líneas y Puntos`** side inspector and **`✓ Fijar`** staging.
  - Custom axis ranges, step or comma-separated tick lists, per-tick custom labels, units, tight origin `0` placement, optional quadrants (`±X, ±Y, ±Z`), auto-scaled labeled points & origin vectors, and clean ghost-free editing.

### Floating Reference Pins (`📌 Fijar`)
Keep formulas, derivations, or diagrams floating above your workspace without jumping back and forth:
- Press **`📌 Fijar`** (or **`Ctrl+Shift+P`**) and drag a rectangle over any part of any page — even near the top ruler — with mouse or Huion stylus.
- Captures a **3× HiDPI** snapshot (no selection boxes, rulers, or margin tint) and immediately restores your previous tool.
- **Multiple Simultaneous Pins:** keep as many snippets as you want from different pages or notebooks; the toolbar updates live (`📌 Fijar (N)`) and its dropdown lets you **bring any pin to front**, **close an individual pin**, **hide/show all**, or **close all at once**.
- **Full Card Controls (Mouse & Huion Stylus):** drag anywhere to reposition smoothly on Wayland, zoom via **`−` / `+`**, mouse wheel, or bottom-right resize grip, cycle opacity (**`100%` / `72%` / `46%`**), collapse into a compact pill (**`–` / `□`**), or dismiss (**`✕`**).
- **Always Visible:** stays pinned across page scrolls, notebook tab switches, and Builder Modes.

### Multi-Notebook Tabs, Session Restore & Optimized Storage
- **Multi-Notebook Tabs:** open multiple `.jdnote` notebooks simultaneously in the bottom tab bar with a `+` launcher tab, isolated per-tab `QUndoStack`, zoom, scroll, and fast switching (~10 ms for 30 switches).
- **Smart Session Restore:** reopening JuDa Notes restores all previously open tabs and lands **directly at the end of your written content** — both for the active tab (after Wayland window maximization settles) and for any other restored tab on first visit — while preserving your scroll position on subsequent switches.
- **Autosave & ZIP+WebP `.jdnote` Container:** saves automatically in the background (and on close/unfocus) using a deduplicated **ZIP + WebP** container (~5× smaller than raw PNGs), with full backward compatibility for legacy JSON `.jdnote` files and fast image caching.
- **Organizer Dock (`F9`):** nested subject folders, selectable root folder, inline rename/delete, live page thumbnails, bookmarks, `#tags`, and accent-folded full-text + LaTeX search-and-jump (`Ctrl+F`).

### Writing, Highlighting, Erasing & Page Layout
- **Free Pen (`2`) & Free Highlighter (`4`):** pressure-sensitive Bézier ink with real-time smoothing and under-text highlighter marker.
- **Word Contour Highlighter (`3`) & Highlight Remover:** organic per-glyph outline glow rather than rigid rectangles, with instant recolor replacement and dedicated highlight removal.
- **Surgical Eraser (`5`):** default ultra-fine **`Diminuto (1.5 pt)`** mode for erasing single letters or formula parts (`\slot` placeholders), plus `Fino` / `Medio` / `Grande` / `Extra` (`[` / `]`).
- **Selection (`6`, Default Tool), Drag & Cross-Page Moves:** **Selec.** is active by default on startup and after exiting any builder mode; rectangular & lasso selection covers text, formulas, planes, tables, and underlying highlights, with viewport-aware cross-tab paste and cross-page drag-and-drop.
- **1 cm Left Binding Margin, Rulers & Guides (`Ctrl+R`):** print-safe left binding margin enforced across canvas and builders, Photoshop-style draggable rulers/guides, and printable midpoint snap for centering images and headings.

---

## Built-in Fonts & Offline AI Engines

| Component | Details | License |
| --- | --- | --- |
| **Coming Soon (Default)** | Upright monoline print tailored to natural student handwriting — customized with closed triangular **`4`**, European barred **`7`**, barred **`Z`/`z`**, crossed descender **`q`**, serifed **`I`**, left-bar **`J`**, native **`ñ`/`Ñ`**, and classic serifed capital **`Φ`** (`U+03A6`, electric flux) | Apache-2.0 |
| **Handwriting Alternates** | *Caveat*, *Kalam Light*, *Annie Use Your Telescope*, *Shadows Into Light Two* | SIL OFL 1.1 |
| **Latin HTR Model** | `latin_ppocrv5_rec.onnx` (PaddlePaddle PP-OCRv5 Mobile Latin) | Apache-2.0 |
| **Math OCR Model** | `Pix2Text-MFR-1.5` (`encoder_model.onnx` + `decoder_model.onnx`) | MIT |
| **Spellcheck Dictionaries** | System **Hunspell** (`es_CO` Latin American Spanish & `en_US` English, toggled via `ES` / `EN`) | MPL-2.0 / GPL / LGPL |

---

## Huion Inspiroy H640P Express Keys

JuDa Notes includes built-in ergonomics for pen tablets (including tuned **`2.25×`** stylus panning speed and Wayland stylus-safe dropdowns/pickers):

| Express Key | Action |
| --- | --- |
| **Key 1** | Cycle heading presets: `Título (24 pt)` → `Subtítulo (19 pt)` → `Grande (30 pt)` (works inside builders too) |
| **Key 2** | Select `Normal (15 pt)` preset |
| **Key 3** | Cycle compact presets: `Mini (10 pt)` ↔ `Pequeño (12 pt)` |
| **Key 4** | Paste (`Ctrl+V`) at current viewport / cursor |
| **Key 5** | Open guided Note Color Palette dialog (descriptions per color, auto-close on click) |
| **Key 6** | Reset active color to Black ink |

---

## Keyboard Shortcuts

| Shortcut | Action |
| --- | --- |
| `2` | Free Pen (pressure-sensitive calligraphic ink) |
| `3` | Word / Title Contour Highlighter |
| `4` | Free Highlighter |
| `5` | Surgical Eraser (`[` / `]` to adjust radius) |
| `6` | Selection (default on startup & builder exit; Rect / Lasso; `Del` to remove) |
| `7` | Pan / Move Page (**`Mover`**, custom hand/watch icon) |
| `8` | Keyboard Text Tool |
| `Ctrl+Shift+P` | Pin floating reference snippet (`📌 Fijar`) |
| `Ctrl+F` | Search notes, formulas, bookmarks & tags |
| `Ctrl+R` | Toggle Photoshop-style rulers & guides |
| `Ctrl+B` / `Ctrl+M` | Convert selected ink to text / math formula |
| `Ctrl+L` | Smooth & level handwritten strokes without OCR |
| `Ctrl+O` / `Ctrl+S` / `Ctrl+Shift+S` | Open / Save / Save all `.jdnote` notebooks |
| `Ctrl+C` / `Ctrl+V` | Copy / Paste selection or clipboard image |
| `Ctrl+Z` / `Ctrl+Y` | Undo / Redo (isolated per notebook tab) |
| `Ctrl + Scroll` | Smooth zoom (`40%` – `400%`) |
| `F9` | Toggle Organizer sidebar |
| `Esc` | Cancel active capture or close Builder Mode |

---

## System Requirements & Installation

### 1. Install Dependencies

**Arch Linux / Manjaro**
```bash
sudo pacman -S cmake ninja gcc pkgconf qt6-base qt6-svg poppler-qt6 onnxruntime-cpu libzip zlib hunspell hunspell-es_co hunspell-en_us
```

**Ubuntu / Debian (24.04+)**
```bash
sudo apt install cmake ninja-build g++ pkg-config qt6-base-dev qt6-svg-dev libpoppler-qt6-dev libonnxruntime-dev libzip-dev zlib1g-dev libhunspell-dev hunspell-es hunspell-en-us
```

**Fedora**
```bash
sudo dnf install cmake ninja-build gcc-c++ pkgconf-pkg-config qt6-qtbase-devel qt6-qtsvg-devel poppler-qt6-devel onnxruntime-devel libzip-devel zlib-devel hunspell-devel hunspell-es-CO hunspell-en-US
```

### 2. Build, Run Tests & Install

```bash
git clone git@github.com:juda-dev/judaNotes.git
cd judaNotes

cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"

# Run the automated unit, ONNX OCR, Hunspell, UI & integration suite (offscreen Qt6)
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
│   ├── screenshot.png                 # Hero workspace (Unified Formula Mode + Pin + Banner)
│   ├── screenshot-table-builder.png   # Table Builder Mode (mixed Text & Math cells)
│   ├── screenshot-text-builder.png    # Text Builder Mode + live Hunspell spellcheck
│   ├── screenshot-plane-builder.png   # Unified 2D/3D Plane Builder + Inspector
│   └── screenshot-symbols.png         # Compact Math Symbols drawer (classic Φ)
├── resources/
│   ├── fonts/                         # Customized Coming Soon (default) + 4 alternates
│   ├── icons/                         # App SVG/PNGs (48–512 px), hand tool icons & JuDa Notes banner SVG
│   ├── models/                        # Offline PP-OCRv5 Latin & Pix2Text-MFR-1.5 ONNX models
│   ├── judanotes.desktop              # XDG desktop entry
│   └── judanotes-mime.xml             # .jdnote MIME registration
├── src/
│   ├── main.cpp                       # Entry point, bundled font & icon loader
│   ├── io/NotebookIO.{h,cpp}          # ZIP+WebP .jdnote container, tables, legacy JSON, PDF I/O
│   ├── ml/
│   │   ├── HandwritingRecognizer.*    # Line grouping, OCR rasterization, ONNX CTC decoding
│   │   ├── MathRecognizer.*           # Structural math clustering, arc/digit geometry, ONNX
│   │   └── SpellCorrector.*           # Hunspell ES_CO/EN_US, hyphen repair, casing cleanup
│   ├── model/
│   │   ├── NoteTypes.h                # Core Stroke, TextItem, MathItem, PlaneItem, TableItem, ToolKind
│   │   ├── Beautifier.*               # Smoothing, contour highlights, rich text rendering
│   │   ├── MathLayout.*               # LaTeX parser, 2D AST layout, hit targets, \slot editing
│   │   ├── PlaneRenderer.*            # Uniform-scale 2D/3D axes, custom ticks, units, vectors
│   │   └── TableRenderer.*            # Water-fill col sizing, wrapping, mixed Text/Math cells
│   └── ui/
│       ├── MainWindow.{h,cpp}         # Unified Constructor, mode switcher, tabs, session restore, pins
│       ├── CanvasWidget.{h,cpp}       # HiDPI page cache, dirty-rect patching, PinRegion, overlays
│       ├── BuilderModeBar.{h,cpp}     # Docked Formula/Text/Plane bars & compact side drawers
│       ├── TableBuilderBar.{h,cpp}    # Docked Table Builder bar (mixed Text/Math, default-on ink)
│       ├── FloatingPinWidget.{h,cpp}  # Wayland- & stylus-safe draggable reference pin cards
│       ├── MathBlockNav.{h,cpp}       # Smart LaTeX block/slot navigation & selection helpers
│       ├── MathEditorWidgets.{h,cpp}  # Handwriting ink pad & live formula preview widgets
│       ├── MathTemplateDialog.{h,cpp} # Math catalog & categorized symbol definitions
│       ├── ColorPaletteDialog.{h,cpp} # Curated note-taking color palette with descriptions
│       ├── StylusPopupHelper.h        # Wayland graphics-tablet-safe dropdown/popup helper
│       ├── SheetReferenceWidget.*     # Vertical-pan reference sheet preview
│       ├── FreeformFormulaDialog.*    # Legacy modal formula builder
│       ├── TextBuilderDialog.*        # Legacy modal text builder & item combiner
│       └── PlaneEditorDialog.*        # Legacy modal plane editor
└── tests/
    └── test_judanotes.cpp             # 58 automated unit, ONNX OCR, Hunspell, UI & perf tests
```

---

## Credits & Third-Party Licenses

- **JuDa Notes Source Code:** [MIT License](LICENSE) — Copyright © 2026 Juan David Arboleda Vallecilla.
- **Latin Handwriting Model (`latin_ppocrv5_rec.onnx`):** [PaddlePaddle / latin_PP-OCRv5_mobile_rec_onnx](https://huggingface.co/PaddlePaddle/latin_PP-OCRv5_mobile_rec_onnx) (**Apache-2.0**).
- **Math Formula Recognition (`models/math/`):** [breezedeus / pix2text-mfr-1.5](https://huggingface.co/breezedeus/pix2text-mfr-1.5) (**MIT License**).
- **Fonts:** *Coming Soon* (**Apache-2.0**, customized glyphs `4`, `7`, `Z`/`z`, `q`, `I`, `J`, `ñ`/`Ñ`, and `Φ` for JuDa Notes); *Caveat*, *Kalam Light*, *Annie Use Your Telescope*, and *Shadows Into Light Two* via Google Fonts (**SIL Open Font License 1.1**).
- **Spellchecking:** [Hunspell](https://github.com/hunspell/hunspell) with system `es_CO` and `en_US` dictionaries.
