# Windows: load DLLs that a start without a document does not need on first
# use instead of at process start-up.
#
#   include(cmake/DelayLoad.cmake)
#   easypdf_delayload_pdfium(<pdfium imported target> <core target>)
#   easypdf_delayload_qt(<gui target> <Qt module, e.g. PrintSupport>)
#   easypdf_delayload_target(<gui target> <shared library target>)
#
# Every DLL an executable imports is mapped before main() runs, and on a first
# run from a fresh download the virus scanner reads each one in full. PDFium
# (7.8 MB) and the shared core (easypdf-core.dll, ~5 MB with qpdf and
# HarfBuzz) are only needed once a document is opened, Qt PrintSupport only
# when printing, so the GUI reaches them through delay-load thunks: a DLL is
# loaded by the first call into it. Document::open()/createNew() initialise
# PDFium themselves.
#
# MinGW: an import library with delay-load thunks is made with
#   dlltool --output-delaylib (the helper __delayLoadHelper2 is in mingw-w64's
#   libmingwex). Only functions get thunks; a data export (e.g. a Qt class's
#   staticMetaObject) is left to the normal import library, which is linked
#   after the delay-load one, so code that uses one still links and works; it
#   just loads that DLL at start-up again (check with objdump -p).
# MSVC: /DELAYLOAD:<dll> + delayimp.lib.
#
# Script mode (used at build time for import libraries that are built here):
#   cmake -DDELAY_NM=nm -DDELAY_DLLTOOL=dlltool -DDELAY_IMPLIB=lib.dll.a
#         -DDELAY_DLL=x.dll -DDELAY_OUT=libx_delay.a -P DelayLoad.cmake

# Function names exported through a GNU import library: each has a code thunk
# symbol "T <name>"; data exports only have __imp_/__nm_ symbols.
function(_easypdf_implib_functions out_var nm implib)
  execute_process(COMMAND "${nm}" "${implib}" OUTPUT_VARIABLE _syms RESULT_VARIABLE _rc)
  set(_names "")
  if(_rc EQUAL 0)
    string(REGEX MATCHALL "\n[0-9a-fA-F]+ T [^\n]+" _lines "\n${_syms}")
    foreach(_l IN LISTS _lines)
      string(REGEX REPLACE "^\n[0-9a-fA-F]+ T " "" _name "${_l}")
      list(APPEND _names "${_name}")
    endforeach()
  endif()
  set(${out_var} "${_names}" PARENT_SCOPE)
endfunction()

# Writes <out> (a delay-load import library for <dll_name>) from function names.
function(_easypdf_write_delaylib ok_var dlltool dll_name names out)
  get_filename_component(_dir "${out}" DIRECTORY)
  file(MAKE_DIRECTORY "${_dir}")
  list(JOIN names "\n" _body)
  file(WRITE "${out}.def" "LIBRARY ${dll_name}\nEXPORTS\n${_body}\n")
  execute_process(COMMAND "${dlltool}" -d "${out}.def" -D "${dll_name}" -y "${out}" RESULT_VARIABLE _rc)
  if(_rc EQUAL 0)
    set(${ok_var} TRUE PARENT_SCOPE)
  else()
    set(${ok_var} FALSE PARENT_SCOPE)
  endif()
endfunction()

if(CMAKE_SCRIPT_MODE_FILE)
  _easypdf_implib_functions(_names "${DELAY_NM}" "${DELAY_IMPLIB}")
  list(LENGTH _names _n)
  if(_n EQUAL 0)
    message(FATAL_ERROR "no functions exported by ${DELAY_IMPLIB}")
  endif()
  _easypdf_write_delaylib(_ok "${DELAY_DLLTOOL}" "${DELAY_DLL}" "${_names}" "${DELAY_OUT}")
  if(NOT _ok)
    message(FATAL_ERROR "dlltool failed for ${DELAY_DLL}")
  endif()
  return()
endif()

option(EASYPDF_DELAYLOAD "Windows: load PDFium, the shared core and Qt PrintSupport on first use, not at start-up" ON)
set(_EASYPDF_DELAYLOAD_SCRIPT "${CMAKE_CURRENT_LIST_FILE}")

function(_easypdf_find_nm out_var)
  if(CMAKE_NM)
    set(${out_var} "${CMAKE_NM}" PARENT_SCOPE)
  else()
    find_program(EASYPDF_NM NAMES x86_64-w64-mingw32-nm nm)
    set(${out_var} "${EASYPDF_NM}" PARENT_SCOPE)
  endif()
endfunction()

