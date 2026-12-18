# EasyPdf Editor

小巧、快速的跨平台 PDF 编辑器（Windows / macOS / Linux）。目标是覆盖 Foxit PDF Editor、Adobe Acrobat 的常用功能，而安装体积只有它们的几十分之一。

![界面截图](docs/screenshot-zh_CN.png)

- **阅读**：连续滚动、缩放、缩略图、书签、全文搜索、选字复制、打印；大文件秒开（500 MB、5000 页约 0.1 秒，书签按层加载，8 万个书签也不卡）
- **右键菜单**：选中文字（复制、高亮等标记、带注释高亮、标记涂黑、搜索、加书签）、批注（编辑、复制、删除）、链接（打开、复制地址、删除）、图片和对象（复制、另存图片、编辑、删除）、页面空白处（在此加便签/文本框/图章、加书签、旋转/插入/删除/导出本页、缩放、工具、属性）、页面外灰色区（缩放、双页、夜间模式）；Menu 键和 Shift+F10 也能打开
- **批注**：高亮、下划线、删除线、波浪线、画笔、矩形、椭圆、直线、箭头、文本框、图章、便签、超链接、测量
- **页面**：旋转、删除、插入空白页、拖动排序、插入其他 PDF、导出部分页面、裁剪、倒序
- **内容**：添加文字（支持中文）、改已有文字、移动/删除页面对象、插入图片、放置签名图片、水印、页码、页眉页脚、Bates 编号、背景色、扁平化
- **表单**：填写 AcroForm 表单，添加字段，XFDF 导出/导入，重置
- **文档**：自动标签（Tagged PDF）、自动生成书签、元数据、页码标签、附件、对比两个 PDF
- **安全**：AES-256 加密、移除密码、真正的涂黑（查找并涂黑）、清除隐藏信息
- **0.5 新增**：
  - 标签页仿 Chrome 外观，鼠标移到关闭按钮上显示红色；启动时左侧显示“所有工具”面板
  - 拆分视图：同一文档水平或垂直拆成两个窗格，分别看不同页；标尺，单位可选 pt / mm / cm / in
  - 属性面板：图章、便签、文本框、直线、箭头、矩形、椭圆等的字体、颜色、线宽、线型、箭头样式、角度，选中后在右侧实时修改，不再弹对话框
  - 图章：方章、圆角方章、圆章、椭圆章、三角章，环绕文字、中心文字、倾斜，可保存为模板（0.6：模板加密并绑定本机，复制到别的电脑打不开；可另设密码，每次启动后第一次使用时输入一次）
  - 高亮不再有缝隙、盖住整个字；下划线在字的底部，删除线连续
  - 大文件内存降低约一半到三分之二，速度不变或更快
- **0.6 新增：图章防盗用**：
  - 图章模板加密并绑定本机本账户，复制到别的电脑打不开；可另设密码，每次启动输一次，可随时锁定
  - 盖章并签名：图章直接成为外观相同的数字签名，任何 PDF 阅读器都能查验真伪、签名后是否被改，并记下印章和用印人
  - 用印记录：每次盖章自动记一行（时间、文件、页、印章、证书、用户），带本机密钥的校验链，改动或删除能查出
- **0.7 新增：受保护印章（用印许可）**：
  - 属性面板 → 图章 → “新建受保护印章”：设有效期（可永久）、授权人（证书文件，或在本机 TPM 里新建不可导出的密钥）、管理员、验证码位数（6 或 8 位），管理员签名后生成印章文件
  - 每次用印要三样：授权人的私钥、它的 PIN（或 Windows Hello）、保管人手机上 Authy / Microsoft / Google Authenticator 显示的验证码；创建时扫一次二维码，另给 8 个一次性恢复码
  - 用印即签名并记录；印章文件被改、管理员不受信任、过期、未到期、时钟被调回、验证码重复使用、连续输错都会拒绝
  - 命令行 `easypdf-cli seal-info` 查看印章的有效期、授权人、管理员和签名
- **0.7.1 新增：对象的选中、旋转与编辑**：
  - 选中框跟着对象旋转；拖圆形手柄绕中心旋转矩形、椭圆、图章、文本框（Shift 按 15° 吸附）
  - 直线、箭头拖住一端绕另一端转动、拉伸
  - 插入的图片、添加的文字、链接用“选择”工具点一下即可选中、移动、缩放、删除
  - 右键“锁定 / 解锁”批注；夜间模式下图片不再反色；修正旋转后的图章框越拖越大
