cmake_minimum_required(VERSION 3.21)
project(EasyPdfEditor VERSION 0.7.9 LANGUAGES C CXX)
include(cmake/AppIcon.cmake)
include(cmake/DelayLoad.cmake)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(EASYPDF_BUILD_GUI "Build the Qt 6 desktop application" ON)
option(EASYPDF_WITH_QPDF "Use qpdf for encryption / optimisation" ON)
option(EASYPDF_BUILD_TESTS "Build unit tests" ON)
option(EASYPDF_WITH_HARFBUZZ "Use HarfBuzz hb-subset to subset embedded fonts" ON)
option(EASYPDF_BUILD_SIGN_PLUGIN "Build the optional digital-signature plugin (plugins/sign)" ON)
set(NCNN_DIR "" CACHE PATH "ncnn install made by plugins/ocr/build-ncnn.sh; builds the OCR plugin when set")

set(PDFIUM_DIR "${CMAKE_SOURCE_DIR}/third_party/pdfium" CACHE PATH
    "PDFium prebuilt SDK (layout of github.com/bblanchon/pdfium-binaries)")

# ---------------------------------------------------------------- PDFium
add_library(pdfium SHARED IMPORTED GLOBAL)
set_target_properties(pdfium PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${PDFIUM_DIR}/include")
if(WIN32)
  set_target_properties(pdfium PROPERTIES
    IMPORTED_LOCATION "${PDFIUM_DIR}/bin/pdfium.dll"
    IMPORTED_IMPLIB "${PDFIUM_DIR}/lib/pdfium.dll.lib")
elseif(APPLE)
  set_target_properties(pdfium PROPERTIES IMPORTED_LOCATION "${PDFIUM_DIR}/lib/libpdfium.dylib")
else()
  set_target_properties(pdfium PROPERTIES IMPORTED_LOCATION "${PDFIUM_DIR}/lib/libpdfium.so")
endif()
if(NOT EXISTS "${PDFIUM_DIR}/include/fpdfview.h")
  message(FATAL_ERROR "PDFium SDK not found in ${PDFIUM_DIR}. Run scripts/fetch-pdfium.sh (or .ps1) first.")
endif()

# ---------------------------------------------------------------- qpdf
if(EASYPDF_WITH_QPDF)
  find_package(qpdf CONFIG QUIET)
  if(NOT qpdf_FOUND)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
      pkg_check_modules(LIBQPDF IMPORTED_TARGET libqpdf)
    endif()
  endif()
  if(qpdf_FOUND)
    set(EASYPDF_QPDF_TARGET qpdf::libqpdf)
  elseif(LIBQPDF_FOUND)
    set(EASYPDF_QPDF_TARGET PkgConfig::LIBQPDF)
  else()
    message(WARNING "qpdf not found: encryption/compression disabled")
    set(EASYPDF_WITH_QPDF OFF)
  endif()
endif()

# ---------------------------------------------------------------- core
# MinGW: one easypdf-core.dll (core + qpdf + HarfBuzz + libjpeg, ~5 MB) shared
# by the GUI and the CLI instead of a copy inside each executable; the GUI
# loads it (and PDFium) only when the first document is opened.
if(MINGW)
  set(_shared_core_default ON)
else()
  set(_shared_core_default OFF)
endif()
option(EASYPDF_SHARED_CORE "Windows/MinGW: build the core as easypdf-core.dll shared by GUI and CLI" ${_shared_core_default})
if(EASYPDF_SHARED_CORE AND MINGW)
  set(_core_kind SHARED)
else()
  set(_core_kind STATIC)
endif()
add_library(easypdf_core ${_core_kind} src/core/document.cpp src/core/image.cpp
  src/core/features.cpp src/core/structure.cpp src/core/plugins.cpp src/core/perflog.cpp src/core/pluginstore.cpp
  src/core/signature.cpp src/core/ocr.cpp
  src/core/convert.cpp src/core/xfa.cpp src/core/shapes.cpp src/core/stampvault.cpp src/core/seallog.cpp src/core/sealauth.cpp)
target_include_directories(easypdf_core PUBLIC src/core PRIVATE third_party/stb)
if(NOT MSVC)
  # Rarely used, never on a hot path: optimise these for size.
  set_source_files_properties(src/core/xfa.cpp src/core/convert.cpp src/core/plugins.cpp src/core/perflog.cpp src/core/pluginstore.cpp src/core/seallog.cpp
    src/core/sealauth.cpp PROPERTIES COMPILE_OPTIONS -Os)
endif()
target_link_libraries(easypdf_core PUBLIC pdfium ${CMAKE_DL_LIBS})
target_compile_definitions(easypdf_core PRIVATE EASYPDF_VERSION="${PROJECT_VERSION}")
easypdf_delayload_pdfium(pdfium easypdf_core)
if(_core_kind STREQUAL "SHARED")
  # Export our own symbols only, not those of the static third-party libraries.
  set_target_properties(easypdf_core PROPERTIES OUTPUT_NAME easypdf-core PREFIX "")
  target_link_options(easypdf_core PRIVATE -Wl,--export-all-symbols -Wl,--exclude-libs,ALL)
endif()
if(EASYPDF_WITH_QPDF)
  target_compile_definitions(easypdf_core PRIVATE EASYPDF_WITH_QPDF=1 POINTERHOLDER_TRANSITION=4)
  target_link_libraries(easypdf_core PRIVATE ${EASYPDF_QPDF_TARGET})
endif()
if(EASYPDF_WITH_HARFBUZZ)
  # pkg-config first (Linux, Homebrew), then a plain header/library search (vcpkg, MSYS2).
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(HBSUBSET IMPORTED_TARGET harfbuzz-subset)
  endif()
  if(HBSUBSET_FOUND)
    target_link_libraries(easypdf_core PRIVATE PkgConfig::HBSUBSET)
  else()
    find_path(HB_INCLUDE_DIR hb-subset.h PATH_SUFFIXES harfbuzz)
    find_library(HB_LIBRARY harfbuzz)
    find_library(HB_SUBSET_LIBRARY harfbuzz-subset)
    if(HB_INCLUDE_DIR AND HB_LIBRARY AND HB_SUBSET_LIBRARY)
      set(HBSUBSET_FOUND TRUE)
      target_include_directories(easypdf_core PRIVATE ${HB_INCLUDE_DIR})
      target_link_libraries(easypdf_core PRIVATE ${HB_SUBSET_LIBRARY} ${HB_LIBRARY})
    endif()
  endif()
  if(HBSUBSET_FOUND)
    target_compile_definitions(easypdf_core PRIVATE EASYPDF_WITH_HARFBUZZ=1)
  else()
    message(WARNING "harfbuzz-subset not found: embedded CJK fonts will not be subset (bigger files)")
  endif()
endif()
if(WIN32)
  # RtlGenRandom for the stamp template keys (advapi32 is loaded anyway; crypt32 for DPAPI is
  # loaded at run time, the first time a template is used).
  target_link_libraries(easypdf_core PRIVATE advapi32)
endif()
if(MSVC)
  target_compile_definitions(easypdf_core PRIVATE _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
  target_compile_options(easypdf_core PRIVATE /utf-8)
endif()

if(APPLE)
  set(CMAKE_INSTALL_RPATH "@executable_path/../Frameworks;@executable_path")
elseif(UNIX)
  set(CMAKE_INSTALL_RPATH "$ORIGIN/../lib")
endif()
set(CMAKE_BUILD_RPATH "${PDFIUM_DIR}/lib")

# Size first (docs/DEV_RULES.md): UI glue and the CLI front end are not hot
# paths, so build them for size; rendering, the page view and the core keep
# the release optimisation level.
if(NOT MSVC)
  set_source_files_properties(src/cli/main.cpp src/app/mainwindow.cpp src/app/docdialogs.cpp src/app/pluginactions.cpp src/app/pluginmanager.cpp src/app/autosave.cpp src/app/autosave.h
    src/app/sidebar.cpp src/app/icons.cpp src/app/theme.cpp src/app/main.cpp src/app/starttrace.cpp
    src/app/instance.cpp src/app/splitview.cpp src/app/ruler.cpp src/app/propertypanel.cpp
    src/app/doctabs.cpp src/app/toolspanel.cpp src/app/toolsactions.cpp
    src/app/signdialogs.cpp src/app/ocrdialogs.cpp src/core/ocr.cpp
    src/core/structure.cpp  # autotag: 300 pages in ~45 ms at -Os and at -O3 alike
    src/core/signature.cpp  # signing / checking is bound by qpdf parsing and hashing
    src/core/shapes.cpp     # annotation appearances: a stamp edit is ~0.5 ms either way
    src/core/stampvault.cpp # templates: the hashing is qpdf's (gnutls / qpdf's own code)
    PROPERTIES COMPILE_OPTIONS "-Os")
endif()

# ---------------------------------------------------------------- CLI
add_executable(easypdf-cli src/cli/main.cpp)
target_link_libraries(easypdf-cli PRIVATE easypdf_core)
easypdf_add_cli_icon(easypdf-cli)
if(WIN32)
  target_link_libraries(easypdf-cli PRIVATE shell32)
endif()

# ---------------------------------------------------------------- plugins
if(EASYPDF_BUILD_SIGN_PLUGIN)
  # Its own build folder: <build>/plugins/sign holds only what ships (like plugins/ocr).
  add_subdirectory(plugins/sign ${CMAKE_BINARY_DIR}/plugins-build/sign)
endif()

# ---------------------------------------------------------------- GUI
if(EASYPDF_BUILD_GUI)
  find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets PrintSupport CorePrivate)  # CorePrivate: QZipReader (headers only)
  qt_standard_project_setup()
  # QR codes of protected seals (Nayuki, MIT): one small C file, built for size.
  set(EASYPDF_QR_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/qrcodegen/qrcodegen.c)
  include_directories(third_party/qrcodegen)
  if(NOT MSVC)
    set_source_files_properties(${EASYPDF_QR_SOURCES} src/app/sealdialogs.cpp PROPERTIES COMPILE_OPTIONS -Os)
  endif()
  qt_add_executable(easypdf
    src/app/main.cpp
    src/app/mainwindow.cpp src/app/mainwindow.h src/app/docdialogs.cpp src/app/pluginactions.cpp src/app/pluginmanager.cpp src/app/autosave.cpp src/app/autosave.h src/app/dialogs.h
    src/app/signdialogs.cpp src/app/signdialogs.h
    src/app/convertdialogs.cpp src/app/convertdialogs.h
    src/app/pageview.cpp src/app/pageview.h
    src/app/splitview.cpp src/app/splitview.h src/app/ruler.cpp src/app/ruler.h
    src/app/propertypanel.cpp src/app/propertypanel.h
    src/app/sidebar.cpp src/app/sidebar.h
    src/app/doctabs.cpp src/app/doctabs.h src/app/toolspanel.cpp src/app/toolspanel.h src/app/toolsactions.cpp
    src/app/instance.cpp src/app/instance.h
    src/app/icons.cpp src/app/icons.h
    src/app/theme.cpp src/app/theme.h src/app/appicon.h
    src/app/starttrace.cpp src/app/starttrace.h
    src/app/ocrdialogs.cpp src/app/ocrdialogs.h
    src/app/sealdialogs.cpp src/app/sealdialogs.h ${EASYPDF_QR_SOURCES})
  easypdf_add_app_icon(easypdf)
  # Delay-load libraries go first on the link line (cmake/DelayLoad.cmake).
  easypdf_delayload_target(easypdf easypdf_core)
  easypdf_delayload_qt(easypdf PrintSupport)
  if(NOT MSVC)
    set_source_files_properties(src/app/convertdialogs.cpp PROPERTIES COMPILE_OPTIONS -Os)
  endif()
  target_link_libraries(easypdf PRIVATE easypdf_core Qt6::Widgets Qt6::PrintSupport Qt6::CorePrivate)
  target_compile_definitions(easypdf PRIVATE EASYPDF_VERSION="${PROJECT_VERSION}")
  # Simplified Chinese UI, embedded as a resource (:/i18n/easypdf_zh_CN.qm).
  find_package(Qt6 QUIET COMPONENTS LinguistTools)
  if(Qt6LinguistTools_FOUND)
    qt_add_translations(easypdf TS_FILES translations/easypdf_zh_CN.ts RESOURCE_PREFIX /i18n)
  else()
    # Cross builds (e.g. mingw from Linux) often have no LinguistTools package
    # for the target Qt; the host's lrelease works just as well.
    find_program(EASYPDF_LRELEASE NAMES lrelease lrelease-qt6
      HINTS "${QT_HOST_PATH}/bin" "${QT_HOST_PATH}/libexec" NO_CMAKE_FIND_ROOT_PATH)
    if(EASYPDF_LRELEASE)
      set(_qm "${CMAKE_CURRENT_BINARY_DIR}/i18n/easypdf_zh_CN.qm")
      add_custom_command(OUTPUT "${_qm}"
        COMMAND "${EASYPDF_LRELEASE}" -silent "${CMAKE_CURRENT_SOURCE_DIR}/translations/easypdf_zh_CN.ts" -qm "${_qm}"
        DEPENDS translations/easypdf_zh_CN.ts VERBATIM)
      set_source_files_properties("${_qm}" PROPERTIES GENERATED TRUE)
      qt_add_resources(easypdf easypdf_i18n PREFIX /i18n BASE "${CMAKE_CURRENT_BINARY_DIR}/i18n" FILES "${_qm}")
      message(STATUS "Chinese UI translation built with ${EASYPDF_LRELEASE}")
    else()
      message(STATUS "Qt LinguistTools not found: building without the Chinese UI translation")
    endif()
  endif()
  set_target_properties(easypdf PROPERTIES
    OUTPUT_NAME "EasyPdfEditor"
    WIN32_EXECUTABLE ON
    MACOSX_BUNDLE ON
    MACOSX_BUNDLE_BUNDLE_NAME "EasyPdf Editor"
    MACOSX_BUNDLE_GUI_IDENTIFIER "ca.easypdf.editor"
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION})
  if(MSVC)
    target_compile_options(easypdf PRIVATE /utf-8)
  endif()
  if(APPLE)
    # Everything lives inside EasyPdfEditor.app; macdeployqt adds Qt afterwards.
    install(TARGETS easypdf BUNDLE DESTINATION .)
    install(TARGETS easypdf-cli RUNTIME DESTINATION EasyPdfEditor.app/Contents/MacOS)
    install(FILES "${PDFIUM_DIR}/lib/libpdfium.dylib" DESTINATION EasyPdfEditor.app/Contents/Frameworks)
  else()
    install(TARGETS easypdf easypdf-cli RUNTIME DESTINATION bin)
  endif()
