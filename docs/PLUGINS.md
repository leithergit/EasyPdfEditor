# 插件

可选功能做成独立插件：`<程序目录>/plugins/<id>/`，用到时才加载，不装也不影响其他功能。
接口见 `src/plugin/easypdf_plugin.h`。

## 数字签名插件

目录：`plugins/sign/`，库名 `easypdf-sign.dll`（Windows）/ `libeasypdf-sign.so`（Linux）。
缺少插件时，签名和验签界面只提示一句：把 `plugins/sign` 文件夹复制到程序所在目录。

### 后端选择

| 方案 | 插件体积 | 许可证 | PFX/P12 | 智能卡/UKey | CMS 签名/验签 | 结论 |
|---|---|---|---|---|---|---|
| Windows CryptoAPI/CNG（系统自带） | **约 39 KB**（只有胶水代码，0.7） | 系统组件 | `PFXImportCertStore`，密钥只在内存（Win8+） | 证书存储 “MY” + 厂商 minidriver/CSP，PIN 由系统弹窗 | `CryptMsg*`，信任链用 `CertGetCertificateChain` | **Windows 采用** |
| Mbed TLS 3.6 LTS（静态编入） | **约 240 KB**（裁剪配置，只依赖 libc，0.7） | Apache-2.0 | 自写 PKCS#12 解析（AES/3DES/RC2，含 openssl -legacy 生成的文件） | 需另做 PKCS#11（见下） | 自写 CMS 编码，Mbed TLS 做 RSA/ECDSA/哈希 | **Linux/macOS 采用** |
| OpenSSL libcrypto 3 | 约 5.3 MB | Apache-2.0 | 自带 | 需 engine/provider | 自带 | 太大，不用 |
| GnuTLS（系统库） | 0（Linux 包已随 qpdf 带上约 7 MB） | LGPL-2.1+ | 自带 | p11-kit | 自带 | 依赖发行版、开发头文件不一定有，耦合脆弱，不用 |

取 Mbed TLS 源码：`scripts/fetch-mbedtls.sh`（放到 `third_party/mbedtls`，找不到时插件跳过不编译）。

### 签名格式

- `/Filter /Adobe.PPKLite /SubFilter /adbe.pkcs7.detached`，CMS SignedData，SHA-256，
  签名属性：contentType、messageDigest、signingTime、ESS signingCertificateV2；RSA（PKCS#1 v1.5）或 ECDSA。
- 增量更新追加在原文件末尾（原字节不动，已有签名保持有效）；交叉引用格式跟随原文件
  （传统 xref 表或 xref 流，对象流、线性化、已有增量更新的文件都可以）。
- 验签：ByteRange 必须是 `[0 a b c]` 且空隙正好是 `/Contents`；签名字典必须在被签修订内；
  之后的修订逐对象比较，只允许追加签名（签名域、控件、AcroForm 字段），其余修改判为“签名后被修改”。
- 加密文档直接拒绝（先移除密码再签）。

### 受保护图章用的密钥函数（0.7，ABI 2）

| 函数 | Windows（CryptoAPI/CNG） | Linux/macOS（Mbed TLS） |
|---|---|---|
| `certDer` | 证书存储（certId = SHA-1 指纹）或 .pfx（内存导入，用完即删） | 只支持 .pfx（PKCS#11 还没有） |
| `encryptTo` | `CryptImportPublicKeyInfoEx2` + `BCryptEncrypt`，OAEP SHA-256 | `mbedtls_rsa_rsaes_oaep_encrypt`，OAEP SHA-256 |
| `decrypt` | `CryptAcquireCertificatePrivateKey`（只用 CNG 密钥）+ `NCryptDecrypt`；TPM/智能卡的 PIN、Windows Hello 由系统弹窗；老式 CSP 做不了 OAEP-SHA-256，给出明确错误 | 只支持 .pfx 私钥 |
| `verifyWith` | `CryptMsg*`，签名者必须正是钉住的证书（逐字节比较），不查信任链 | 同左，复用验签的 CMS 解析 |
| `createKey` | TPM（Microsoft Platform Crypto Provider，每次使用要 PIN/Hello）或软件 KSP（不可导出）；RSA-2048 + 10 年自签证书（文档签名 + 密钥加密），放进 CURRENT_USER\MY | 不提供（NULL）：没有 TPM 库，又不能安装 |

