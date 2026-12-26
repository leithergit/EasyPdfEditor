<!-- 草稿：GitHub 发布页 v0.7.8 的说明。标签必须是 v0.7.8：程序里的插件管理窗口从 releases/download/v0.7.8/ 下载插件清单和插件包。等 Lee 同意后才发布。 -->

# EasyPdf Editor 0.7.8

## 中文

轻量、免安装的 PDF 阅读与编辑器（C++ / PDFium / Qt 6.12），GPL-3.0。

**这一版的变化**
- OCR 多了一个可选的识别模型 small（百度 PaddleOCR 的 PP-OCRv6），和原来内置的 tiny 用同一个识别引擎，只换模型文件。在“帮助 → 插件”里单独下载，OCR 窗口里选“模型”。
  - tiny（随 OCR 插件，默认）：最快，清晰的打印件够用。
  - small（另下载，Win 12.2 MB / Linux 11.6 MB）：更准，慢约 3.5 倍，内存约多 0.5 GB。我们的测试里，很差的扫描件中文错字率 61.8% → 17.1%，繁体页 8.6–11.8% → 0%。
  - 论文（arXiv 2606.13108 表 6）的识别准确率 tiny / small / medium：加权平均 73.5 / 81.3 / 83.2%，手写中文 40.1 / 57.6 / 62.1%，繁体 65.0 / 77.0 / 78.6%。
  - 更准的 medium 还没有提供，以后作为另一个下载包加入。
- 默认的 OCR 插件只大 3 KB，主程序只大 4 KB。命令行加了 `--model small`。
- 0.7.7 的变化：大文件自动生成书签由 3 个扫描进程分段并行（4 万页测试文件 15.1 秒 → 6.4 秒）。

**主要功能**：阅读（大文件秒开、书签、缩略图、搜索、打印），批注与图章（属性面板实时编辑、图章模板、受保护印章），页面整理、表单、拆分视图、标尺、多文档标签页；可选插件：数字签名、OCR、Office 互转、XFA 表单。

**下载哪个包**

| 文件 | 内容 | 大小 |
|---|---|---|
| EasyPdfEditor-0.7.8-windows-x64.zip | Windows 程序，解压即用 | 15.72 MB |
| EasyPdfEditor-0.7.8-linux-x86_64.tar.xz | Linux 程序，解压即用 | 16.68 MB |
| …-plugin-sign-… | 数字签名插件（签署、验证，受保护印章需要） | Win 0.02 MB / Linux 0.09 MB |
| …-plugin-ocr-… | OCR 插件（扫描件转可搜索 PDF，中英文） | Win 4.2 MB / Linux 3.7 MB |
| …-plugin-ocr-small-… | OCR 更准的 small 模型（需要 OCR 插件） | Win 12.2 MB / Linux 11.6 MB |
| …-plugin-office-… | Office 互转插件（Word/Excel/PPT 转 PDF 需电脑上已有 Office、WPS 或 LibreOffice） | Win 0.11 MB / Linux 0.07 MB |
| …-plugin-xfa-… | XFA 表单插件 | Win 0.11 MB / Linux 0.02 MB |
| …-plugin-xfa-engine-… | XFA 动态表单的排版引擎（配合 XFA 插件） | Win 13.2 MB / Linux 10.3 MB |
| EasyPdfEditor-0.7.8-plugins-<平台>.txt | 插件清单：文件名、大小、SHA-256（插件管理窗口用） | — |

**插件怎么装**：在程序里用“帮助 → 插件”下载，会校验 SHA-256；也可以手动把插件包解压到程序所在文件夹。都不需要安装程序、不写注册表。

**还没在真机上验证的部分**：Windows 包在 Linux 上交叉编译，只在 Wine 里测过；0.7.6 已在真正的 Windows 上确认 4 万页秒开，0.7.7 起的分进程书签生成和 0.7.8 的 OCR 模型包还没在真正的 Windows 上跑过。用电脑 TPM 芯片保存印章私钥的部分还没在真正的 Windows 上测过。macOS 版只在 GitHub 上构建并通过测试，没有签名和公证，这份草稿里没有它。程序没有代码签名，Windows 可能提示未知发布者。

