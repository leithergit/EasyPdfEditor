# EasyPdf Editor 构建与打包说明

依赖一览（全部可商用，均为动态链接或宽松许可证）：

| 组件 | 用途 | 许可证 |
|---|---|---|
| PDFium（预编译包，来自 bblanchon/pdfium-binaries） | 渲染、文字、批注、表单、页面操作 | BSD-3 / Apache-2.0 |
| Qt 6.4 及以上：Widgets、PrintSupport（LinguistTools 只在构建时用） | 图形界面、打印 | LGPL-3.0，必须动态链接 |
| qpdf 11 | AES-256 加密/解密、压缩、线性化 | Apache-2.0 |
| HarfBuzz（hb-subset） | 中文字体子集化，嵌入后的文件只有几十 KB | MIT |
| stb_image / stb_image_write（已放在 third_party/stb） | 图片解码 | 公有领域 |

CMake 选项：`-DEASYPDF_BUILD_GUI=OFF` 只编译核心库和命令行；`-DEASYPDF_WITH_QPDF=OFF` 不用 qpdf（没有加密和压缩）；`-DEASYPDF_WITH_HARFBUZZ=OFF` 不做字体子集化（嵌入中文字体后文件会大几 MB）；`-DEASYPDF_BUILD_TESTS=OFF` 不编译测试。

## Linux（已在 Ubuntu 24.04 x86-64 上实测）

```bash
sudo apt install build-essential cmake ninja-build pkg-config \
     qt6-base-dev qt6-tools-dev qt6-l10n-tools libqpdf-dev libharfbuzz-dev
scripts/fetch-pdfium.sh                 # 下载 PDFium 到 third_party/pdfium
cmake -S . -B build -G Ninja
cmake --build build
(cd build && ctest)                     # 核心测试 + 图形界面交互测试（无需显示器）
./build/EasyPdfEditor                   # 启动；--lang zh_CN 或 --lang en 可强制界面语言
scripts/package-linux.sh                # 生成 dist/EasyPdfEditor-<版本>-linux-x86_64.tar.xz
```

`package-linux.sh` 默认会把 Qt、ICU、qpdf、HarfBuzz 一起打进包里，解压后运行 `./easypdf`。如果目标机器已经装了 Qt 6（例如做成发行版的软件包），用 `BUNDLE_QT=0 scripts/package-linux.sh`，只带程序本身和 PDFium。

## Windows 10/11 x64（脚本已写好，还没有在 Windows 上实测）

1. 安装 Visual Studio 2022（勾选“使用 C++ 的桌面开发”）、CMake、Ninja。
2. 用 Qt 在线安装器装 Qt 6.5 或更新版本的 “MSVC 2019/2022 64-bit”，记下路径，例如 `C:\Qt\6.8.0\msvc2022_64`。
3. 用 vcpkg 装 qpdf 和 HarfBuzz。建议用静态三元组，这样不会多出一堆 DLL：
   ```bat
   git clone https://github.com/microsoft/vcpkg C:\vcpkg && C:\vcpkg\bootstrap-vcpkg.bat
   C:\vcpkg\vcpkg install qpdf harfbuzz --triplet x64-windows-static-md
   ```
4. 在 “x64 Native Tools Command Prompt for VS 2022” 里：
   ```bat
   powershell -ExecutionPolicy Bypass -File scripts\fetch-pdfium.ps1
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release ^
         -DCMAKE_PREFIX_PATH=C:\Qt\6.8.0\msvc2022_64 ^
         -DCMAKE_TOOLCHAIN_FILE=C:\vcpkg\scripts\buildsystems\vcpkg.cmake ^
         -DVCPKG_TARGET_TRIPLET=x64-windows-static-md
   cmake --build build
   cd build && ctest && cd ..
   set PATH=C:\Qt\6.8.0\msvc2022_64\bin;%PATH%
   powershell -ExecutionPolicy Bypass -File scripts\package-windows.ps1
   ```
5. 结果在 `dist\EasyPdfEditor-<版本>-win-x64\bin\EasyPdfEditor.exe`，还有一个同名 zip。要做成安装程序，可以用 Inno Setup 或 NSIS 把这个目录打包；安装包大约是 zip 的大小。

如果 CMake 找不到 HarfBuzz 的子集库，可以先加 `-DEASYPDF_WITH_HARFBUZZ=OFF` 编出来，其他功能不受影响。

## macOS 12 及以上（脚本已写好，还没有在 Mac 上实测）

```bash
xcode-select --install
brew install cmake ninja qt qpdf harfbuzz pkg-config
scripts/fetch-pdfium.sh                 # 默认下载 mac-univ（Intel + Apple 芯片通用）
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
cmake --build build
(cd build && ctest)
open build/EasyPdfEditor.app
scripts/package-macos.sh                # 生成 dist/mac/EasyPdfEditor.app 和 dist/EasyPdfEditor-<版本>-mac.dmg
```

Homebrew 的 Qt 只有本机架构。如果只给 Apple 芯片的 Mac 用，可以 `scripts/fetch-pdfium.sh mac-arm64`，包会更小。正式对外发布还需要用 Apple 开发者证书签名并做公证（notarization），脚本里只做了 macdeployqt 默认的临时签名。

## 体积（2026-12-15 在 Linux x86-64 上实测）

| 内容 | 大小 |
|---|---|
| 图形界面程序 EasyPdfEditor（已 strip） | 0.68 MB |
| 命令行工具 easypdf-cli（已 strip） | 0.43 MB |
| PDFium 动态库（已 strip） | 6.8 MB |
| 只含本程序 + PDFium 的包（系统已有 Qt 时）：解压后 / tar.xz | 7.9 MB / 3.0 MB |
| 自带全部依赖的 Linux 包：解压后 / tar.xz | 78 MB / 23 MB |

自带依赖的 Linux 包里，ICU 国际化库占了约 35 MB。这是 Ubuntu 编译 Qt 时选择依赖 ICU 造成的；Qt 官方给 Windows 和 macOS 的版本不需要随程序附带这份 ICU 数据。另外 qpdf 在 Ubuntu 上用 GnuTLS 做加密算法，又带进来约 7 MB。去掉这两项，同样的程序大约 36 MB。

Windows 和 macOS 还没有实际打包，下面是按各组件常见大小估算的：Windows x64 安装后约 30–35 MB，zip 或安装包约 12–15 MB；macOS 只支持 Apple 芯片时约 35–40 MB，通用版（Intel + Apple 芯片）大约翻倍。作为对比，Adobe Acrobat 和 Foxit PDF Editor 安装后通常是 1 GB 左右。

## 更新界面翻译

界面字符串改了以后：

```bash
/usr/lib/qt6/bin/lupdate src/app -ts translations/easypdf_zh_CN.ts -no-obsolete
python3 scripts/fill_zh_CN.py           # 用脚本里的对照表填中文；新字符串先加到表里
```

程序启动时按系统语言自动选择界面语言，也可以用 `--lang zh_CN`、`--lang en` 或环境变量 `EASYPDF_LANG` 指定。