- 两个平台的 OAEP 参数相同（SHA-256，MGF1-SHA-256，空 label），一边加密的另一边能解；已用 OpenSSL 交叉验证 Mbed TLS 一侧。
- 只支持 RSA 证书；EC 证书报“RSA only”。
- `verifyWith` 通过时 `certTrusted = 1`（钉住的证书本身就是信任锚）；只接受分离式、SHA-256/384/512 的签名（SHA-1 摘要和 adbe.pkcs7.sha1 式内容一律拒绝）。
- 解出的秘密放在 `EpBuffer` 里，`freeBuffer` 先清零再释放。
- Wine 9 的 bcrypt 没有 RSA-OAEP，`CertCreateSelfSignCertificate` 也不接受 CNG 密钥：在 Wine 里这几项只能测到“干净地报错”，
  加解密往返、`createKey`、TPM 都要在真 Windows 上验证（`EASYPDF_TEST_TPM=1` 时测试会建 TPM 密钥，会弹 PIN 窗口）。

### 暂未做

- Linux/macOS 的 PKCS#11（智能卡/UKey）：目前只有接口占位，计划用 dlopen 加载 p11-kit-proxy 或
  `EASYPDF_PKCS11_MODULE` 指定的模块；Windows 的智能卡走系统证书存储，已可用。
- DocMDP（认证签名）、RFC 3161 时间戳、PAdES（ETSI.CAdES.detached）、吊销检查（CRL/OCSP）、LTV。
- 验签不联网，信任根：Windows 用系统证书存储；Linux 用系统 CA 包（`/etc/ssl/certs/ca-certificates.crt` 等）。
  测试可用环境变量 `EASYPDF_SIGN_TRUST=<PEM 文件>` 追加信任根。

### Wine 下的情况（Windows 插件）

Wine 9 的 crypt32 能完成 RSA 的 PFX 导入、签名、验签和信任链；以下靠插件自身兼容：
`PFXVerifyPassword` 是空实现（改为直接导入判断）、内存密钥取不到（改为临时密钥容器，用完删除）、
密钥规格记错（自动探测）、验签不比对 messageDigest（插件自己比对）。
Wine 不支持从 PFX 导入 EC 密钥，也没有证书存储里的智能卡；这两项需在真 Windows 上验证。

## OCR 插件

把扫描页变成可搜索、可复制文字的 PDF（页面外观不变，加一层看不见的文字），也可以只识别成文本。
文件夹 `plugins/ocr/`：`easypdf-ocr.dll` / `libeasypdf-ocr.so` + `det.param det.bin rec.param rec.bin keys.txt`。

### 选型（2026-12-16 实测）

测试集：`tools/ocr-bench/make_testset.py` 生成的 A4 页，中文 691 字 / 英文 818 字，300 dpi、150 dpi、
扫描效果（旋转 0.8°、模糊、噪点、JPEG 60）、9 磅小字、更差的扫描（200 dpi、旋转 1.5°、JPEG 40），
再加一页中英混排。字错率 CER = 编辑距离 / 字数，不计空白。速度是一页的识别时间，单核（taskset），
机器同时有别的编译在跑，数字偏慢。ONNX Runtime 几行是用 Python + OpenCV 写的参考流程，
只用来比较模型（检测图长边 1600 像素），时间不能和 C++ 直接比。混排页的错误主要是中英文之间的空格和
全角/半角标点。

| 方案 | 引擎 + 中英模型 | 中文 CER | 英文 CER | 混排 CER | 中文页 | 英文页 |
|---|---|---|---|---|---|---|
| Tesseract 5.5.1 + tessdata_fast（chi_sim+eng） | 2.5 + 6.6 MB | 0.29–1.45 % | 0–1.71 % | 2.37 % | 2.1–2.7 s | 0.4–0.8 s |
| PP-OCRv4 mobile（ONNX Runtime 参考实现） | ORT 35 MB + 15.6 MB | 0–0.14 %（全部页） | | | 2.7–6 s（全部页） | |
| PP-OCRv5 mobile（ONNX Runtime 参考实现） | ORT 35 MB + 21.4 MB | 0–0.12 %（全部页） | | | 3.2–5.1 s（全部页） | |
| PP-OCRv6 tiny（ONNX Runtime 参考实现） | ORT 35 MB + 6.2 MB | 0–0.14 %（全部页） | | | 0.7–1.0 s（全部页） | |
| **PP-OCRv6 tiny + ncnn（采用）** | **2.6 + 3.1 MB** | **0 %** | **0–0.49 %** | **1.42 %** | **1.2–1.5 s** | **0.9–1.1 s** |