else()
  install(TARGETS easypdf-cli RUNTIME DESTINATION bin)
  if(APPLE)
    install(FILES "${PDFIUM_DIR}/lib/libpdfium.dylib" DESTINATION lib)
  endif()
endif()

if(_core_kind STREQUAL "SHARED")
  install(TARGETS easypdf_core RUNTIME DESTINATION bin)
endif()
if(WIN32)
  install(FILES "${PDFIUM_DIR}/bin/pdfium.dll" DESTINATION bin)
elseif(NOT APPLE)
  install(FILES "${PDFIUM_DIR}/lib/libpdfium.so" DESTINATION lib)
endif()
install(FILES LICENSE THIRD_PARTY_NOTICES.md DESTINATION share/doc/easypdf OPTIONAL)

# ---------------------------------------------------------------- plugins
# Optional features as plugin folders (plugins/<id>/), loaded only when first used.
option(EASYPDF_BUILD_PLUGINS "Build the optional plugins" ON)
if(WIN32)
  set(EASYPDF_PLUGIN_INSTALL_DIR bin/plugins)
elseif(APPLE)
  set(EASYPDF_PLUGIN_INSTALL_DIR plugins)  # a plugins folder next to EasyPdfEditor.app
else()
  set(EASYPDF_PLUGIN_INSTALL_DIR lib/easypdf/plugins)
