# EasyPdf Editor 构建与打包说明

依赖一览（全部可商用，均为动态链接或宽松许可证）：

| 组件 | 用途 | 许可证 |
|---|---|---|
| PDFium（预编译包，来自 bblanchon/pdfium-binaries） | 渲染、文字、批注、表单、页面操作 | BSD-3 / Apache-2.0 |
| Qt 6：Widgets、PrintSupport（LinguistTools 只在构建时用）。当前用 Qt 6.12.1 构建和测试，6.4 以上都能编译 | 图形界面、打印 | LGPL-3.0，必须动态链接 |
| qpdf 11 | AES-256 加密/解密、压缩、线性化 | Apache-2.0 |
| HarfBuzz（hb-subset） | 中文字体子集化，嵌入后的文件只有几十 KB | MIT |
| stb_image / stb_image_write（已放在 third_party/stb） | 图片解码 | 公有领域 |

数字签名插件（可选，`plugins/sign`，见 docs/PLUGINS.md）：Windows 只用系统 CryptoAPI，无额外依赖；Linux/macOS 需先运行 `scripts/fetch-mbedtls.sh` 取 Mbed TLS 3.6 源码（Apache-2.0，编进插件），没有源码时插件自动跳过。`-DEASYPDF_BUILD_SIGN_PLUGIN=OFF` 不编译插件。每个插件单独打包：Windows 为 `plugins/<名称>/`，Linux 包为 `bin/plugins/<名称>/`，各有一个 `EasyPdfEditor-<版本>-plugin-<名称>-<平台>` 压缩包，解压到程序目录即可；程序主包默认不含插件（`BUNDLE_PLUGINS=1` 可打进主包）。

CMake 选项：`-DEASYPDF_BUILD_GUI=OFF` 只编译核心库和命令行；`-DEASYPDF_WITH_QPDF=OFF` 不用 qpdf（没有加密和压缩）；`-DEASYPDF_WITH_HARFBUZZ=OFF` 不做字体子集化（嵌入中文字体后文件会大几 MB）；`-DEASYPDF_BUILD_TESTS=OFF` 不编译测试。

## Linux（已在 Ubuntu 24.04 x86-64 上实测）

```bash
sudo apt install build-essential cmake ninja-build pkg-config \
     qt6-base-dev qt6-tools-dev qt6-l10n-tools libqpdf-dev libharfbuzz-dev
scripts/fetch-pdfium.sh                 # 下载 PDFium 到 third_party/pdfium
cmake -S . -B build -G Ninja            # 用其他 Qt 时加 -DCMAKE_PREFIX_PATH=<Qt 安装目录>
cmake --build build
(cd build && ctest)                     # core_tests、feature_tests、sign_tests、gui_tests（无需显示器）、cli_tests（命令行端到端）
./build/EasyPdfEditor                   # 启动；--lang zh_CN 或 --lang en 可强制界面语言
scripts/package-linux.sh                # 生成 dist/EasyPdfEditor-<版本>-linux-x86_64.tar.xz
```

Ubuntu 24.04 自带的是 Qt 6.4.2，用它可以直接编译，测试全部通过。发布用的包改用 Qt 6.12.1：Qt 官方下载站在这台构建机上连不上，所以从 GitHub 上的 Qt 源码编译（qtbase 加 qttools 里的翻译工具，配置时加 `-no-icu`），再用 `-DCMAKE_PREFIX_PATH=<Qt 6.12.1 目录>` 编译本程序。

`package-linux.sh` 会用编译时选中的那套 Qt，把 Qt、qpdf、HarfBuzz 一起打进包里，解压后运行 `./easypdf`。如果那套 Qt 没有带 Qt 自身的中文翻译，用 `QTBASE_QM=<qtbase_zh_CN.qm 路径>` 指定。如果目标机器已经装了 Qt 6（例如做成发行版的软件包），用 `BUNDLE_QT=0 scripts/package-linux.sh`，只带程序本身和 PDFium。

## Windows x64：在 Linux 上交叉编译（已实测编译和打包，在 Wine 里测试）

现在发布的 Windows 包就是这样做出来的：在 Ubuntu 24.04 上用 mingw-w64 交叉编译，Qt 6.12.1 和其他依赖都从源码编译。

```bash
sudo apt install mingw-w64 cmake ninja-build python3 zip git \
     libxcb1-dev libxkbcommon-x11-dev libfontconfig-dev libcups2-dev   # 编译 Linux 端的 Qt 工具要用
PDFIUM_DEST=third_party/pdfium-win scripts/fetch-pdfium.sh win-x64
scripts/cross-build-windows.sh          # 结果：dist/EasyPdfEditor-<版本>-windows-x64.zip
```

脚本依次做这几件事（工作目录默认 `~/easypdf-win`，可用 `WORK=` 改）：