- **界面**：Apple 风格，浅色/深色（夜间模式）、双页、全屏；多文档标签页（Ctrl+W 关闭，Ctrl+Tab 切换，可拖动排序；从资源管理器再打开 PDF 会作为新标签页加入已运行的窗口）
- **其他**：压缩优化、图片转 PDF
- **插件（可选，各自一个压缩包，解压到程序目录即可用，删掉文件夹即去掉；不用时不加载）**：
  - 数字签名：签署与验证（Windows 用系统证书库，含智能卡；也可用 .pfx/.p12），插件 0.03 MB（Linux 0.2 MB）
  - OCR：扫描件转可搜索 PDF、查看识别文字，中英文，插件约 6 MB（含模型）
  - Office 互转：Word/Excel/PPT/WPS 转 PDF（调用电脑上已有的 Office、WPS 或 LibreOffice）；PDF 转 DOCX/XLSX/PPTX/RTF/HTML/TXT（自带），插件约 0.2 MB
  - XFA 表单：静态 XFA 表单直接填写；动态 XFA 表单导出/导入数据、排版成普通页面（排版引擎另有一个包 `plugin-xfa-engine`，Windows 13.2 MB，解压到程序目录即可，也可在插件文件夹里运行 fetch-pdfium-xfa 脚本下载）
- **命令行**：`easypdf-cli` 可批量完成以上大多数操作（`easypdf-cli` 不带参数可看用法）

| 标签页和所有工具 | 属性面板和图章 |
|---|---|
| ![标签页和所有工具](docs/screenshot-0.5-tabs-tools.png) | ![属性面板](docs/screenshot-0.5-properties.png) |
| **拆分视图和标尺** | **高亮、下划线、删除线** |
| ![拆分视图](docs/screenshot-0.5-split.png) | ![标记](docs/screenshot-0.5-markup.png) |
| **加密模板（0.6）** | **盖章并签名（0.6）** |
| ![加密模板](docs/screenshot-0.6-template-lock.png) | ![盖章并签名](docs/screenshot-0.6-seal-signed.png) |
| **新建受保护印章（0.7）** | **用印：密钥 + 手机验证码（0.7）** |
| ![新建受保护印章](docs/screenshot-0.7-seal-create.png) | ![用印](docs/screenshot-0.7-seal-use.png) |

技术栈：C++17 + PDFium（BSD/Apache）+ Qt 6.12 Widgets（LGPL，动态链接）+ qpdf（Apache）+ HarfBuzz（MIT），全部可用于商业产品。

- 功能规划与开发计划：[docs/PLAN.md](docs/PLAN.md)
- 与 Foxit PDF Editor 2023 逐项对照：[docs/FOXIT_COMPARISON.md](docs/FOXIT_COMPARISON.md)
- 开发规则（第一条：快速、短小精悍）：[docs/DEV_RULES.md](docs/DEV_RULES.md)，函数索引：[docs/FUNCTION_INDEX.md](docs/FUNCTION_INDEX.md)
- 构建、测试、打包和体积数据：[docs/BUILD.md](docs/BUILD.md)
- 第三方许可证：[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)

下载包（在 dist/ 目录，0.7.1）：Windows x64 免安装 zip 15.65 MB（解压后 35.9 MB），Linux x86-64 tar.xz 16.63 MB；插件包另外下载：OCR 4.2 MB、Office 0.11 MB、XFA 0.11 MB（排版引擎 13.2 MB）、数字签名 0.019 MB（Windows 大小；受保护印章需要 0.7 的数字签名插件）。全部免安装，不写注册表（设置保存在用户配置目录的 INI 文件里）。Windows 包是在 Linux 上交叉编译的，已在 Wine 里测试，还没在真正的 Windows 上运行过。

快速构建（Linux）：

```bash
scripts/fetch-pdfium.sh && cmake -S . -B build -G Ninja && cmake --build build && (cd build && ctest)
./build/EasyPdfEditor
```

Windows 版的交叉编译：`scripts/cross-build-windows.sh`，详见 docs/BUILD.md。

## 许可证

EasyPdf Editor 以 GPL-3.0 发布，全文见 [LICENSE](LICENSE)。用到的第三方组件和它们的许可证见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
