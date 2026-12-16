# EasyPdf Editor

小巧、快速的跨平台 PDF 编辑器（Windows / macOS / Linux）。目标是覆盖 Foxit PDF Editor、Adobe Acrobat 的常用功能，而安装体积只有它们的几十分之一。

![界面截图](docs/screenshot-zh_CN.png)

- **阅读**：连续滚动、缩放、缩略图、书签、全文搜索、选字复制、打印
- **批注**：高亮、下划线、删除线、波浪线、画笔、矩形、椭圆、直线、箭头、文本框、图章、便签、超链接、测量
- **页面**：旋转、删除、插入空白页、拖动排序、插入其他 PDF、导出部分页面、裁剪、倒序
- **内容**：添加文字（支持中文）、改已有文字、移动/删除页面对象、插入图片、放置签名图片、水印、页码、页眉页脚、Bates 编号、背景色、扁平化
- **表单**：填写 AcroForm 表单，添加字段，XFDF 导出/导入，重置
- **文档**：自动标签（Tagged PDF）、自动生成书签、元数据、页码标签、附件、对比两个 PDF
- **安全**：AES-256 加密、移除密码、真正的涂黑（查找并涂黑）、清除隐藏信息
- **界面**：Apple 风格，浅色/深色（夜间模式）、双页、全屏；多文档标签页（Ctrl+W 关闭，Ctrl+Tab 切换，可拖动排序；从资源管理器再打开 PDF 会作为新标签页加入已运行的窗口）
- **其他**：压缩优化、图片转 PDF
- **命令行**：`easypdf-cli` 可批量完成以上大多数操作（`easypdf-cli` 不带参数可看用法）

技术栈：C++17 + PDFium（BSD/Apache）+ Qt 6.12 Widgets（LGPL，动态链接）+ qpdf（Apache）+ HarfBuzz（MIT），全部可用于商业产品。

- 功能规划与开发计划：[docs/PLAN.md](docs/PLAN.md)
- 与 Foxit PDF Editor 2023 逐项对照：[docs/FOXIT_COMPARISON.md](docs/FOXIT_COMPARISON.md)
- 开发规则（第一条：快速、短小精悍）：[docs/DEV_RULES.md](docs/DEV_RULES.md)，函数索引：[docs/FUNCTION_INDEX.md](docs/FUNCTION_INDEX.md)
- 构建、测试、打包和体积数据：[docs/BUILD.md](docs/BUILD.md)
- 第三方许可证：[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)

下载包（在 dist/ 目录）：Linux x86-64 的 tar.xz 16.3 MB，Windows x64 的免安装 zip 22.6 MB（解压后约 54 MB，其中本程序自己约 2 MB，其余是 PDFium 和 Qt）。Windows 包是在 Linux 上交叉编译的，已在 Wine 里测试，还没在真正的 Windows 上运行过。

快速构建（Linux）：

```bash
scripts/fetch-pdfium.sh && cmake -S . -B build -G Ninja && cmake --build build && (cd build && ctest)
./build/EasyPdfEditor
```

Windows 版的交叉编译：`scripts/cross-build-windows.sh`，详见 docs/BUILD.md。
