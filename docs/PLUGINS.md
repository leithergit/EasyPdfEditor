# 插件

可选功能做成插件：每个插件是一个文件夹 `<程序>/plugins/<id>/`（Linux 包里是
`lib/easypdf/plugins/<id>/`），整个复制进去就能用，删掉就没有，不写注册表、不安装任何东西。
程序启动时不加载插件，只在第一次用到时 `easypdf::loadPlugin(id)`；接口见
`src/plugin/easypdf_plugin.h`。测试时用 `EASYPDF_PLUGIN_PATH` 指向构建目录的 `plugins/`。

## Office 互转插件

插件 id `office`（`EP_KIND_CONVERT`），源码 `src/plugins/office/`。

**大小**：Windows `easypdf-office.dll` 214 KB（单独 zip 109 KB），Linux `.so` 197 KB。
不带任何第三方库，只用程序已有的 PDFium 和公有领域的 stb_image_write（PNG/JPEG 编码、
deflate），zip 打包和 CRC32 自己写。程序启动时间不受影响（只检查文件是否存在）。

### Office/WPS → PDF：用电脑上已有的软件

我们不自带 Office 排版引擎。自带一个能正确排版 Word/Excel/PPT 的引擎（LibreOffice 300 MB
以上，或商业 SDK）违背“小、快、不安装”；自己写排版又不可能准确。所以只调用用户电脑上已经有的：

| 引擎 | 方式 | 说明 |
|---|---|---|
| Microsoft Word / Excel / PowerPoint | COM（`IDispatch`，ole32/oleaut32，无额外库） | `ExportAsFixedFormat` / `SaveAs` PDF |
| WPS 文字 / 表格 / 演示 | COM：`KWps.Application`、`KET.Application`、`KWPP.Application` | 与 MS Office 接口兼容 |
| LibreOffice（安装版或绿色版） | `soffice --headless --convert-to pdf` | 独立的临时配置目录 `-env:UserInstallation`，不碰用户自己的配置 |

- **只读检测**：`CLSIDFromProgID` 判断 COM 是否注册；LibreOffice 读注册表
  `SOFTWARE\LibreOffice\UNO\InstallPath`（只读）、Program Files、PATH、`/usr/lib/libreoffice`
  等。绿色版 LibreOffice 可在界面里选择文件夹（保存在程序设置里），或设环境变量
  `EASYPDF_SOFFICE`，或在 `plugins/office/office.ini` 写 `soffice=路径`。
- **顺序**：MS Office 格式先 MS、再 WPS、再 LibreOffice；WPS 格式（wps/et/dps）先 WPS；
  开放格式（odt/ods/odp）先 LibreOffice。一个失败就换下一个。`--engine ms|wps|lo`
  或 `EASYPDF_OFFICE_ENGINE` 可指定。
- **超时与取消**：默认 180 秒（`EASYPDF_OFFICE_TIMEOUT`）。COM 在单独的 STA 线程里跑；超时
  或取消时只结束我们自己启动的那个 Office 进程，用户已经打开的 Word 不会被关掉。
  LibreOffice 放进 Windows 作业对象 / Linux 进程组，超时连同子进程一起结束。
  带密码的文档不会弹框卡住（传入假密码，直接报错）。
- **都没有时**：报错“需要 Microsoft Office、WPS Office 或 LibreOffice；EasyPdf 不安装任何
  软件；如有绿色版 LibreOffice 请选择其文件夹”。

### PDF → Office：自己的小型导出器

PDF 没有段落和表格结构，任何转换都是“猜”。我们用 PDFium 读出每个字的位置、字体、字号、
粗斜体和颜色，按基线拼行、按间距分段，再识别：

- **分栏**：在页面中部找一条几乎没有文字穿过的竖直空白带，两边都要有足够多的整行；
  阅读顺序是先左栏后右栏，跨栏的标题把页面分成上下几段。
- **表格**：连续多行、每行至少两段、各段左边缘对齐的块识别为表格（2–12 列），页面上的
  细线和矩形框作为表格边框。
- **图片**：每页最多 200 张，有透明度用 PNG，否则 PNG 和 JPEG 取小的。

| 格式 | 内容 |
|---|---|
| DOCX | 段落、字体字号、粗斜体、颜色、对齐、段前距、分页、行内图片、简单表格 |
| XLSX | 每页一个工作表；每行文字一行，按整页的左边缘对齐位置分列，数字识别为数字，全粗体的格子加粗 |
| PPTX | 每页一张幻灯片：去掉文字后的页面图作为背景 + 可编辑文本框（位置不变） |
| RTF / HTML / TXT | 同 DOCX 的结构；HTML 图片内嵌；TXT 表格用 Tab 分隔 |

取舍：结果是“可编辑、版式接近”，不是“像素级还原”。复杂版式（文字环绕、多级嵌套表格、
合并单元格、旋转文字、公式）不还原；扫描件没有文字（先用 OCR 插件）。

### 测试清单

- 自动（`tests/cli_tests.sh`，有插件时运行）：Hello World 页、表格页导出六种格式；
  有 python-docx/openpyxl/python-pptx 时检查结构（`EASYPDF_TEST_PYTHON` 指定解释器）；
  有 LibreOffice 时测 DOCX/XLSX → PDF。
- 手工验证过：Hello World、两栏、表格、中文、带图片页面 → 六种格式，再用 LibreOffice
  转回 PDF 对比文字和渲染图；Wine 下 PDF → DOCX/XLSX/PPTX/RTF/HTML/TXT。