function(easypdf_delayload_pdfium pdfium_target core_target)
  if(NOT WIN32 OR NOT EASYPDF_DELAYLOAD)
    return()
  endif()
  if(MSVC)
    target_link_options(${core_target} INTERFACE "/DELAYLOAD:pdfium.dll")
    target_link_libraries(${core_target} INTERFACE delayimp)
    message(STATUS "pdfium.dll: delay-loaded (/DELAYLOAD)")
    return()
  endif()
  get_target_property(_dll ${pdfium_target} IMPORTED_LOCATION)
  if(NOT CMAKE_DLLTOOL OR NOT CMAKE_OBJDUMP OR NOT EXISTS "${_dll}")
    message(STATUS "pdfium.dll: loaded at start-up (dlltool/objdump not found)")
    return()
  endif()
  # The prebuilt PDFium comes with an MSVC import library only; read the
  # export names from the DLL: lines "\t[  12] FPDF_LoadPage" after
  # "[Ordinal/Name Pointer] Table". Its API is all C functions.
  execute_process(COMMAND "${CMAKE_OBJDUMP}" -p "${_dll}" OUTPUT_VARIABLE _dump RESULT_VARIABLE _rc)
  string(FIND "${_dump}" "[Ordinal/Name Pointer] Table" _at)
  set(_names "")
  if(_rc EQUAL 0 AND _at GREATER_EQUAL 0)
    string(SUBSTRING "${_dump}" ${_at} -1 _dump)
    string(REGEX MATCHALL "\n[ \t]*\\[ *[0-9]+\\] [A-Za-z_][A-Za-z0-9_]*" _lines "${_dump}")
    foreach(_l IN LISTS _lines)
      string(REGEX REPLACE ".*\\] " "" _name "${_l}")
      list(APPEND _names "${_name}")
    endforeach()
  endif()
  list(LENGTH _names _n)
  set(_ok FALSE)
  set(_lib "${CMAKE_BINARY_DIR}/delayload/libpdfium_delay.a")
  if(_n GREATER 100)
    _easypdf_write_delaylib(_ok "${CMAKE_DLLTOOL}" pdfium.dll "${_names}" "${_lib}")
  endif()
  if(NOT _ok)
    message(STATUS "pdfium.dll: loaded at start-up (could not make a delay-load library)")
    return()
  endif()
  set_target_properties(${pdfium_target} PROPERTIES IMPORTED_IMPLIB "${_lib}")
  message(STATUS "pdfium.dll: delay-loaded (${_n} exports)")
endfunction()

function(easypdf_delayload_qt target module)
  if(NOT WIN32 OR NOT EASYPDF_DELAYLOAD OR NOT TARGET Qt6::${module})
    return()
  endif()
  set(_dll "Qt6${module}.dll")
  if(MSVC)
    target_link_options(${target} PRIVATE "/DELAYLOAD:${_dll}")
    target_link_libraries(${target} PRIVATE delayimp)
    message(STATUS "${_dll}: delay-loaded (/DELAYLOAD)")
    return()
  endif()
  get_target_property(_imp Qt6::${module} IMPORTED_IMPLIB_RELEASE)
  if(NOT _imp)
    get_target_property(_imp Qt6::${module} IMPORTED_IMPLIB)
  endif()
  _easypdf_find_nm(_nm)
  set(_ok FALSE)
  set(_lib "${CMAKE_BINARY_DIR}/delayload/libQt6${module}_delay.a")
  if(CMAKE_DLLTOOL AND _nm AND EXISTS "${_imp}")
    _easypdf_implib_functions(_names "${_nm}" "${_imp}")
    list(LENGTH _names _n)
    if(_n GREATER 10)
      _easypdf_write_delaylib(_ok "${CMAKE_DLLTOOL}" "${_dll}" "${_names}" "${_lib}")
    endif()
  endif()
  if(NOT _ok)
    message(STATUS "${_dll}: loaded at start-up (could not make a delay-load library)")
    return()
  endif()
  # Call this before target_link_libraries(<target> ... Qt6::${module}) so the
  # delay-load library comes first on the link line.
  target_link_libraries(${target} PRIVATE "${_lib}")
  message(STATUS "${_dll}: delay-loaded (${_n} functions)")
endfunction()

# <lib_target> is a SHARED library built here (MinGW). Its delay-load import
# library is made after each build of it from its normal import library.
function(easypdf_delayload_target target lib_target)
  get_target_property(_type ${lib_target} TYPE)
  if(NOT WIN32 OR NOT EASYPDF_DELAYLOAD OR MSVC OR NOT _type STREQUAL "SHARED_LIBRARY")
    return()
  endif()
  _easypdf_find_nm(_nm)
  if(NOT CMAKE_DLLTOOL OR NOT _nm)
    message(STATUS "${lib_target}: loaded at start-up (dlltool/nm not found)")
    return()
  endif()
  set(_lib "${CMAKE_BINARY_DIR}/delayload/lib${lib_target}_delay.a")
  add_custom_command(OUTPUT "${_lib}"
    COMMAND "${CMAKE_COMMAND}" -DDELAY_NM=${_nm} -DDELAY_DLLTOOL=${CMAKE_DLLTOOL}
            -DDELAY_IMPLIB=$<TARGET_LINKER_FILE:${lib_target}> -DDELAY_DLL=$<TARGET_FILE_NAME:${lib_target}>
            -DDELAY_OUT=${_lib} -P "${_EASYPDF_DELAYLOAD_SCRIPT}"
    DEPENDS ${lib_target} $<TARGET_LINKER_FILE:${lib_target}> "${_EASYPDF_DELAYLOAD_SCRIPT}"
    COMMENT "Delay-load import library for ${lib_target}" VERBATIM)
  add_custom_target(${lib_target}_delayload DEPENDS "${_lib}")
  add_dependencies(${target} ${lib_target}_delayload)
  # Call this before target_link_libraries(<target> ... ${lib_target}).
  target_link_libraries(${target} PRIVATE "${_lib}")
  message(STATUS "${lib_target}: delay-loaded by ${target}")
endfunction()
