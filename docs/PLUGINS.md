# 插件

可选功能做成独立插件：`<程序目录>/plugins/<id>/`，用到时才加载，不装也不影响其他功能。
接口见 `src/plugin/easypdf_plugin.h`。

## 数字签名插件

目录：`plugins/sign/`，库名 `easypdf-sign.dll`（Windows）/ `libeasypdf-sign.so`（Linux）。
缺少插件时，签名和验签界面只提示一句：把 `plugins/sign` 文件夹复制到程序所在目录。

### 后端选择

| 方案 | 插件体积 | 许可证 | PFX/P12 | 智能卡/UKey | CMS 签名/验签 | 结论 |
|---|---|---|---|---|---|---|
| Windows CryptoAPI/CNG（系统自带） | **约 28 KB**（只有胶水代码） | 系统组件 | `PFXImportCertStore`，密钥只在内存（Win8+） | 证书存储 “MY” + 厂商 minidriver/CSP，PIN 由系统弹窗 | `CryptMsg*`，信任链用 `CertGetCertificateChain` | **Windows 采用** |
| Mbed TLS 3.6 LTS（静态编入） | **约 199 KB**（裁剪配置，只依赖 libc） | Apache-2.0 | 自写 PKCS#12 解析（AES/3DES/RC2，含 openssl -legacy 生成的文件） | 需另做 PKCS#11（见下） | 自写 CMS 编码，Mbed TLS 做 RSA/ECDSA/哈希 | **Linux/macOS 采用** |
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

### 用法

- 命令行：`easypdf-cli ocr in.pdf out.pdf [--pages 1-3] [--lang zh+en|zh|en] [--dpi 300] [--force]`；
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