- **尚未验证（需要真实 Windows）**：Word/Excel/PowerPoint 和 WPS 的 COM 转换。请在装有
  Office 和 WPS 的 Windows 上各转一个 docx/xlsx/pptx/wps/et/dps：`easypdf-cli convert a.docx
  a.pdf --engine ms`、`--engine wps`；再测超时（`--timeout 5` 转一个大文件）时 Office
  进程是否被正确结束、用户已打开的 Word 是否不受影响。

## 动态表单（XFA）插件

XFA 是 Adobe 的 XML 表单（政府、银行表格常用）。分两种：

- **静态 XFA**：文件里同时有普通 AcroForm 域，PDFium（不带 XFA）能显示和填写。
- **动态 XFA**（`NeedsRendering`）：页面只有一句“请稍候……”，表单完全由 XML 模板排版，
  必须有 XFA 引擎才能看到。

### 不带 V8 的部分（在程序本体里）

`src/core/xfa.cpp`，约 33 KB，用 qpdf 读写 XFA 的 datasets（表单数据）包，自带一个小型
迭代 XML 解析器（显式栈，深度上限 4000，注释/CDATA 原样保留）。

| CLI | 作用 |
|---|---|
| `xfa-info IN` | 静态 / 动态 / 无；AcroForm 域数、数据包大小、插件和引擎是否就绪 |
| `xfa-export-data IN OUT.xml` | 导出表单数据（datasets） |
| `xfa-import-data IN DATA.xml OUT` | 导入数据：替换 datasets；静态表单同时填 AcroForm 域 |
| `xfa-sync IN OUT` | 把 AcroForm 域的值写回 datasets（在本程序里填完静态表单后用，Adobe Reader 显示的是 XFA 数据） |
| `xfa-drop IN OUT` | 删掉 XFA，只留 AcroForm（仅静态表单；动态表单拒绝） |
| `xfa-flatten IN OUT [--dpi]` | 用 XFA 插件把表单排版成普通 PDF（每页一张图） |

域名与数据的对应按 XFA 的默认绑定：`form1[0].#subform[0].Name[0]` → `form1/Name`，无名
`#subform` 层略去；复选框“开”写其开状态名，“关”写 `0`。

### 带 V8 的部分：插件 + 辅助进程

XFA 引擎只有一个现成的开源选择：PDFium 的 XFA 版，它必须带 V8 JavaScript 引擎。官方
pdfium-binaries 提供编译好的版本（Apache-2.0 打包；PDFium BSD-3/Apache-2.0，V8 BSD-3），
但很大：Windows x64 `pdfium.dll` 32.6 MB（普通版 7.8 MB），Linux x64 45.4 MB。

两种接法的取舍：

| 方案 | 启动 | 体积 | 风险 |
|---|---|---|---|
| 程序直接改用 XFA 版 PDFium（或延迟加载它） | 每次启动多映射 30–45 MB，V8 初始化 | 安装包 +25 MB 以上，所有人都要背 | 与普通 PDFium 同名符号冲突；V8 崩溃会带走整个程序 |
| **插件 + 辅助进程（采用）** | 0（不用就不加载） | 插件本身 Windows 26 KB + 234 KB 辅助程序，Linux 23 KB + 38 KB；引擎按需下载 | 进程隔离，崩溃或卡死只影响这一次排版，可超时结束 |

做法：`plugins/xfa/easypdf-xfa.dll` 只负责启动同目录下的 `easypdf-xfa-helper.exe`；辅助程序
运行时从**自己的文件夹**加载 `pdfium.dll`（XFA 版，不需要导入库，构建时也不需要 V8 SDK），
用 `FPDF_LoadXFA` 排版，`FPDF_RenderPageBitmap` + `FPDF_FFLDraw` 画出每页，编码成 JPEG 写成
新 PDF，然后退出，内存全部归还。密码通过标准输入传，不出现在命令行；进度一行一页，
可取消，默认 300 秒超时（`EASYPDF_XFA_TIMEOUT`）。V8 不需要我们初始化，
`FPDF_InitLibraryWithConfig`（version 2，isolate/platform 为空）由 PDFium 自己创建。

引擎不随程序发布（太大，且多数人用不到），用户需要时在插件文件夹里运行
`fetch-pdfium-xfa.ps1`（Windows）或 `fetch-pdfium-xfa.sh`：从 NuGet 下载
`bblanchon.PDFiumV8.*`（默认版本 161.0.8206，校验 SHA-256），NuGet 不通时改从 GitHub
release 下载 `pdfium-v8-<系统>-<架构>.tgz`。只往插件文件夹里放一个文件，不安装。
`EASYPDF_XFA_PDFIUM` 可直接指定引擎文件。

结果是“看得到、能打印”的静态副本（每页一张 150 dpi 图片，文字不可选）；数据的修改通过
导出/导入 XML 完成。真正在界面里交互填写动态表单需要把 XFA 引擎放进程序内部，代价见上表，
暂不做。

### 测试

- 自动：`tests/cli_tests.sh` 自己生成一个静态和一个动态的中性 XFA 表单（“Hello World”、
  “Alice 123”），测试上表全部命令；有引擎（`EASYPDF_XFA_PDFIUM` 或插件目录里有
  `libpdfium.so`）时测排版，没有时测“引擎缺失”的提示。
- 已验证：Linux 用官方 V8 版 libpdfium.so 排版动态表单（导入的新数据正确显示），一页约
  0.17 秒；Wine 下用官方 Win x64 `pdfium.dll` 同样通过（含程序启动约 0.75 秒）；
  `fetch-pdfium-xfa.sh` 的 NuGet 路径（Linux）。
- **尚未验证**：`fetch-pdfium-xfa.ps1`（这里没有 PowerShell）；两个脚本的 GitHub 备用下载
  路径（此环境无法访问 GitHub release）；真实的大型政府/银行 XFA 表单（只用了自己生成的
  小表单）；macOS。