1. 用 mingw 编译 zlib、libjpeg-turbo、HarfBuzz、qpdf 的静态库，静态链接进程序，所以不会多出 DLL。
2. 编译 Linux 端的 Qt 6.12.1（只用它的 moc、rcc、lrelease 等工具），再交叉编译 Windows 端的 Qt 6.12.1（只要 Core、Gui、Widgets、PrintSupport，按体积优化并去掉用不到的功能，见“启动速度”）。Ubuntu 24.04 的 mingw-w64 头文件版本较旧，脚本会先打 `scripts/patches/` 里的一个一行补丁。
3. 编译 EasyPdf Editor，再用 `scripts/package-windows-mingw.sh` 把程序、easypdf-core.dll、Qt DLL、平台插件、GCC 运行库、PDFium、Qt 中文翻译放进一个目录并压成 zip。脚本会检查每个 exe 和 DLL 依赖的 DLL（包括推迟加载的）要么在包里，要么是 Windows 自带的。

已经编好依赖或 Qt 时，可以用 `SKIP_DEPS=1`、`SKIP_QT=1` 跳过对应步骤。编 Qt 在 4 核机器上大约要一小时。

Wine 测试说明（2026-12-16，Wine 9.0）：Windows 版的 17 项核心测试全部通过（包括中文文件名的读写）；命令行工具在 Wine 里能正常加水印、加密、渲染中文文件名的文件；打包后的图形界面程序能启动、打开 PDF、显示中文界面（用的是 Qt 的 offscreen 平台插件截图，见 docs/screenshot-windows-wine-zh_CN.png）。0.2 版：核心 130 项、新功能 503 项检查全部通过；20 项界面测试里 19 项的检查全部通过（124 项），弹出对话框的那一项仍在 Wine 里卡住，另有一项检查都通过但退出时卡住（逐项单独运行：`EASYPDF_TEST_FILTER=<测试名>`，需把 Qt6Test.dll 和 qoffscreen.dll 放到程序旁）。0.1 版：6 项界面交互测试里有 5 项通过；弹出对话框的那一项在 Wine 里卡住，最小的 Qt 示例程序在 Wine 里也同样关不掉对话框，所以是 Wine 的问题，不是本程序的问题。Qt 6.12 的 Windows 平台插件在 Wine 9.0 里起不来（Wine 没有实现它要用的一个颜色管理函数 WcsCreateIccProfile），真正的 Windows 10/11 都有这个函数。**这个 Windows 包还没有在真正的 Windows 电脑上运行过**，第一次在 Windows 上试的时候请留意启动和对话框。

0.5 版（2026-12-17）：在这台机器的 Wine 里，环境变量 `QT_QPA_PLATFORM` 传不到 Windows 进程（其他变量可以），所以要在命令行上加 **`-platform offscreen`**，例如 `wine gui_tests.exe -platform offscreen`。以前以为是“Wine 关不掉对话框”的卡住，其实是测试没有用上 offscreen 平台。加上这个参数后，核心 29 项、新功能 41 项、签名 21 项、命令行 248 项、界面 66 项测试在 Wine 里全部通过，没有卡住的。

## Windows 10/11 x64：在 Windows 上用 Visual Studio 编译（脚本已写好，还没有实测）

1. 安装 Visual Studio 2022（勾选“使用 C++ 的桌面开发”）、CMake、Ninja。
2. 用 Qt 在线安装器装 Qt 6.12.1 的 “MSVC 2022 64-bit”（6.5 以上也可以），记下路径，例如 `C:\Qt\6.12.1\msvc2022_64`。
3. 用 vcpkg 装 qpdf 和 HarfBuzz。建议用静态三元组，这样不会多出一堆 DLL：
   ```bat
   git clone https://github.com/microsoft/vcpkg C:\vcpkg && C:\vcpkg\bootstrap-vcpkg.bat
   C:\vcpkg\vcpkg install qpdf harfbuzz --triplet x64-windows-static-md
   ```
