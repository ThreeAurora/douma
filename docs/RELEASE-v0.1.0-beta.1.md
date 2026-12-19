# 豆码 v0.1.0-beta.1 测试版发布说明

本版本为豆码（Douma）首个公开预发布测试版（Pre-release），面向 **Windows x64** 与 **Android ARM64**，默认内置简单鹤音形码表。豆码为社区项目，非字节跳动官方出品，版本号与豆包官方输入法独立编号。

## 发布附件说明

本次 Release 共包含以下 5 个文件（其中 4 个发布产物均列于 `SHA256SUMS.txt`，不含 Android 免 Root 整合包）：

| 文件名 | 平台 | 说明 |
|---|---|---|
| `Douma.exe` | Windows x64 | 单文件托盘程序（内嵌 hook DLL、默认简单鹤码表与管理员权限清单），适合**已安装豆包输入法 `1.2.0.15`** 的用户直接运行 |
| `DoubaoIME_Douma_Installer_1.2.0.15.exe` | Windows x64 | Windows 整合安装器（基于豆包输入法 `1.2.0.15` 安装包嵌入 `Douma.exe`，安装后自动配置自启并支持随卸载清理；因重打包已移除官方数字签名，运行前请核对校验值） |
| `Douma-android-arm64.apk` | Android ARM64 | 独立模块（适配豆包输入法 `1.5.10`），依赖 LSPosed / NPatch 等兼容模块环境，不能单独启用为系统输入法。APK 已内置引擎、状态自检页和默认码表，无需另装 `.so` |
| `libdouma_android.so` | Android ARM64 | 原生引擎独立动态库产物（已打包在 `Douma-android-arm64.apk` 内，常规安装无需单独下载，供高级排障或对照校验使用） |
| `SHA256SUMS.txt` | 通用 | 上述 4 个发布文件的 SHA-256 校验清单（可使用 `sha256sum -c SHA256SUMS.txt` 校验完整性） |

## 安装前须知与签名校验

- **先备份个人词库与配置**：
  - Windows：`%LOCALAPPDATA%\Douma\data\`
  - Android：`/data/data/com.bytedance.android.doubaoime/files/douma/` 或免 Root 目录 `Android/data/com.bytedance.android.doubaoime/files/douma/`
- **版本适配范围**：当前版本仅适配 **Windows 豆包输入法 `1.2.0.15`** 与 **Android 豆包输入法 `1.5.10`**，非匹配版本不会强制挂接。
- **Android 签名与覆盖安装**：旧 CI 测试签名的构建包与正式签名的独立模块无法直接覆盖安装。若安装时提示签名冲突，请先确认包名（`com.douma.android`）及来源后再卸载旧模块，避免误删豆包输入法本体或其数据。
- **Android 独立模块证书指纹**：独立模块采用专用正式签名密钥（与其他产物签名隔离），正式发布证书 SHA-256 指纹为：
  `2f356a9b2468cadd1860c30f9d3336abc646d29fe9ba0fb08a7f6404e80363de`
  文件哈希会随版本变化（请以 `SHA256SUMS.txt` 为准），证书指纹用于核对独立模块的发布者身份。

## 测试反馈

欢迎提交测试反馈。请在报告问题时附带：

- 操作系统版本、设备型号、豆包输入法版本、豆码版本（`v0.1.0-beta.1`）、当前输入模式及复现步骤。
- Android 状态页自检仅覆盖内置码表与引擎加载；实际输入请重点测试翻页、选词、五码辅码与退格、切换输入框、中英文 / 手写 / 语音切换以及配置文件热重载。
- 提交日志或截图前，请先移除其中的私人输入内容。
