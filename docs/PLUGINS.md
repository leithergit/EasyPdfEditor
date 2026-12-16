# 可选插件

插件是程序旁边 `plugins/<名字>/` 里的一个文件夹（Windows 在 exe 旁，Linux 包在 `bin/plugins/`），
复制进去就能用，删掉就没有这个功能，不用安装。接口见 `src/plugin/easypdf_plugin.h`。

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