4. 在 “x64 Native Tools Command Prompt for VS 2022” 里：
   ```bat
   powershell -ExecutionPolicy Bypass -File scripts\fetch-pdfium.ps1
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release ^
         -DCMAKE_PREFIX_PATH=C:\Qt\6.12.1\msvc2022_64 ^
         -DCMAKE_TOOLCHAIN_FILE=C:\vcpkg\scripts\buildsystems\vcpkg.cmake ^
         -DVCPKG_TARGET_TRIPLET=x64-windows-static-md
   cmake --build build
   cd build && ctest && cd ..
   set PATH=C:\Qt\6.12.1\msvc2022_64\bin;%PATH%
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

## 体积（2026-12-26 实测 0.7.9，Qt 6.12.1）

| 实测（字节） | 0.7.8 | 0.7.9 | 变化 |
|---|---|---|---|
| Windows zip | 15,716,234 | 15,734,395 | +18,161 |
| Windows 解压后（不含插件） | 36,059,134 | 36,096,510 | +37,376 |
| Linux tar.xz | 16,683,460 | 16,674,592 | -8,868 |

0.7.9 的增长：EasyPdfEditor.exe 1,037,327 → 1,073,167 字节（最近文件、自动保存和恢复），easypdf-core.dll 5,634,560 → 5,636,096。其他文件大小不变。Linux 包变小是因为这次编 Qt 的机器没有 OpenGL 头文件，少了一个用不到的 xcb-glx 插件。插件没有改动，0.7.8 的插件包可以直接用。

速度（Wine，和 0.7.8 交替运行，中位数）：不带文件到窗口画好 137.8 → 137.5 ms（各 6 次）；打开 4 万页、398 MB 的文件到第一页画好 290 → 279 ms（各 5 次），没有差别。

Wine 测试（0.7.9）：核心 302 项、功能、签名 2462 项检查全部通过；122 项界面测试逐项运行，检查全部通过（其中 76 项在检查完成后测试程序退出时卡住，0.7.8 的测试程序在同一台机器上抽查 18 项也一样；打包好的程序本身能正常退出）。命令行 236 项通过、5 项失败，都源于 Wine 读不了椭圆曲线证书的 .p12，0.7.8 也一样。Wine 测试要用 UTF-8 环境（`LC_ALL=C.UTF-8`），并去掉 `TMPDIR`：Ubuntu 的 Wine 9.0 在设置了 `TMPDIR` 时一启动就崩溃。

### 0.7.8（2026-12-26）

| 实测（字节） | 0.7.7 | 0.7.8 | 变化 |
|---|---|---|---|
| Windows zip | 15,712,091 | 15,716,234 | +4,143 |
| Windows 解压后（不含插件） | 36,052,478 | 36,059,134 | +6,656 |
| Linux tar.xz | 16,663,388 | 16,683,460 | +20,072 |
| OCR 插件 Windows zip | 4,217,489 | 4,220,912 | +3,423 |
| OCR 插件 Linux tar.xz | 3,721,752 | 3,725,096 | +3,344 |
| OCR small 模型包（新） | | 12,190,847 / 11,610,208 | Windows zip / Linux tar.xz |

0.7.8 的增长：EasyPdfEditor.exe 1,032,207 → 1,037,327 字节（OCR 窗口的模型选择、插件管理窗口的模型包），easypdf-core.dll 5,633,024 → 5,634,560（找模型包），easypdf-ocr.dll 2,905,088 → 2,913,280（LayerNorm 和自注意力两种层）。Linux 解压后只有 EasyPdfEditor 大了 8 KB，tar.xz 多出的是压缩差异。

0.7.7 的体积（对比 0.7.6）：Windows zip 15,692,725 → 15,712,091，解压后 36,017,150 → 36,052,478，Linux tar.xz 16,674,452 → 16,663,388。

0.7.7 的增长：EasyPdfEditor.exe 1,024,527 → 1,032,207 字节（分进程扫描标题、进度在主线程），easypdf-core.dll 5,627,392 → 5,633,024（分段扫描、结果编码和合并），easypdf-cli.exe 197,632 → 219,648（`heading-scan` 命令）。Linux 包变小是压缩差异。插件包内容不变，只是改名为 0.7.7，清单是 `EasyPdfEditor-0.7.7-plugins-<平台>.txt`。

0.7.6 的体积（对比 0.7.5）：Windows zip 15,687,147 → 15,692,725，解压后 36,004,350 → 36,017,150，Linux tar.xz 16,660,144 → 16,674,452。

0.7.6 的增长：EasyPdfEditor.exe 1,016,847 → 1,024,527 字节（页面尺寸按需读取、书签按需查页码、退出日志列出模块），easypdf-core.dll 5,622,272 → 5,627,392（尺寸缓存、按需查书签页码、书签生成的直方图）。

0.7.5 比 0.7.4：Windows zip 15,661,149 → 15,687,147，解压后 35,946,494 → 36,004,350，Linux 16,644,300 → 16,660,144。

0.7.5 的增长是插件管理窗口：EasyPdfEditor.exe 978,447 → 1,016,847 字节（窗口、解压），easypdf-core.dll 5,602,816 → 5,622,272（WinHTTP 下载、SHA-256 校验、换文件夹和重启后完成）。没有带 Qt6Network.dll（4.8 MB）：WinHTTP 是 Windows 自带的，第一次下载时才加载。插件包和 0.7.4 相同，另有每个平台一个清单 `EasyPdfEditor-0.7.5-plugins-<平台>.txt`（`scripts/plugin-manifest.sh <版本> <平台>` 生成），要和插件包一起放到 GitHub 发布页 `v0.7.5` 上，“帮助 → 插件”才能下载。

### 0.7.4（2026-12-24）

| 实测（字节） | 0.7.3 | 0.7.4 | 变化 |
|---|---|---|---|
| Windows zip | 15,653,673 | 15,661,149 | +7,476 |
| Windows 解压后（不含插件） | 35,930,110 | 35,946,494 | +16,384 |
| Linux tar.xz | 16,642,560 | 16,644,300 | +1,740 |

0.7.1 的增长（选中框旋转、旋转手柄、直线端点、图片和添加文字的选中与编辑、锁定）在 EasyPdfEditor.exe（944,143 → 961,039 字节）和 easypdf-core.dll（5,588,992 → 5,593,600：图片位置与角度、链接位置、添加文字的标记）。插件和 0.7.0 相同。

### 0.7.0（2026-12-18，Qt 6.12.1）


| 实测（字节） | 0.6.0 | 0.7.0 | 变化 |
|---|---|---|---|
| Windows zip | 15,575,858 | 15,639,799 | +63,941 |
| Windows 解压后（不含插件） | 35,762,495 | 35,898,366 | +135,871 |
| Linux tar.xz | 16,572,820 | 16,636,100 | +63,280 |
| 数字签名插件 Windows zip / 解压后 | 14,550 / 30,208 | 18,584 / 39,424 | +4,034 / +9,216 |
| 数字签名插件 Linux tar.xz | 86,176 | 87,520 | +1,344 |

0.7 的增长（受保护印章）在 EasyPdfEditor.exe（866,319 → 944,143 字节：新建、导入、用印对话框和二维码 `third_party/qrcodegen`）、easypdf-core.dll（5,535,744 → 5,588,992：`sealauth.cpp`）和 easypdf-cli.exe（193,024 → 197,632：`seal-info`），数字签名插件增加了密钥函数（加密到证书、解密、按指定证书验签、在 TPM 里建密钥）。没有新增库。OCR、Office、XFA 插件和 0.6.0 相同。

### 0.6.0（2026-12-17），Qt 6.12.1）

| 实测（字节） | 0.5.0 | 0.6.0 | 变化 |
|---|---|---|---|
| Windows zip | 15,534,685 | 15,575,858 | +41,173 |
| Windows 解压后（不含插件） | 35,674,943 | 35,762,495 | +87,552 |
| Windows 不带文件启动时加载的字节 | 约 21,634,099 | 21,672,499 | 约 +38,400 |
| Linux tar.xz | 16,535,796 | 16,572,820 | +37,024 |

0.6 的增长（加密图章模板、盖章并签名、用印记录）在 EasyPdfEditor.exe（826,895 → 866,319 字节：模板密码和用印记录窗口、盖章并签名）、easypdf-core.dll（5,494,784 → 5,535,744：模板加密 `stampvault.cpp`、用印记录 `seallog.cpp`，加解密用 qpdf 已有的加密接口（Linux 上由 GnuTLS 实现，Windows 上是 qpdf 自带的实现），没有新增库）和 easypdf-cli.exe（185,856 → 193,024）。Linux 包解压后 61,454,673 字节（0.5.0 为 61,319,505）。

| 0.6.0 插件 | Windows zip | Windows 解压后 | Linux tar.xz |
|---|---|---|---|
| OCR | 4,217,490 | 6,054,845 | 3,721,864 |
| Office | 111,068 | 223,232 | 72,688 |
| XFA | 114,788 | 270,776 | 20,752 |
| 数字签名 | 14,550 | 30,208 | 86,176 |

插件和 0.5.0 基本相同（相差几十字节是压缩包里的版本号和时间）。盖章并签名用的是已有的数字签名插件，没有新插件。

0.5.0 的增长主要在 EasyPdfEditor.exe（675,343 → 826,895 字节：属性面板、拆分视图、标尺、标签栏、所有工具面板），easypdf-core.dll 5,436,416 → 5,494,784（图章形状和批注属性，`shapes.cpp` 按 `-Os` 编译），easypdf-cli.exe 180,736 → 185,856；0.4.0 → 0.5.0：Windows zip 15,425,260 → 15,534,685，Linux tar.xz 16,428,932 → 16,535,796。包里带 LICENSE（GPL-3.0 全文）。

下表是 0.4.0 的数据，留作对比：

| 内容 | 大小 |
|---|---|
| Linux：图形界面程序 EasyPdfEditor + 命令行工具（已 strip） | 1.8 MB（0.1 版 1.1 MB） |
| Linux：PDFium 动态库 | 6.8 MB |
| Linux：只含本程序 + PDFium 的包（系统已有 Qt 时） | 约 8 MB，tar.xz 约 3 MB |
| Linux：自带全部依赖的包（Qt 6.12.1）：解压后 / tar.xz | 54.8 MB / 16.43 MB（0.3 版 54.7 / 16.41，0.2 版 54.2 / 16.29，0.1 版 53.5 / 16.04） |
| Windows x64：解压后 / zip | 35.42 MB / 15.42 MB（0.3 版 35.37 / 15.40，0.3 版启动优化前 53.5 / 22.58，0.1 版 52.6 / 22.13）；0.4 的右键菜单和大文件优化共增加 25 KB（zip），不带文件启动时加载的字节从 21.44 MB 增到 21.48 MB |
| 插件（各自单独压缩包，Windows / Linux） | OCR 4.22 / 3.72 MB，Office 0.11 / 0.07 MB，XFA 0.11 / 0.02 MB（另需单独下载的 XFA 版 PDFium 32.6 MB），数字签名 0.015 / 0.09 MB |

Windows 包里各部分的大小（全部 strip，Qt 按下文“启动速度”精简编译）：Qt 的 4 个 DLL 共 18.0 MB（Core 5.1、Gui 7.0、Widgets 5.5、PrintSupport 0.3），pdfium.dll 7.8 MB，easypdf-core.dll 5.3 MB（核心代码加 qpdf、HarfBuzz，图形界面和命令行共用），EasyPdfEditor.exe 0.5 MB，easypdf-cli.exe 0.14 MB，GCC 运行库 2.4 MB，Windows 平台插件 0.8 MB。不再带样式插件。

0.2 版（对照 Foxit 补功能、自动标签、Apple 风格）让两个程序合计多了约 0.75 MB（Linux）/ 0.87 MB（Windows）。为控制体积，界面代码、命令行和自动标签模块按 `-Os` 编译（自动标签 300 页约 45 ms，和 `-O3` 一样快），渲染、页面视图和其余核心代码仍按 `-O3`；图标全部用代码绘制，只有应用图标的 7 张 PNG（约 30 KB）放进程序。

和上一版相比，Linux 包从 78 MB（tar.xz 23 MB）降到 53 MB（tar.xz 16 MB），主要是因为自己编的 Qt 6.12.1 不依赖 ICU，少了约 35 MB。Linux 包里还有约 7 MB 是 Ubuntu 的 qpdf 用到的 GnuTLS。

macOS 还没有实际打包，按各组件大小估算：只支持 Apple 芯片时约 35–40 MB，通用版（Intel + Apple 芯片）大约翻倍。作为对比，Adobe Acrobat 和 Foxit PDF Editor 安装后通常是 1 GB 左右。

## 大文件（0.4 版，2026-12-17）

32 MB 以上的文件不再整个读进内存，而是用 `FPDF_LoadCustomDocument` 按需读取（16 KB 一块，缓存 32 块；Linux/macOS 用 pread，Windows 用 ReadFile，打开期间禁止别的程序写入这个文件）。环境变量 `EASYPDF_STREAM_MIN_MB` 可改这个门槛，`0` 表示所有文件都按需读取。写回正在读取的文件前，程序先把它整个读进内存再写（`Document::releaseFile`），所有保存入口都走这一步。此外：页面视图最多保留 32 页已解析的页面（找可见页用二分查找）；撤销历史最多 50 步、合计 1 GB；缩略图只渲染可见的前后 6 张、最多保留 200 张；批注列表打开该标签页时才分批读取，编辑后只刷新那一页；书签按层读取，第一层不超过 30 项时自动展开一层。

测试文件用 `scripts/make-big-pdf.py` 生成（0.4 版测试用的 big.pdf 是旧脚本用 `--pages 5000 --kb 100 --every 1 --kids 3 --annots 10` 生成的 513.6 MB、5000 页、2.02 万书签、每 10 页一个便签的文件，图片未压缩；0.5 版脚本见下一节），计时用 `cmake --build build --target easypdf-bench` 后运行 `build/easypdf-bench 文件.pdf`（`BENCH_NO_SNAPSHOT=1` 跳过撤销快照，`BENCH_NO_COMMENTS=1` 跳过批注列表）。

| Linux（offscreen，热缓存） | 0.3 | 0.4 |
|---|---|---|
| 513.6 MB、5000 页：图形界面打开 / 第一页画好 | 1645 ms / — | 94 ms / 104 ms（冷缓存 104 ms） |
| 同上：打开后内存增加 | 1408 MB | 9.8 MB |
| 同上：书签标签页第一次显示（5000 个第一层） | 打开时已建好整棵树（含在 1645 ms 里） | 81 ms；点开一层 3.2 ms |
| 15.2 MB、2000 页、8.2 万书签：图形界面打开 | 879 ms | 46 ms（第一页 54 ms） |
| 同上：书签标签页第一次显示 / 点开一层 | 打开时已建好整棵树 | 32 ms / 6 ms |

| Wine（同一台机器，5 次中位数） | 0.3 | 0.4 |
|---|---|---|
| 513.6 MB：图形界面打开 / 第一页画好 | 2002 / 2028 ms | 307 / 381 ms |
| 8.2 万书签：图形界面打开 / 第一页画好 | 5531 / 5558 ms | 76 / 136 ms |
| 不带文件启动到窗口显示 | 508 ms | 525–548 ms（调换顺序后相同，视为没有变化） |

已知限制：PDFium 关闭页面后仍保留已解析的页面对象，直到文档关闭，所以浏览或扫描（批注列表、搜索、对比）过的页面越多，内存越大——513 MB 文件打开批注列表（500 条，分批 660 ms）后内存增加约 530 MB。生成脚本写的是未压缩的图片，PDFium 做撤销快照时要重新压缩，所以这个文件每次编辑的撤销快照要 12–14 秒；正常压缩的 500 MB 文件约 1.5 秒。

## 内存（0.5 版，2026-12-17）

原则：只做不变慢的内存优化。

- **重新打开没改过的文档。** PDFium 读过的对象（页面内容、图片数据）要到文档关闭才释放，扫描一遍 5000 页就多占约 520 MB。现在用 `FPDF_FILEACCESS` 统计 PDFium 从文件读了多少字节，这个数和它留在内存里的量基本一致。超过 256 MB（环境变量 `EASYPDF_PARSE_BUDGET_MB`，`0` 表示不限）且文档没改过时，就在两批工作之间关闭再重新打开它（`Document::reload`，500 MB 文件约 20 ms）。触发点只有几处：批注列表每批之后、缩略图每批之后、标签扫描之后、搜索每页之后，以及页面视图重绘时（排队到下一轮事件循环）。“没改过”的判断：没有任何编辑调用，没有表单输入，没有 `markEdited()`（撤销快照前和侧栏的编辑都会调用），流式读取的文件也没被别的程序原地改写（POSIX 比较打开时的大小和修改时间；Windows 上打开期间别人不能写）。书签句柄重新打开后会失效，侧栏按位置重新对应（`Sidebar::remapBookmarkHandles`）。重新打开后释放的内存在空闲 1 秒后才交还系统（`releaseFreeMemory`：glibc 用 `malloc_trim`，Windows 用 `HeapCompact`，macOS 用 `malloc_zone_pressure_relief`）。扫描过程中交还会让后面的页面重新缺页，批注列表慢 25%。
- **第一个撤销快照直接复制文件。** 没改过的文档就是文件本身，所以第一次编辑前的快照直接复制源文件字节（`sourceBytes`），不再让 PDFium 重写整个文件。重写会解析并保留所有对象。
- **页面缓存按字节限制。** 页面视图的渲染缓存除了 24 页的上限，还限制在 64 MB 以内，可见页和当前页不会被挤出。以前 1280 像素宽时约 120 MB，Retina 屏约 700 MB。页面和缩略图直接渲染进 `QImage` 的缓冲区（RGB32，不复制，`QPixmap::fromImage` 也不用转换格式）。
- **Linux/macOS 所有文件都按需读取。** 小文件打开更快，也少占一份文件大小的内存（25 MB 的文件打开时从 +49 MB 降到 +20 MB，打开从 22 ms 降到 8 ms）。Windows 仍然是 32 MB 以上才按需读取，以保持 0.3 的共享行为：别的程序正在写的小文件照样能打开。

测试文件 `scripts/make-big-pdf.py big-0.5.pdf --pages 5000 --kb 106 --every 1 --kids 3 --annots 10`：545,357,736 字节，5000 页，2.02 万书签，每 10 页一个便签。图片用 Flate 压缩，每页有 16 行真实文字（含可搜索的 `ref-00001` 这类编号），生成约 18 秒，`--seed` 相同时输出完全相同。

| Linux offscreen 1280×800，3 次中位数，内存是相对打开前的增量（MB） | 0.4 | 0.5 |
|---|---|---|
| big.pdf（513.6 MB）：批注列表后 / 缩略图后 / 滚动 500 页后 | +533 / +549 / +668 | +297 / +89 / +181 |
| big.pdf：滚动 500 页 / 跳页 50 次；最后常驻内存 / 峰值 | 2926 / 352 ms；726 / 726 MB | 2356 / 296 ms；243 / 355 MB |
| big-0.5.pdf（545 MB）：批注列表后 / 缩略图后 / 滚动 500 页后 | +567 / +577 / +694 | +293 / +89 / +200 |
| big-0.5.pdf：滚动 500 页 / 跳页 50 次；最后常驻内存 / 峰值 | 4464 / 518 ms；753 / 753 MB | 3836 / 444 ms；265 / 354 MB |
| marks.pdf（15 MB，8.2 万书签）：滚动后 / 最后常驻 | +222 / 353 MB | +141 / 274 MB |
| 25 MB、300 页图片文件：打开后 / 滚动后 / 最后常驻 | +49 / +211 / 237 MB | +20 / +123 / 149 MB |
| 第一次编辑的撤销快照（刚打开）：big.pdf / big-0.5.pdf / marks.pdf | 12.3 s / 1.2 s / 1.5 s，另多占 560 / 600 / 206 MB | 0.35 s / 0.36 s / 10 ms，不多占 |

图形界面打开和第一页的时间不变（big.pdf 94 / 105 ms 对 93 / 102 ms）。批注列表的总时间在噪声范围内：本机同时有其他构建，8 次测量 big-0.5 的最小值是 0.4 版 962 ms 对 0.5 版 985 ms。只看核心循环（`annotations` + `releasePage`），重新打开反而更快（1162 ms 对 667 ms），因为堆不再越来越大。

合并审查后的复测（Linux offscreen，空配置，big-0.5.pdf 3 次）：

| | 0.4（2a531b9） | 0.5 |
|---|---|---|
| big-0.5.pdf：图形界面打开 / 第一页画好 | 88–98 / 105–122 ms | 85 / 97–118 ms |
| big-0.5.pdf：跳到中间 | 16–19 ms | 9 ms |
| big-0.5.pdf：缩略图后常驻内存 | 636 MB | 141–146 MB |
| big-0.5.pdf：滚动 500 页后增加 | +693 MB | +195–200 MB |
| big-0.5.pdf：第一个撤销快照 | 0.81–1.05 s（重写） | 0.37–0.44 s（复制文件） |
| marks.pdf（15 MB）：打开到第一页（10 次中位数） | 113.8 ms | 102.0 ms |
| 空窗口：首次绘制（15 次中位数） | 46.3 ms | 48.1 ms |
| 空窗口：callgrind 指令数 | 152.9M | 167.5M（+9.5%，几乎全是“所有工具”面板的绘制） |

Wine（同一台机器，5 次中位数；内存是 Wine 进程的常驻内存，从 Linux 一侧读取）：

| | 0.4 | 0.5 |
|---|---|---|
| big.pdf：滚动 500 页 / 之后常驻内存 | 7.7 s / 810 MB | 4.3 s / 398 MB |
| big-0.5.pdf：滚动 500 页 / 之后常驻内存 | 9.6 s / 841 MB | 6.0 s / 454 MB |
| big-0.5.pdf：跳到中间 | 22.0 ms | 13.4 ms |
| big-0.5.pdf：图形界面打开 / 第一页画好 | 305 / 365 ms | 310 / 380 ms |
| big.pdf：全部书签读出 | 1190 ms | 608 ms |
| 不带文件启动：窗口显示 / 首次绘制 | 147.6 / 157.8 ms | 163.4 / 173.4 ms（多出的约 16 ms 是建“所有工具”面板） |
| big-0.5.pdf：编辑后的撤销快照（重写整个文件） | 952 ms | 1856 ms（**未解决**：约慢一倍，big.pdf 和 marks.pdf 没有变化） |

## 启动速度（2026-12-16）

### 启动计时开关

设置环境变量 `EASYPDF_STARTUP_TRACE=1`（或加参数 `--startup-trace`）后，程序把启动各阶段距离**进程创建**的毫秒数写到标准错误输出，并追加到临时目录里的 `easypdf-startup.log`（Windows 是 `%TEMP%\easypdf-startup.log`）。不开时几乎没有开销。Windows 上用 PowerShell：

```powershell
$env:EASYPDF_STARTUP_TRACE=1
.\EasyPdfEditor.exe 某个文件.pdf        # 窗口出来、第一页画好后即写入日志，可直接关掉
Get-Content $env:TEMP\easypdf-startup.log
```

日志每次启动一段，各行依次是：DLL 加载完、`main()` 开始、QApplication 建好、主题、翻译、主窗口建好、窗口显示、文件打开、第一次绘制、第一页画好（括号里是和上一行的差）。第一行“DLLs loaded”包括 Windows 加载程序依赖的全部 DLL 的时间（第一次运行时杀毒软件扫描这些 DLL 的时间也算在里面）。

进程创建**之前**的时间不在日志里：SmartScreen 检查和杀毒软件扫描 EasyPdfEditor.exe 本身。要量从“双击”到“窗口可用”的总时间，可在程序目录里运行：

```powershell
$s=[Diagnostics.Stopwatch]::StartNew(); $p=Start-Process .\EasyPdfEditor.exe -PassThru; $null=$p.WaitForInputIdle(60000); $s.ElapsedMilliseconds
```

建议这样比较：把 zip 解压到一个新目录，量第一次，再量第二次。如果第一次比第二次慢很多，而且日志里“DLLs loaded”也慢很多，就是第一次运行时的文件扫描；如果总时间慢而日志里各项都不慢，时间花在进程创建之前（SmartScreen）。用 `Get-ChildItem -Recurse | Unblock-File` 去掉“来自网络”的标记后在新目录里再量一次，可以看出 SmartScreen 占多少。

### 做了哪些优化

Linux 上程序本身从启动到第一页画好只要约 50 ms（offscreen，本机），Wine 里约 0.2 秒，代码本身没有能解释 5–10 秒的地方。Windows 第一次启动慢，最可能的原因是 Defender/SmartScreen 对**没有签名、第一次见到**的 exe 和 DLL 逐个扫描（必要时还要联网查询），以及冷启动时从磁盘读文件，耗时大致和启动时要加载的文件个数、字节数成正比。所以这次主要减少启动时加载的字节数和文件数：

1. **样式在 QApplication 之前设置**（`theme::installStyle()`）：Qt 不再先加载 Windows 默认样式插件（qmodernwindowsstyle.dll，它还会去找 Segoe Fluent Icons 字体）再丢掉。包里不再带 styles 目录。
2. **推迟加载**（`cmake/DelayLoad.cmake`，MinGW 用 `dlltool --output-delaylib`，MSVC 用 `/DELAYLOAD`）：pdfium.dll、Qt6PrintSupport.dll 和新的 easypdf-core.dll 都在第一次用到时才加载，不带文件启动时不加载这 13.5 MB。PDFium 也改为第一次打开文档时才初始化。
3. **核心库共用**：MinGW 构建默认把核心代码和 qpdf、HarfBuzz 编成一个 easypdf-core.dll（`-DEASYPDF_SHARED_CORE=OFF` 恢复静态链接），图形界面和命令行共用，少了一份 5 MB 的重复代码。
4. **精简编译 Qt**（`scripts/cross-build-windows.sh`）：`-optimize-size`，去掉 QTimeZone（Qt6Core 里 4 MB 的时区名称表；QDateTime 的本地时间、UTC 和固定时差照常可用）、伊斯兰/波斯历法、Intel CET 标记（Windows 上不起作用）和 libstdc++ 调试断言，链接时去掉没用到的段。Qt 三个主要 DLL 从 29.6 MB 降到 17.6 MB。
5. 打包时全部 `strip --strip-all`，并报告“不带文件启动时加载的字节数”。

| 项目（Windows 包） | 优化前 | 优化后 |
|---|---|---|
| 解压后 / zip | 53.5 MB / 22.58 MB | 35.1 MB / 15.28 MB |
| 不带文件启动时加载的 exe/DLL | 11 个，48.0 MB | 8 个，21.3 MB |
| 打开文件后再加载 | 无 | easypdf-core.dll 5.3 MB、pdfium.dll 7.8 MB |
| Wine 里到窗口画好（不带文件，中位数，热/冷） | 152 / 203 ms | 124 / 170 ms |
| Wine 里到第一页画好（带文件，中位数，热/冷） | 191 / 331 ms | 176 / 245 ms |

Wine 没有杀毒扫描和 SmartScreen，磁盘也很快，只能粗略代表 Windows；“冷”是清空 Linux 页缓存并把程序目录复制到新路径后的第一次运行。`-Os` 编译的 Qt 让建主窗口在 Wine 里慢了约 6 ms，换来 12 MB 更少的字节。

加了标签页和 4 个插件菜单后（0.3 版最终回归，Wine，15 次合并取中位数）：不带文件到窗口画好 134.4 ms，带文件到第一页画好 198.1 ms，和加之前（135.7 / 198.0 ms）没有差别；插件只在第一次用到时才加载，不影响启动。

### 我们改不了的

没有数字签名的程序第一次从下载的 zip 里运行时，SmartScreen 和 Defender 的检查可能要几秒，这不在程序控制范围内。最有效的办法是**给所有 exe 和 DLL 做 Authenticode 签名**（OV 代码签名证书，或微软的 Trusted Signing），签名后信誉会随下载量积累，检查也快得多；其次就是继续减少启动时加载的字节数和文件数。

## 更新界面翻译

界面字符串改了以后：

```bash
# lupdate 在 Qt 目录的 bin 下；Ubuntu 自带的 Qt 是 /usr/lib/qt6/bin/lupdate
lupdate src/app -ts translations/easypdf_zh_CN.ts -no-obsolete
python3 scripts/fill_zh_CN.py           # 用脚本里的对照表填中文；新字符串先加到表里
```

程序启动时按系统语言自动选择界面语言，也可以用 `--lang zh_CN`、`--lang en` 或环境变量 `EASYPDF_LANG` 指定。

## 应用图标

图标由 `tools/make-icons/` 里的小程序用代码画出（Apple 风格：蓝色圆角方形底、白色文档、“PDF”字样和铅笔），生成 `assets/icon/` 下 16–1024 像素的 PNG、Windows 的 `easypdf.ico`、macOS 的 `easypdf.icns` 和 SVG：

```bash
cmake -S tools/make-icons -B /tmp/make-icons-build -G Ninja -DCMAKE_PREFIX_PATH=/opt/qt6.12-linux
cmake --build /tmp/make-icons-build
QT_QPA_PLATFORM=offscreen /tmp/make-icons-build/make-icons assets/icon --preview assets/icon/preview.png
python3 tools/make-icons/pack_icons.py assets/icon
```

`cmake/AppIcon.cmake` 负责接入：所有平台把 16–256 的 PNG 编进程序作窗口图标；Windows 把 .ico 和版本信息写进 exe；macOS 放进 app 包；Linux 安装到 `share/icons/hicolor` 并安装 `easypdf-editor.desktop`。

## OCR 插件（可选）

先用 `plugins/ocr/build-ncnn.sh` 编一个精简的静态 ncnn（Linux 和 Windows 各一份），再在 cmake 命令里加 `-DNCNN_DIR=<ncnn 安装目录>`；不加就不编插件。插件和模型生成在 `<build>/plugins/ocr/`，两个打包脚本会把它作为单独的 `plugins/ocr` 文件夹放进包里。详见 [PLUGINS.md](PLUGINS.md)。
## Plugins

`-DEASYPDF_BUILD_PLUGINS=ON` (default) builds the optional plugins into `<build>/plugins/<id>/`
(see docs/PLUGINS.md): `office` (Office <-> PDF) and `xfa` (dynamic XFA forms; its engine is
fetched separately with `scripts/fetch-pdfium-xfa.sh <build>/plugins/xfa` or set
`EASYPDF_XFA_PDFIUM`). The packaging scripts put each plugin in its own archive and leave them
out of the app archive unless `BUNDLE_PLUGINS=1`. Tests find them through
`EASYPDF_PLUGIN_PATH` (relative entries are taken from the current folder); `EASYPDF_PLUGIN_PATH_ONLY=1` searches only those folders; `tests/cli_tests.sh` sets it itself, and uses `EASYPDF_TEST_PYTHON`
(a Python with python-docx, openpyxl and python-pptx) and LibreOffice when they are there.