4 线程时（默认，最多 4）中文页 0.8–1.0 s、英文页 0.6–1.0 s。加载模型 25 ms。整个 OCR 流程
（渲染 300 dpi + 识别 + 写文字层）一页中文约 1.4 s。

结论：PP-OCRv6 tiny 和更大的 v4、v5 一样准，比 Tesseract 准（中文尤其明显）、中文快一倍、体积小一些；
ONNX Runtime 本身就有 35 MB，不考虑。PP-OCR 模型用 pnnx 转成 ncnn 格式（fp16 存储，3.1 MB），ncnn 静态编译，只留模型
用到的 29 种层，不要 Vulkan、OpenMP、int8、图像辅助函数；x86 保留 SSE2 + AVX + FMA（运行时选），
只留 SSE2 能小 1.4 MB 但慢 1.9 倍。预处理和后处理自己写（DB 文本框 + 最小外接矩形 + 透视取图 +
CTC 解码），没有用 OpenCV。

### 体积

| 平台 | 插件文件夹 | 压缩后 | 整个包（含插件） |
|---|---|---|---|
| Linux x86-64 | 5.7 MB（.so 2.56 MB + 模型 3.13 MB） | tar.xz 3.7 MB | tar.xz 20 MB |
| Windows x64 | 6.0 MB（dll 2.91 MB，静态链接 GCC 运行库） | zip 4.2 MB | zip 26.8 MB |

### 三档模型（0.7.8）

OCR 插件自带 tiny；small、medium 是各自单独下载的模型包（`plugins/ocr-small`、`plugins/ocr-medium`，
只有模型文件），由同一个插件读取，在 OCR 窗口的“模型”里选。默认下载和主程序不变大：small、medium
多用的两种层（LayerNorm、自注意力）写在插件里（约 100 行），没有打开 ncnn 自带的（DLL 会大 80 KB），
插件 DLL 只大 8 KB，识别结果与 ncnn 自带层一字不差。模型包由 `plugins/ocr/make-models.sh <工作目录> small`
生成，CMake 加 `-DEASYPDF_OCR_MODEL_PACKS=<目录>` 后打包脚本会多出 `plugin-ocr-small` 包。
读模型包要 1.1 版以上的 OCR 插件（0.7.8 起），旧插件会报“需要更新”，不会悄悄用回 tiny。medium 包放进发布清单前
要先转换并实测（插件管理窗口只要清单里有就会列出），它可能用到插件里没有的层。

论文数据（PP-OCRv6 论文 arXiv 2606.13108，表 6，识别准确率 %，PaddleOCR 自己的测试集；表 2、表 4；
官网 paddleocr.dev/models 的模型大小和 CPU 速度，4 vCPU、ONNX Runtime）：

| 档 | 印刷中文 | 印刷英文 | 繁体中文 | 手写中文 | 加权平均 | 检测 Hmean | 官网大小 | 官网 CPU 每页 |
|---|---|---|---|---|---|---|---|---|
| tiny | 86.7 | 88.4 | 65.0 | 40.1 | 73.5 | 80.6 | 6.3 MB | 0.22 s |
| small | 90.5 | 93.3 | 77.0 | 57.6 | 81.3 | 84.1 | 30.0 MB | 0.45 s |
| medium | 91.5 | 94.1 | 78.6 | 62.1 | 83.2 | 86.2 | 132.7 MB | 1.83 s |

我们自己的测试（`tools/ocr-bench/make_testset.py`，2026-12-26；ncnn、fp16；时间是一页识别，单核 taskset /
4 核；内存是整个测试进程的峰值，A4 一页）。新加了四页来区分大小模型：很差的 150 dpi 扫描（9 磅、旋转 2°、
模糊、强噪点、JPEG 25）和繁体中文（300 dpi 清晰、200 dpi 扫描）：

