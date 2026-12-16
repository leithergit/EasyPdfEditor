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