endif()
# easypdf_add_plugin(<id> sources...): target easypdf-<id>, built into <build>/plugins/<id>/.
function(easypdf_add_plugin id)
  add_library(easypdf-${id} MODULE ${ARGN})
  set(_dir "${CMAKE_BINARY_DIR}/plugins/${id}")
  set_target_properties(easypdf-${id} PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${_dir}" RUNTIME_OUTPUT_DIRECTORY "${_dir}"
    C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden)
  if(WIN32)
    set_target_properties(easypdf-${id} PROPERTIES PREFIX "" SUFFIX ".dll")
  else()
    set_target_properties(easypdf-${id} PROPERTIES PREFIX "lib")
    if(APPLE)
      set_target_properties(easypdf-${id} PROPERTIES SUFFIX ".dylib")
    endif()
  endif()
  if(NOT MSVC)
    target_compile_options(easypdf-${id} PRIVATE -Os)
  endif()
  install(TARGETS easypdf-${id} LIBRARY DESTINATION ${EASYPDF_PLUGIN_INSTALL_DIR}/${id}
          RUNTIME DESTINATION ${EASYPDF_PLUGIN_INSTALL_DIR}/${id})
endfunction()

if(EASYPDF_BUILD_PLUGINS)
  # Office <-> PDF: Office/WPS/LibreOffice already on the machine for -> PDF; own exporters
  # for PDF -> DOCX/XLSX/PPTX/RTF/HTML/TXT (uses the app's PDFium, no other library).
  easypdf_add_plugin(office src/plugins/office/plugin.cpp src/plugins/office/engines.cpp
    src/plugins/office/layout.cpp src/plugins/office/writers.cpp)
  target_include_directories(easypdf-office PRIVATE third_party/stb)
  target_link_libraries(easypdf-office PRIVATE pdfium)
  if(WIN32)
    target_link_libraries(easypdf-office PRIVATE ole32 oleaut32 uuid)
  endif()

  # Dynamic XFA forms: the plugin only starts easypdf-xfa-helper, which loads an XFA-enabled
  # PDFium (V8 build, 30-45 MB, fetched by scripts/fetch-pdfium-xfa.*) from its own folder at run
  # time. Nothing here links against it, so the build needs only PDFium's headers.
  easypdf_add_plugin(xfa src/plugins/xfa/plugin.cpp)
  add_executable(easypdf-xfa-helper src/plugins/xfa/helper.cpp)
  set_target_properties(easypdf-xfa-helper PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/xfa")
  target_include_directories(easypdf-xfa-helper PRIVATE third_party/stb
    $<TARGET_PROPERTY:pdfium,INTERFACE_INCLUDE_DIRECTORIES>)
  if(NOT MSVC)
    target_compile_options(easypdf-xfa-helper PRIVATE -Os)
  endif()
  if(MINGW)
    # Its own process in plugins/xfa/: it cannot see the app's libstdc++/libgcc DLLs.
    # -municode: wmain, so file names in any language reach the helper intact.
    target_link_options(easypdf-xfa-helper PRIVATE -static -municode)
  elseif(UNIX AND NOT APPLE)
    target_link_libraries(easypdf-xfa-helper PRIVATE ${CMAKE_DL_LIBS})
  endif()
  install(TARGETS easypdf-xfa-helper RUNTIME DESTINATION ${EASYPDF_PLUGIN_INSTALL_DIR}/xfa)
  add_dependencies(easypdf-xfa easypdf-xfa-helper)
endif()
if(NCNN_DIR)
  add_subdirectory(plugins/ocr ${CMAKE_BINARY_DIR}/plugins-build/ocr)
endif()

# ---------------------------------------------------------------- tests
if(EASYPDF_BUILD_TESTS)
  enable_testing()
  add_executable(core_tests tests/core_tests.cpp)
  target_link_libraries(core_tests PRIVATE easypdf_core)
  target_compile_definitions(core_tests PRIVATE
    EASYPDF_WITH_QPDF_TEST=$<BOOL:${EASYPDF_WITH_QPDF}>)
  add_test(NAME core_tests COMMAND core_tests WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
  # New features (autotag, outline, labels, sanitize, redact, ...), see tests/feature_tests.cpp.
  add_executable(feature_tests tests/feature_tests.cpp)
  target_link_libraries(feature_tests PRIVATE easypdf_core)
  target_compile_definitions(feature_tests PRIVATE EASYPDF_WITH_QPDF_TEST=$<BOOL:${EASYPDF_WITH_QPDF}>
    EASYPDF_SIGN_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/sign")
  add_test(NAME feature_tests COMMAND feature_tests WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
  # Two broken "plugins" in <build>/test-plugins/<id>/ (never packaged) for the loader tests.
  foreach(_fake noentry badabi)
    add_library(easypdf-fake-${_fake} MODULE tests/fake_plugin.c)
    set_target_properties(easypdf-fake-${_fake} PROPERTIES OUTPUT_NAME easypdf-${_fake}
      LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test-plugins/${_fake}"
      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test-plugins/${_fake}" C_VISIBILITY_PRESET hidden)
    if(WIN32)
      set_target_properties(easypdf-fake-${_fake} PROPERTIES PREFIX "")
    elseif(APPLE)
      set_target_properties(easypdf-fake-${_fake} PROPERTIES SUFFIX ".dylib")
    endif()
    add_dependencies(feature_tests easypdf-fake-${_fake})
  endforeach()
  target_compile_definitions(easypdf-fake-badabi PRIVATE EP_FAKE_BAD_ABI)
  # Digital signatures (needs the plugin built into <build>/plugins/sign), see tests/sign_tests.cpp.
  if(TARGET easypdf-sign)
    add_executable(sign_tests tests/sign_tests.cpp)
    target_link_libraries(sign_tests PRIVATE easypdf_core)
    target_compile_definitions(sign_tests PRIVATE
      EASYPDF_WITH_QPDF_TEST=$<BOOL:${EASYPDF_WITH_QPDF}>
      EASYPDF_SIGN_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/sign")
    if(EASYPDF_WITH_QPDF)
      target_link_libraries(sign_tests PRIVATE ${EASYPDF_QPDF_TARGET})
      target_compile_definitions(sign_tests PRIVATE POINTERHOLDER_TRANSITION=4)
    endif()
    if(WIN32)
      target_link_libraries(sign_tests PRIVATE crypt32 ncrypt)  # removes the key the createKey test made
    endif()
    add_dependencies(sign_tests easypdf-sign)
    add_test(NAME sign_tests COMMAND sign_tests WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(sign_tests PROPERTIES ENVIRONMENT "EASYPDF_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
  endif()
  if(UNIX AND NOT CMAKE_CROSSCOMPILING)
    add_test(NAME cli_tests COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tests.sh ${CMAKE_CURRENT_BINARY_DIR})
  endif()
  if(EASYPDF_BUILD_GUI)
    find_package(Qt6 REQUIRED COMPONENTS Test Network)  # Network: a local server in a test
    qt_add_executable(gui_tests tests/gui_tests.cpp src/app/convertdialogs.cpp src/app/convertdialogs.h
      src/app/pageview.cpp src/app/pageview.h src/app/sidebar.cpp src/app/sidebar.h
      src/app/splitview.cpp src/app/splitview.h src/app/ruler.cpp src/app/ruler.h
      src/app/propertypanel.cpp src/app/propertypanel.h
      src/app/mainwindow.cpp src/app/mainwindow.h src/app/docdialogs.cpp src/app/pluginactions.cpp src/app/pluginmanager.cpp src/app/autosave.cpp src/app/autosave.h src/app/dialogs.h
      src/app/signdialogs.cpp src/app/ocrdialogs.cpp src/app/instance.cpp src/app/instance.h
      src/app/sealdialogs.cpp src/app/sealdialogs.h ${EASYPDF_QR_SOURCES}
      src/app/icons.cpp src/app/icons.h
      src/app/doctabs.cpp src/app/doctabs.h src/app/toolspanel.cpp src/app/toolspanel.h src/app/toolsactions.cpp
      src/app/theme.cpp src/app/theme.h)
    set_target_properties(gui_tests PROPERTIES WIN32_EXECUTABLE OFF MACOSX_BUNDLE OFF)
    target_link_libraries(gui_tests PRIVATE easypdf_core Qt6::Widgets Qt6::PrintSupport Qt6::CorePrivate Qt6::Test Qt6::Network)
    target_compile_definitions(gui_tests PRIVATE EASYPDF_SIGN_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/sign")
    add_test(NAME gui_tests COMMAND gui_tests)
    # easypdf-bench big.pdf: open-time measurements for large files (not installed, not a test).
    qt_add_executable(easypdf-bench tests/bench_open.cpp src/app/convertdialogs.cpp
      src/app/pageview.cpp src/app/propertypanel.cpp src/app/sidebar.cpp src/app/mainwindow.cpp src/app/docdialogs.cpp
      src/app/splitview.cpp src/app/ruler.cpp src/app/pluginactions.cpp src/app/pluginmanager.cpp src/app/autosave.cpp src/app/autosave.h src/app/signdialogs.cpp src/app/ocrdialogs.cpp src/app/instance.cpp
      src/app/sealdialogs.cpp ${EASYPDF_QR_SOURCES}
      src/app/doctabs.cpp src/app/toolspanel.cpp src/app/toolsactions.cpp
      src/app/icons.cpp src/app/theme.cpp)
    set_target_properties(easypdf-bench PROPERTIES WIN32_EXECUTABLE OFF MACOSX_BUNDLE OFF EXCLUDE_FROM_ALL ON)
    target_link_libraries(easypdf-bench PRIVATE easypdf_core Qt6::Widgets Qt6::PrintSupport Qt6::CorePrivate)
    set_tests_properties(gui_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endif()
endif()

# Windows has no RPATH: put pdfium.dll next to every executable in the build tree.
if(WIN32)
  foreach(t easypdf easypdf-cli core_tests feature_tests sign_tests gui_tests)
    if(TARGET ${t})
      add_custom_command(TARGET ${t} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PDFIUM_DIR}/bin/pdfium.dll" $<TARGET_FILE_DIR:${t}>)
    endif()
  endforeach()
endif()
