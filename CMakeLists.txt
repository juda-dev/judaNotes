cmake_minimum_required(VERSION 3.22)
project(JuDaNotes VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets PrintSupport Svg)
find_package(PkgConfig REQUIRED)
pkg_check_modules(POPPLER_QT6 REQUIRED IMPORTED_TARGET poppler-qt6)
pkg_check_modules(LIBZIP REQUIRED IMPORTED_TARGET libzip)
pkg_check_modules(ZLIB REQUIRED IMPORTED_TARGET zlib)
pkg_check_modules(HUNSPELL REQUIRED IMPORTED_TARGET hunspell)

find_path(ONNXRUNTIME_INCLUDE_DIR
    NAMES onnxruntime_cxx_api.h
    HINTS /usr/include/onnxruntime /usr/local/include/onnxruntime
)
find_library(ONNXRUNTIME_LIBRARY
    NAMES onnxruntime
    HINTS /usr/lib /usr/local/lib
)
if(NOT ONNXRUNTIME_INCLUDE_DIR OR NOT ONNXRUNTIME_LIBRARY)
    message(FATAL_ERROR "ONNX Runtime C++ headers/library not found. Install onnxruntime-cpu / libonnxruntime-dev.")
endif()

add_library(judanotes_core STATIC
    src/model/NoteTypes.h
    src/model/Beautifier.h
    src/model/Beautifier.cpp
    src/model/MathLayout.h
    src/model/MathLayout.cpp
    src/model/PlaneRenderer.h
    src/model/PlaneRenderer.cpp
    src/model/TableRenderer.h
    src/model/TableRenderer.cpp
    src/ml/HandwritingRecognizer.h
    src/ml/HandwritingRecognizer.cpp
    src/ml/SpellCorrector.h
    src/ml/SpellCorrector.cpp
    src/ml/MathRecognizer.h
    src/ml/MathRecognizer.cpp
    src/io/NotebookIO.h
    src/io/NotebookIO.cpp
    src/ui/CanvasWidget.h
    src/ui/CanvasWidget.cpp
    src/ui/ColorPaletteDialog.h
    src/ui/ColorPaletteDialog.cpp
    src/ui/MathTemplateDialog.h
    src/ui/MathTemplateDialog.cpp
    src/ui/FreeformFormulaDialog.h
    src/ui/FreeformFormulaDialog.cpp
    src/ui/MathEditorWidgets.h
    src/ui/MathEditorWidgets.cpp
    src/ui/MathBlockNav.h
    src/ui/MathBlockNav.cpp
    src/ui/BuilderModeBar.h
    src/ui/BuilderModeBar.cpp
    src/ui/TableBuilderBar.h
    src/ui/TableBuilderBar.cpp
    src/ui/PlaneEditorDialog.h
    src/ui/PlaneEditorDialog.cpp
    src/ui/TextBuilderDialog.h
    src/ui/TextBuilderDialog.cpp
    src/ui/SheetReferenceWidget.h
    src/ui/SheetReferenceWidget.cpp
    src/ui/FloatingPinWidget.h
    src/ui/FloatingPinWidget.cpp
    src/ui/MainWindow.h
    src/ui/MainWindow.cpp
)
target_include_directories(judanotes_core PUBLIC src ${ONNXRUNTIME_INCLUDE_DIR})
target_link_libraries(judanotes_core PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::PrintSupport
    Qt6::Svg
    PkgConfig::POPPLER_QT6
    PkgConfig::LIBZIP
    PkgConfig::ZLIB
    PkgConfig::HUNSPELL
    ${ONNXRUNTIME_LIBRARY}
)
target_compile_definitions(judanotes_core PUBLIC
    JUDANOTES_INSTALL_DATADIR="${CMAKE_INSTALL_PREFIX}/share/judanotes"
    JUDANOTES_SOURCE_RESDIR="${CMAKE_CURRENT_SOURCE_DIR}/resources"
)
target_compile_options(judanotes_core PRIVATE -O3 -Wall -Wextra)

add_executable(judanotes
    src/main.cpp
)
target_link_libraries(judanotes PRIVATE judanotes_core)
target_compile_options(judanotes PRIVATE -O3 -Wall -Wextra)

enable_testing()
add_executable(test_judanotes tests/test_judanotes.cpp)
target_link_libraries(test_judanotes PRIVATE judanotes_core)
add_test(NAME JuDaNotesTests COMMAND test_judanotes)

install(TARGETS judanotes RUNTIME DESTINATION bin)
install(FILES resources/judanotes.desktop DESTINATION share/applications)
install(FILES resources/judanotes-mime.xml DESTINATION share/mime/packages)
install(FILES resources/icons/judanotes.svg DESTINATION share/icons/hicolor/scalable/apps)
install(FILES resources/icons/constructor-hand.png resources/icons/move-hand.png resources/icons/judanotes-banner.svg DESTINATION share/judanotes/icons)
install(DIRECTORY resources/icons/toolbar DESTINATION share/judanotes/icons)
install(FILES resources/icons/judanotes.png DESTINATION share/icons/hicolor/512x512/apps)
install(FILES resources/icons/256x256/judanotes.png DESTINATION share/icons/hicolor/256x256/apps)
install(FILES resources/icons/128x128/judanotes.png DESTINATION share/icons/hicolor/128x128/apps)
install(FILES resources/icons/64x64/judanotes.png DESTINATION share/icons/hicolor/64x64/apps)
install(FILES resources/icons/48x48/judanotes.png DESTINATION share/icons/hicolor/48x48/apps)
install(DIRECTORY resources/models DESTINATION share/judanotes)
install(DIRECTORY resources/fonts DESTINATION share/judanotes)
