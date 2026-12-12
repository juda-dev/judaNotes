# JuDa Notes

Aplicación nativa de escritorio en **C++20 + Qt6** para tomar apuntes universitarios y técnicos con tableta gráfica (Wayland / X11), diseñada para ofrecer máximo rendimiento, conversión offline de escritura a texto en español, dibujo geométrico, planos 2D/3D, inserción de imágenes y páginas de PDF, y cuadernos editables en formato `.jdnote`.

## Características principales

- **Triple pluma inteligente:**
  - **Pluma Escritura (`1`):** convierte automáticamente lo que escribes a mano en fuente legible y delgada (con soporte completo para español: tildes, `ñ`, `¿?`), conservando el tamaño en que escribiste y alineando las líneas en horizontal.
  - **Pluma Libre (`2`):** trazo caligráfico con sensibilidad a la presión y suavizado en tiempo real (ideal para bocetos y trazos libres sin conversión a texto).
  - **Pluma Mates (`9`):** reconocimiento matemático offline (`Pix2Text-MFR-1.5` en ONNX Runtime) para integrales con límites, fracciones, raíces, sumatorias, matrices, exponentes, subíndices y símbolos griegos/cálculo, renderizado en la fuente que tengas seleccionada.
- **Fuentes humanas delgadas integradas (SIL OFL):** *Caveat*, *Kalam Light*, *Annie Use Your Telescope* y *Shadows Into Light Two* (además de *DejaVu Sans*).
- **Doble resaltador:**
  - **Resaltar Palabra (`3`):** clic o deslizamiento sobre palabras o títulos para resaltarlos al instante con una barra recta.
  - **Resaltar Libre (`4`):** resaltador a mano alzada debajo de la tinta y el texto.
- **Paleta de colores completa:** 10 colores rápidos + selector personalizado para dibujar, escribir o recolorear elementos seleccionados.
- **Hojas tamaño Carta en blanco (por defecto):** con opción de cambiar cada página a Cuadriculada, Rayada o Isométrica, además de colocar **Pedacitos Isométricos** o **Pedacitos Cuadriculados** en cualquier zona de una hoja blanca.
- **Figuras y planos en 1 clic:** Línea, Flecha, Flecha doble, Rectángulo, Elipse, **Plano 2D completo (`±X, ±Y`)** y **Plano 3D (`X, Y, Z`)**.
- **Imágenes y PDF:** inserta imágenes desde archivo o portapapeles (`Ctrl+V`), muévelas y escálalas sobre la hoja; importa **páginas específicas** (o rangos como `1, 3-5`) de cualquier PDF dentro de tu cuaderno; y exporta el cuaderno completo a PDF.
- **Formato editable `.jdnote`:** archivo propio portátil que guarda trazos, textos, fuentes, imágenes incrustadas, fondos PDF, marcadores y etiquetas para seguir editando tu cuaderno en cualquier momento o en otro equipo.
- **Organizador por materias:** carpetas por materia, miniaturas numeradas de todas las páginas, marcadores (`★`), `#etiquetas` y búsqueda global.

## Requisitos del sistema

### Manjaro / Arch Linux
```bash
sudo pacman -S cmake ninja gcc qt6-base qt6-svg poppler-qt6 onnxruntime-cpu
```

### Ubuntu / Debian (24.04+)
```bash
sudo apt install cmake ninja-build g++ pkg-config qt6-base-dev qt6-svg-dev libpoppler-qt6-dev libonnxruntime-dev
```

### Fedora
```bash
sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel qt6-qtsvg-devel poppler-qt6-devel onnxruntime-devel
```

## Compilación, pruebas e instalación

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure -V
sudo cmake --install build --prefix /usr/local
sudo update-desktop-database /usr/local/share/applications
sudo update-mime-database /usr/local/share/mime
sudo gtk-update-icon-cache -f -t /usr/local/share/icons/hicolor
```

Luego puedes ejecutar `judanotes` desde la terminal o abrir **JuDa Notes** desde el menú de aplicaciones.

## Atajos de teclado

| Atajo | Acción |
| --- | --- |
| `1` | Pluma Escritura (pasa a fuente) |
| `2` | Pluma Libre (dibujo libre) |
| `9` | Pluma Mates (ecuaciones, integrales, límites, raíces) |
| `Ctrl+M` | Convertir trazos seleccionados/página a ecuación matemática |
| `3` | Resaltar Palabra / Título |
| `4` | Resaltar Libre |
| `5` | Borrador |
| `6` | Lazo / Seleccionar |
| `7` | Mover hoja |
| `8` | Texto por teclado |
| `Ctrl+O` / `Ctrl+S` | Abrir / Guardar `.jdnote` |
| `Ctrl+V` | Pegar selección o imagen del portapapeles |
| `Ctrl+Z` / `Ctrl+Y` | Deshacer / Rehacer |
| `Ctrl+B` | Convertir trazos seleccionados/página a texto |
| `Ctrl+L` | Suavizar y alinear trazos sin convertir a texto |
| `Ctrl + Rueda` | Zoom (`40%` – `400%`) |
| `F9` | Mostrar u ocultar panel organizador |

## Créditos y licencias de terceros

- **Código fuente de JuDa Notes:** MIT License.
- **Modelo HTR en español (`latin_ppocrv5_rec.onnx`):** [PaddlePaddle/latin_PP-OCRv5_mobile_rec_onnx](https://huggingface.co/PaddlePaddle/latin_PP-OCRv5_mobile_rec_onnx) (Apache-2.0).
- **Modelo de reconocimiento matemático (`models/math/`):** [breezedeus/pix2text-mfr-1.5](https://huggingface.co/breezedeus/pix2text-mfr-1.5) (MIT License).
- **Fuentes manuscritas:** Google Fonts (*Caveat*, *Kalam Light*, *Annie Use Your Telescope*, *Shadows Into Light Two*) bajo **SIL Open Font License (OFL)**.
