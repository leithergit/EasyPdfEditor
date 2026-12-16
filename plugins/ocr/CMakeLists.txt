# OCR plugin (optional): PP-OCR text detection + recognition on Tencent ncnn.
# Built only when NCNN_DIR points at an ncnn install made by build-ncnn.sh.
# Output: <build>/plugins/ocr/{libeasypdf-ocr.so | easypdf-ocr.dll} plus the
# model files, i.e. the folder that is copied into <app>/plugins/ocr.
find_package(ncnn CONFIG REQUIRED PATHS "${NCNN_DIR}" NO_DEFAULT_PATH)
set(EASYPDF_OCR_MODELS "${CMAKE_CURRENT_SOURCE_DIR}/models" CACHE PATH "OCR model folder (det/rec .param/.bin, keys.txt)")
set(_out "${CMAKE_BINARY_DIR}/plugins/ocr")

add_library(easypdf-ocr SHARED ocr_plugin.cpp)
target_include_directories(easypdf-ocr PRIVATE "${CMAKE_SOURCE_DIR}/src/plugin")
target_link_libraries(easypdf-ocr PRIVATE ncnn)
set_target_properties(easypdf-ocr PROPERTIES
  AUTOMOC OFF AUTOUIC OFF AUTORCC OFF CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
  LIBRARY_OUTPUT_DIRECTORY "${_out}" RUNTIME_OUTPUT_DIRECTORY "${_out}")
if(WIN32)
  set_target_properties(easypdf-ocr PROPERTIES PREFIX "")
endif()
if(NOT MSVC)
  target_compile_options(easypdf-ocr PRIVATE -O2 -ffunction-sections -fdata-sections)
  target_link_options(easypdf-ocr PRIVATE -Wl,--gc-sections -s)
  if(WIN32)
    # Self-contained DLL: no dependency on the app's GCC runtime DLLs, so it
    # also loads into an MSVC build of the app.
    target_link_options(easypdf-ocr PRIVATE -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic)
  endif()
endif()

foreach(f det.param det.bin rec.param rec.bin keys.txt)
  add_custom_command(TARGET easypdf-ocr POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${EASYPDF_OCR_MODELS}/${f}" "${_out}/${f}")
endforeach()
