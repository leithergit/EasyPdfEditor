# EasyPdf "sign" plugin (digital signatures). Optional: the app works without it.
# Output: <build>/plugins/sign/easypdf-sign.dll (Windows, CryptoAPI backend, no extra
# libraries) or libeasypdf-sign.so / .dylib (Mbed TLS backend, compiled in).
set(EP_SIGN_DIR "${CMAKE_BINARY_DIR}/plugins/sign")

if(WIN32)
  add_library(easypdf-sign MODULE sign_win.c sign_common.c)
  target_link_libraries(easypdf-sign PRIVATE crypt32 bcrypt ncrypt)
  set_target_properties(easypdf-sign PROPERTIES PREFIX "")
  if(NOT MSVC)
    # msvcrt's own printf family: mingw's replacement adds ~40 KB
    target_compile_definitions(easypdf-sign PRIVATE __USE_MINGW_ANSI_STDIO=0)
    target_compile_options(easypdf-sign PRIVATE -Os -ffunction-sections -fdata-sections)
    target_link_options(easypdf-sign PRIVATE -static-libgcc -s -Wl,--gc-sections)
  endif()
else()
  set(MBEDTLS_SOURCE_DIR "${CMAKE_SOURCE_DIR}/third_party/mbedtls" CACHE PATH "Mbed TLS 3.6 source tree")
  if(NOT EXISTS "${MBEDTLS_SOURCE_DIR}/library/x509_crt.c")
    message(STATUS "sign plugin: Mbed TLS not found in ${MBEDTLS_SOURCE_DIR} (scripts/fetch-mbedtls.sh); not built")
    return()
  endif()
  # The whole library is listed; the config (ep_mbedtls_config.h) turns most of it off and
  # the linker drops what is not used.
  file(GLOB EP_MBEDTLS_SRC "${MBEDTLS_SOURCE_DIR}/library/*.c")
  add_library(ep_mbedtls STATIC ${EP_MBEDTLS_SRC})
  target_include_directories(ep_mbedtls PUBLIC "${MBEDTLS_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
                             PRIVATE "${MBEDTLS_SOURCE_DIR}/library")
  target_compile_definitions(ep_mbedtls PUBLIC MBEDTLS_CONFIG_FILE="ep_mbedtls_config.h")
  set_target_properties(ep_mbedtls PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
  target_compile_options(ep_mbedtls PRIVATE -Os -ffunction-sections -fdata-sections -w)

  add_library(easypdf-sign MODULE sign_mbed.c pkcs12.c pkcs11.c rc2.c sign_common.c)
  target_link_libraries(easypdf-sign PRIVATE ep_mbedtls ${CMAKE_DL_LIBS})
  target_compile_options(easypdf-sign PRIVATE -Os -ffunction-sections -fdata-sections)
  set_target_properties(easypdf-sign PROPERTIES C_VISIBILITY_PRESET hidden)
  if(APPLE)
    target_link_options(easypdf-sign PRIVATE -Wl,-dead_strip)
    set_target_properties(easypdf-sign PROPERTIES SUFFIX ".dylib")  # a MODULE is .so by default
  else()
    target_link_options(easypdf-sign PRIVATE -Wl,--gc-sections -Wl,--exclude-libs,ALL -Wl,-z,defs)
  endif()
endif()

set_target_properties(easypdf-sign PROPERTIES
  C_STANDARD 99
  LIBRARY_OUTPUT_DIRECTORY "${EP_SIGN_DIR}"
  RUNTIME_OUTPUT_DIRECTORY "${EP_SIGN_DIR}")
# Plugins are found in <exe dir>/plugins (Windows), <exe dir>/../lib/easypdf/plugins (Linux) or
# <exe dir>/../PlugIns or the plugins folder next to EasyPdfEditor.app (macOS).
if(WIN32)
  install(TARGETS easypdf-sign LIBRARY DESTINATION bin/plugins/sign RUNTIME DESTINATION bin/plugins/sign)
elseif(APPLE)
  # next to the app, so adding or removing it leaves the app bundle (and its signature) alone
  install(TARGETS easypdf-sign LIBRARY DESTINATION plugins/sign)
else()
  install(TARGETS easypdf-sign LIBRARY DESTINATION lib/easypdf/plugins/sign)
endif()
