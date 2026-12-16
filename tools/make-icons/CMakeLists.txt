# Host-only tool that paints the EasyPdf Editor application icon.
# Not part of the main build. Usage (from anywhere):
#   cmake -S tools/make-icons -B /tmp/make-icons-build -G Ninja \
#         -DCMAKE_PREFIX_PATH=/opt/qt6.12-linux
#   cmake --build /tmp/make-icons-build
#   QT_QPA_PLATFORM=offscreen /tmp/make-icons-build/make-icons assets/icon
#   python3 tools/make-icons/pack_icons.py assets/icon
cmake_minimum_required(VERSION 3.21)
project(make_icons LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Qt6 REQUIRED COMPONENTS Gui)
add_executable(make-icons main.cpp)
target_link_libraries(make-icons PRIVATE Qt6::Gui)
