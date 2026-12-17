# Application icon for EasyPdf Editor.
#
#   include(cmake/AppIcon.cmake)
#   easypdf_add_app_icon(<gui target>)   # Qt resource + per-platform icon
#   easypdf_add_cli_icon(<cli target>)   # Windows only: icon + VERSIONINFO
#
# Sources live in assets/icon (regenerate with tools/make-icons). Only the
# 16..256 px PNGs (about 30 KB) are embedded in the binary, under :/appicon/;
# the 512/1024 px PNGs exist only to build easypdf.icns.

set(EASYPDF_ICON_DIR "${CMAKE_CURRENT_LIST_DIR}/../assets/icon")
get_filename_component(EASYPDF_ICON_DIR "${EASYPDF_ICON_DIR}" ABSOLUTE)
get_filename_component(_easypdf_icon_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(EASYPDF_SOURCE_ROOT "${_easypdf_icon_root}")
set(EASYPDF_ICON_SIZES 16 24 32 48 64 128 256)

# .rc files need the resource compiler (MSVC rc / mingw windres). The Windows
# platform modules normally enable it already; enable_language() must run at
# file scope, so do it here rather than inside the functions.
if(WIN32)
  enable_language(RC)
endif()

function(easypdf_add_app_icon target)
  set(_files "")
  foreach(_n IN LISTS EASYPDF_ICON_SIZES)
    list(APPEND _files "${EASYPDF_ICON_DIR}/easypdf-${_n}.png")
  endforeach()
  # :/appicon/easypdf-<N>.png, see src/app/appicon.h
  qt_add_resources(${target} "appicon" PREFIX /appicon BASE "${EASYPDF_ICON_DIR}" FILES ${_files})

  if(WIN32)
    # Explorer / taskbar icon and file properties.
    set(_rc "${EASYPDF_SOURCE_ROOT}/src/app/easypdf.rc")
    set_property(SOURCE "${_rc}" APPEND PROPERTY OBJECT_DEPENDS "${EASYPDF_ICON_DIR}/easypdf.ico")
    target_sources(${target} PRIVATE "${_rc}")
  elseif(APPLE)
    set(_icns "${EASYPDF_ICON_DIR}/easypdf.icns")
    set_source_files_properties("${_icns}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(${target} PRIVATE "${_icns}")
    set_target_properties(${target} PROPERTIES MACOSX_BUNDLE_ICON_FILE easypdf.icns)
  elseif(UNIX)
    # freedesktop: hicolor theme icons + .desktop entry (Icon=easypdf-editor).
    foreach(_n IN LISTS EASYPDF_ICON_SIZES)
      install(FILES "${EASYPDF_ICON_DIR}/easypdf-${_n}.png"
              DESTINATION share/icons/hicolor/${_n}x${_n}/apps
              RENAME easypdf-editor.png)
    endforeach()
    install(FILES "${EASYPDF_SOURCE_ROOT}/assets/linux/easypdf-editor.desktop"
            DESTINATION share/applications)
  endif()
endfunction()

function(easypdf_add_cli_icon target)
  if(WIN32)
    set(_rc "${EASYPDF_SOURCE_ROOT}/src/cli/easypdf-cli.rc")
    set_property(SOURCE "${_rc}" APPEND PROPERTY OBJECT_DEPENDS "${EASYPDF_ICON_DIR}/easypdf.ico")
    target_sources(${target} PRIVATE "${_rc}")
  endif()
endfunction()