**SHA-256**
- windows-x64.zip：`a7e5cb486542ef11ac5b46955a1e596e2d518712aad7a0a02d749878436f5e58`
- linux-x86_64.tar.xz：`04e3d4e984c0cbe5de34a7bd712f3fc9b7109478c5aef4917c3738fab38348ac`
- 插件包见两个清单文件。

## English

A small, portable PDF viewer and editor (C++ / PDFium / Qt 6.12), GPL-3.0.

**What's new**
- OCR now offers an optional, larger recognition model, small (PaddleOCR PP-OCRv6), on the same engine as the built-in tiny model; only the model files differ. Download them in Help → Plugins and pick one under "Model" in the OCR window.
  - tiny (in the OCR plugin, default): fastest, fine for clean print.
  - small (separate download, Win 12.2 MB / Linux 11.6 MB): more accurate, about 3.5x slower, about 0.5 GB more memory. In our tests, character errors on a very poor Chinese scan went from 61.8% to 17.1%, and on Traditional Chinese pages from 8.6–11.8% to 0%.
  - The paper's recognition accuracy (arXiv 2606.13108, table 6), tiny / small / medium: weighted average 73.5 / 81.3 / 83.2%, handwritten Chinese 40.1 / 57.6 / 62.1%, Traditional Chinese 65.0 / 77.0 / 78.6%.
  - The more accurate medium model is not offered yet; it will come later as another download.
- The default OCR plugin grows by 3 KB and the app by 4 KB. The CLI has `--model small`.
- From 0.7.7: Auto Bookmarks on large files run as 3 parallel scanning processes (40,000-page test file: 15.1 s → 6.4 s).

**Main features**: viewing (large files open instantly, bookmarks, thumbnails, search, print), annotations and stamps (live property panel, stamp templates, protected seals), page organizing, forms, split view, rulers, tabs; optional plugins: digital signatures, OCR, Office conversion, XFA forms.

**Which file to download**

| File | What it is | Size |
|---|---|---|
| EasyPdfEditor-0.7.8-windows-x64.zip | Windows app, unzip and run | 15.72 MB |
| EasyPdfEditor-0.7.8-linux-x86_64.tar.xz | Linux app, unpack and run | 16.68 MB |
| …-plugin-sign-… | Digital signatures (sign, verify; needed for protected seals) | Win 0.02 MB / Linux 0.09 MB |
| …-plugin-ocr-… | OCR (scans to searchable PDF, Chinese and English) | Win 4.2 MB / Linux 3.7 MB |
| …-plugin-ocr-small-… | More accurate OCR model, small (needs the OCR plugin) | Win 12.2 MB / Linux 11.6 MB |
| …-plugin-office-… | Office conversion (Word/Excel/PPT to PDF uses an installed Office, WPS or LibreOffice) | Win 0.11 MB / Linux 0.07 MB |
| …-plugin-xfa-… | XFA forms | Win 0.11 MB / Linux 0.02 MB |
| …-plugin-xfa-engine-… | Layout engine for dynamic XFA forms (with the XFA plugin) | Win 13.2 MB / Linux 10.3 MB |
| EasyPdfEditor-0.7.8-plugins-<platform>.txt | Plugin list: file, size, SHA-256 (used by the plugin manager) | — |

**Installing plugins**: use Help → Plugins inside the app (downloads are checked against SHA-256), or unpack a plugin archive into the program folder. No installer, no registry entries.

**Not yet verified on real hardware**: the Windows build is cross-compiled on Linux and tested under Wine. 0.7.6 was confirmed on real Windows (40,000 pages open instantly); the parallel bookmark scan (0.7.7) and the OCR model packs (0.7.8) have not run on real Windows yet. Keeping seal keys in the TPM chip has not been tested on real Windows. The macOS build passes its tests on GitHub but is unsigned and not notarized, so it is not in this draft. The binaries are not code-signed; Windows may warn about an unknown publisher.

**SHA-256**
- windows-x64.zip: `a7e5cb486542ef11ac5b46955a1e596e2d518712aad7a0a02d749878436f5e58`
- linux-x86_64.tar.xz: `04e3d4e984c0cbe5de34a7bd712f3fc9b7109478c5aef4917c3738fab38348ac`
- Plugin archives: see the two list files.