| 页 | tiny 字错率 | small 字错率 |
|---|---|---|
| 原有 11 页（清晰、扫描、小字、混排） | 0–1.42 % | 0–0.47 % |
| 中文很差的扫描 | 61.8 % | 17.1 % |
| 英文很差的扫描 | 80.0 % | 35.6 % |
| 繁体中文 300 dpi | 8.6 % | 0 % |
| 繁体中文扫描 200 dpi | 11.8 % | 0 % |

| 档 | 下载（Windows zip / Linux tar.xz） | 中文页 单核 / 4 核 | 英文页 单核 / 4 核 | 峰值内存 |
|---|---|---|---|---|
| tiny（插件自带） | 4.2 / 3.7 MB（含引擎） | 1.1–1.4 s / 0.57 s | 0.9–1.0 s / 0.46 s | 约 0.55–0.6 GB |
| small | 12.2 / 11.6 MB | 3.8–5.2 s / 1.95 s | 3.1–3.5 s / 1.29 s | 约 1.0–1.1 GB |
| medium | 没有做：下载源（Hugging Face、百度模型服务器）在构建环境里不通 | | | |

结论：清晰的印刷件 tiny 就够了，又快又省内存；质量差的扫描件、小字号、繁体中文、手写字用 small。
medium 按论文只比 small 再准 1–7 个点（手写最多），却大 4 倍、慢 4 倍。转换步骤已经写好（`make-models.sh … medium`，
需要把官方导出的 det.onnx、rec.onnx 放到工作目录）。

### 用法

- 命令行：`easypdf-cli ocr in.pdf out.pdf [--pages 1-3] [--lang zh+en|zh|en] [--dpi 300] [--force] [--model small|medium]`；
  `out` 写成 `-` 或 `*.txt` 时只输出识别的文字。已经有文字的页默认跳过，`--force` 重新识别。
- 界面：`src/app/ocrdialogs.h` 的 `ocrDialog()`（识别并加文字层，可撤销）和 `ocrTextDialog()`（识别成文本，
  可复制、存成 .txt）。没装插件时提示把 `ocr` 文件夹复制到程序旁的 `plugins` 文件夹。
- 核心：`src/core/easypdf/ocr.h`。文字层用 Tesseract 的做法：一个没有字形的 TrueType 字体
  （Type0 / Identity-H，ToUnicode 给出 Unicode），渲染模式 3（不可见），每个词按识别框的位置放，
  用水平缩放（Tz）对齐宽度，所以搜索和选中的高亮落在原来的字上。页面有 /Rotate 时也对。

### 编译

```
plugins/ocr/build-ncnn.sh <ncnn 源码> /opt/ncnn-linux          # Windows: ... /opt/ncnn-win win
plugins/ocr/make-models.sh                                       # 可选：重新生成模型（需要 pip 和 pnnx）
cmake ... -DNCNN_DIR=/opt/ncnn-linux                             # 不给 NCNN_DIR 就不编插件
```

插件生成在 `<build>/plugins/ocr/`，打包脚本会把它作为单独的文件夹放进包里。
调试用环境变量：`EASYPDF_OCR_THREADS`（线程数）、`EASYPDF_OCR_DEBUG`（打印检测耗时）。

### 限制

- 不做版面分析：多栏页面按行从上到下、从左到右排，两栏会混在一行里。
- 只认横排文字。整页转了 90°（从上往下读）能认；转了 180° 或 270° 的页认不出来（没有方向分类模型）。
  竖排中文认不好。
- 词框是水平的矩形，倾斜较大的扫描件上高亮框会比字大一些。
- 语言只有简体中文和英文（模型字典 6904 个字符），其他语言没测过。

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
| LibreOffice（安装版或绿色版） | `soffice --headless --convert-to pdf` | 独立的配置目录 `-env:UserInstallation`（Linux/macOS 为 `~/.cache/easypdf-office`，权限 0700；Windows 为用户临时目录下的 `easypdf-office`；每次转换另建一个只有本用户可读的临时目录），不碰用户自己的配置 |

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

也可直接下载引擎包 `EasyPdfEditor-<版本>-plugin-xfa-engine-windows-x64.zip`（13.2 MB，解压后 32.6 MB）或 `...-linux-x86_64.tar.xz`（10.3 MB），解压到程序目录，和其他插件包一样。引擎包由 `scripts/package-xfa-engine.sh win|linux 包.nupkg` 从同一个 NuGet 包生成，校验与 fetch 脚本相同的 SHA-256。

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
