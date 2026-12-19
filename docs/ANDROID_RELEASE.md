# 豆码 Douma · Android 发行方案与交接说明

本文记录豆码（Douma）Android 端的发行方案评估、平台与授权限制、已实施的构建与运行期加固、GitHub Release 接入方式，以及真机人工验收清单。

基准主仓库：`ThreeAurora/douma`（自 `298304c` 起演进）；核心与 Windows 实现保持不变，Android 端继续 100% 共用 `src/core/` C++20 引擎。

---

## 1. 发行方案评估与限制

对照豆包输入法 Android 1.5.10（`versionCode=100510012`）、参考项目 `Ktouls/simplehe-doubao-ime`（已更名 `Ktouls/doubao-ime-toolkit`，GPL-3.0）及 `7723mod/NPatch`（GPL-3.0），评估六种可能路线：

| 方案 | 保留原生候选栏 | 复用 C++ 核心 | 普通用户门槛 | 升级与配置保留 | 合规与平台限制 | 结论 |
|---|---|---|---|---|---|---|
| **A. 独立模块 APK**（`Douma-android-arm64.apk`） | 是 | 是 | 中高（需 LSPosed 或 NPatch Manager） | 固定签名覆盖升级；用户配置存于豆包目录，跨版本保留 | 不含豆包官方 APK，合规风险最低；需核实上游码表授权 | **保留为主线必选产物** |
| **B. NPatch CLI 内嵌整合版 APK**（`DoubaoIME_Douma_1.5.10_arm64.apk`） | 是 | 是 | **低（免 Root、单包安装即用）** | 固定签名同包名覆盖升级；嵌入模块 CRC 变化自动刷新缓存；用户配置保留 | 1) 首次安装须卸载官方签名版；2) 需满足 Android 9+（API 28+）；3) **公开发布整合包须具备豆包 APK 再分发授权并履行 NPatch GPL-3.0 义务**；4) 强绑定 1.5.10 且可能受官方签名校验/应用商店提醒影响 | **已实现构建工具与 CI 接入，默认通过仓库开关门控，授权确认后再开启公开分发** |
| C. 独立第三方 Android 输入法（`InputMethodService`） | **否** | 是 | 低 | 独立升级 | Android 禁止第三方输入法寄生豆包原生引擎与候选栏，等于放弃豆包体验 | **排除**（违背目标 1） |
| D. 无障碍服务 / 悬浮窗叠加 | **否** | 是 | 中 | 独立升级 | 无法读取或改写豆包内部候选栏，国产 ROM 保活与权限门槛高 | **排除**（违背目标 1） |
| E. 写入官方「常用语」数据库 | 是 | **否** | 低 | 随官方同步 | 同码调频破坏固定顺序、有容量与长度限制、污染账号同步、不支持五码辅码与飞键 | **排除** |
| F. NPatch 改包名共存（`-p`） | 是 | 是 | 低 | 独立包名 | 容易触发豆包硬编码包名校验、Provider authority 冲突与账号回调失效 | **不推荐默认启用** |

### 为什么采用「独立模块必发 + 整合版本地可用 / CI 门控」

1. **合规边界清晰**：默认推送 Tag 时只发布独立模块 `Douma-android-arm64.apk` 与 `libdouma_android.so`，不会在未获授权时自动向 GitHub Release 上传二次打包的豆包官方 APK。
2. **开箱即用路径完备**：一旦获得相应授权并评估通过 GPL-3.0 合规义务，只需在仓库 Variables 中设置 `DOUMA_ENABLE_ANDROID_INTEGRATED=true` 并配置整合版独立签名密钥，现有 Release 流水线即自动产出并校验 `DoubaoIME_Douma_1.5.10_arm64.apk`。个人或内测阶段也可直接运行 `tools/build_android_integrated.sh` 本地生成。
3. **独立模块签名隔离**。模块使用专用密钥，发布时校验证书 SHA-256 指纹，其他产物不得复用。

---

## 2. 本轮已修复的关键发行与运行问题

审查基准提交 `298304c` 的 CI 产物（`Douma-android-arm64.apk` 与 `libdouma_android.so`）后，确认并修复以下阻断与隐患：

1. **修复 Android 11+ 无法安装的阻断缺陷（`resources.arsc` 被压缩）**
   - 原 `build_apk.sh` 使用 `zip -r` 将 `resources.arsc` 按 DEFLATE 压缩，而 `targetSdkVersion=34`。Android 11+（API 30+）会直接报 `INSTALL_PARSE_FAILED_RESOURCES_ARSC_COMPRESSED` 拒绝安装。
   - 现改为 `resources.arsc` 与 `lib/arm64-v8a/libdouma_android.so` 均以 `zip -0`（`ZIP_STORED`）打包，并执行 4 字节 / 16 KiB 对齐。
2. **补齐 Android 15+ 16 KiB 页大小兼容与 `.so` 瘦身**
   - 原 `libdouma_android.so` 的 ELF `PT_LOAD` 对齐为 `0x1000`（4 KiB）且携带未裁剪调试信息（约 4.45 MB）。
   - 现于 `CMakeLists.txt`（仅限 `if(ANDROID)` 目标 `douma_android`）添加 `-Wl,-z,max-page-size=16384`，在 `build_apk.sh` 启用 `-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON`、`llvm-strip --strip-unneeded` 及 `zipalign -P 16 4`（老版 build-tools 自动回退 `-p 4`）。
3. **新增自动化 APK 校验器（`tools/verify_android_apk.py`）**
   - 类似 Windows 的 `tools/verify_win_exe.py`，在 CI 阶段强制校验：二进制 `AndroidManifest.xml`、`resources.arsc` 未压缩且 4 字节对齐、`libdouma_android.so` 未压缩且满足 16 KiB ELF + APK 对齐、`classes.dex` 与 `assets/xposed_init`、内置码表存在性、APK Signature Scheme v2/v3 签名块；整合版模式还会验证 `assets/npatch/config.json`（`useManager=false`、`originalSignature`）、`assets/npatch/loader.bin` 并递归校验内嵌的 `Douma-android-arm64.apk`。
4. **修复 `DoumaCore` 重复加载崩溃并增强跨框架加载**
   - 原 `DoumaCore` 在 `static` 代码块中无条件调用 `System.loadLibrary("douma_android")`，即使 `DoumaXposedEntry` 已通过 `System.load(modulePath + "!/...")` 加载成功，构造 `DoumaCore` 时仍可能触发 `UnsatisfiedLinkError`。
   - 现统一由 `DoumaCore.loadNativeLibrary(modulePath, dataDir)` 按「`System.loadLibrary` → `APK!/lib/...` 直接映射 → 解压至宿主 `code_cache/douma-native/`」三级回退并标记已加载；内置码表同步增加 `ClassLoader.getResourceAsStream` 回退，全面兼容 LSPosed、NPatch 本地模式与 NPatch 内嵌整合模式。
5. **加固豆包 1.5.8–1.5.10 Hook 稳定性与全提交链路**
   - 增加 `ARG_MODE` 过滤，对拼音 26 键（`0`）、拼音九键（`1`）、双拼（`3`）、五笔（`6`）启用码表混排，跳过英文 26 键（`2`）、手写（`4`）与笔画（`5`），同时保留显示快照供 2/3 覆盖键在纯豆包与英文模式下使用。
   - 补齐 1.5.8+ 主上屏路径 `KeyboardJni.executeCommit` 与空格路径 `commitForSpace` / `commitForSpaceDoubleClick` / `DoFunctionKey`；同步改写 `DoCommit`/`executeCommit` 的 `originText`（`args[3]`），防止带偏豆包自学习。
   - 为快打场景加入 `setComposingText` 100ms 新鲜度保护与 `isAsrInput` 滞留校验，避免快照滞后或语音结束后的误替换；支持标点自动上屏首选对齐，并保护键盘右下角回车提交原始字母。
   - 普通候选点击（`kind == 0`）改为页 0 `Down + Up` 安全重放（带 11/12 参兼容与 `executeCommit` 模板兜底），规避 1.5.10 注入格或分页格落入预编辑/点不动的问题；加入长句**分段选词态**检测，避免长句尾段错位。
   - 补齐 `ImeService` 生命周期、`updateComposition("", "")`、切键盘/板式变更、上滑清空与更多候选面板等状态清理 Hook，杜绝残留。
   - 修复 `args[ARG_OFFSETS]` 数组长度为 `count + 1`，并为自定义候选借用普通词 `type` 种子（优先 `1`）及有效显示位次 ID。
6. **新增触屏快捷候选覆盖键「2 / 3」（`DoumaOverlayController`）与豆包「关于」页开关卡片（`DoumaAboutUi`）**
   - 默认关闭；在豆包输入法 **设置 → 关于**（跨 `:Setting` 与主进程）即可开启并切换 **左2右3 / 左3右2** 布局，偏好独立存于 `files/douma/android_ui.properties`（与未来跨端词库/方案配置解耦）。
   - 覆盖键适配豆包 26 键三种底排布局与拼音九键、支持键盘高度线性缩放、跟随深浅色皮肤与齐黑字体，复用 `KeyboardJni.PlayKeyClick` 声音与震动反馈；在切换键盘、展开更多候选、打开 `ToolboxKeyboardView` 工具箱或提交后自动隐藏。
7. **新增 Android 专属兼容优化（`DoumaCompatHooks`）与状态自检页（`DoumaStatusActivity`）**
   - 默认开启 MIUI / HyperOS `TypefaceHelper` 回退字体缓存，消除部分机型键盘滑动与打字掉帧；提供可选的「短信验证码登录兜底」开关（默认关闭，便于 NPatch 重签名整合版绕过一键登录签名校验）。
   - 独立模块状态自检页支持桌面图标及 LSPosed / NPatch 设置入口，实时展示模块版本、加载 `libdouma_android.so` 运行 `aniw` 自检，并检测本机豆包输入法版本。

---

## 3. 升级、卸载与配置保留策略

### 配置文件位置与热重载

基础码表按以下顺序查找，使用第一份 `code_table.txt` 及其同目录的方案和辅助码。

1. **应用外部目录** `Android/data/com.bytedance.android.doubaoime/files/douma/`
2. **宿主私有目录** `/data/data/com.bytedance.android.doubaoime/files/douma/`
3. **APK 内置简单鹤** `assets/douma/`。此时仍可单独提供 `scheme.ini`，外部优先。

自定义词条单独查找，外部优先于私有，只加载一份。即使使用私有或内置基础码表，也可只在外部目录放词条文件。设备设置 `config.properties` 仍以私有目录的同名键为准。

支持文件：
- `code_table.txt`（个人码表，支持标准 TSV、手心/百度、搜狗、Rime `.dict.yaml`、空格分隔的词码表和一码多候选 TSV）
- `custom_entries.txt`（按完整编码覆盖基础词条）
- `aux1.tsv`（五码辅助码表）
- `scheme.ini`（方案规则覆盖）
- `config.properties`（运行期开关，示例）：
  ```properties
  enabled=true
  single_char=false
  page_size=24
  ```

基础码表缓存保存在豆包私有目录 `cache/douma/dictionary.bin`，清理缓存后会自动重建。加载日志中 `cacheHit=1` 表示命中，`accepted` 统计展开后的基础词条数。

在候选栏空闲/清空组码时，模块每 5 秒检查一次上述文件的时间戳与大小变化，检测到修改即自动热重载，无需重启手机或强停豆包。

### 升级与卸载路径

- **独立模块版升级**：同一固定发布密钥签名，且 `versionCode` 由 `GITHUB_RUN_NUMBER + 1` 自动递增，直接覆盖安装即可，LSPosed/NPatch 配置与用户码表保留。
- **独立模块版卸载**：直接卸载 `com.douma.android` 并重启豆包输入法，即可无残留恢复原生豆包。
- **整合版首次安装**：因重签名后与官方签名不同，首次安装前需卸载官方豆包输入法。
- **整合版升级**：沿用整合版自身的固定发布密钥签名（与独立模块专用密钥隔离），保留豆包原包名与 `versionCode`（`100510012`），Android 允许同签名同 `versionCode` 覆盖安装；NPatch 通过内嵌模块 APK 的 ZIP CRC 自动刷新模块缓存，私有目录与外部目录中的用户配置均保留。
- **整合版卸载**：直接系统卸载豆包输入法即可恢复纯净状态；卸载会清除应用私有及应用外部目录，如需跨卸载保留个人词库，请提前将 `Android/data/com.bytedance.android.doubaoime/files/douma/` 复制备份至 `Download/` 等公共目录。

---

## 4. 构建命令与 Release 体系配置

### 本地构建整合版（个人/内测）

```sh
# 1. 先产出独立模块 APK（需配置 ANDROID_SDK_ROOT、ANDROID_NDK_HOME、DOUMA_DATA_DIR）
bash platforms/android/build_apk.sh dist/android-arm64

# 2. 将模块嵌入官方豆包 1.5.10 APK（自动下载并校验 NPatch v1.1.0 SHA-256）
bash tools/build_android_integrated.sh \
  --base /path/to/doubaoime_v1.5.10_100510012_official_arm64_release.apk \
  --module dist/android-arm64/Douma-android-arm64.apk \
  --require-data --require-16k \
  --output dist/android-arm64/DoubaoIME_Douma_1.5.10_arm64.apk
```

### 生成并配置固定发布密钥（切勿提交到 Git）

```sh
keytool -genkeypair -v \
  -keystore douma-release.jks -storetype PKCS12 \
  -alias douma -keyalg RSA -keysize 2048 -validity 10000 \
  -dname "CN=Douma,OU=Android,O=Douma,L=NA,ST=NA,C=CN"

base64 -w 0 douma-release.jks
```

在 GitHub 仓库 `Settings -> Secrets and variables -> Actions` 配置：

| 类型 | 名称 | 必填 | 用途 |
|---|---|---|---|
| **Secret** | `DOUMA_MODULE_KEYSTORE_BASE64` | 正式发布必填 | 独立模块专用发布密钥库的 Base64 编码（妥善离线备份原文件） |
| **Secret** | `DOUMA_MODULE_KS_PASS` | 正式发布必填 | 密钥库密码 |
| **Secret** | `DOUMA_MODULE_KEY_PASS` | 可选 | 私钥密码（未设时默认与 `DOUMA_MODULE_KS_PASS` 相同） |
| **Variable** | `DOUMA_MODULE_KEY_ALIAS` | 可选 | 密钥别名（未设时默认为 `douma`） |
| **Variable** | `DOUMA_ENABLE_ANDROID_INTEGRATED` | 可选（默认关闭） | 设为 `true` 后，CI 与 Release 才构建并发布整合版 `DoubaoIME_Douma_1.5.10_arm64.apk`（**仅在确认授权与 GPL-3.0 合规后开启**；需另行配置整合版专用 `DOUMA_ANDROID_KEYSTORE_BASE64` / `DOUMA_ANDROID_KS_PASS` 及可选 `DOUMA_ANDROID_KEY_PASS` / `DOUMA_ANDROID_KEY_ALIAS`，不得复用独立模块密钥） |
| **Variable** | `DOUMA_NPATCH_SIGBYPASS_LEVEL` | 可选（默认 `1`） | NPatch 签名绕过等级（`0`–`4`；默认 `1` 体积约 182 MB，若真机触发原生文件签名校验可调为 `2`） |

已有 Release 机制完整保留：
- 仅 `v*` Tag 推送触发正式签名与 Release 创建（含 `-` 后缀自动标为 `prerelease`）。
- `tools/android_manifest.py` 自动从 Tag 提取 `versionName` 并按 `GITHUB_RUN_NUMBER + 1` 生成递增 `versionCode`。
- `SHA256SUMS.txt` 统一覆盖全部发布的 Windows 与 Android 产物（启用整合版时自动纳入 `DoubaoIME_Douma_1.5.10_arm64.apk`）。
- 可通过 `Actions -> Build and Release -> Run workflow` 勾选 `build_android_integrated` 单独试跑测试签名整合包，不会触发正式 Release。

---

## 5. 真机人工验收清单

在创建首个正式 Release 前，建议在至少一台 Android 11–14 设备及一台 Android 15/16（建议含 16 KiB 页）设备完成以下实测：

1. **安装与基础校验**
   - [ ] Android 11+ 设备直接安装 `Douma-android-arm64.apk`，确认无 `INSTALL_PARSE_FAILED_RESOURCES_ARSC_COMPRESSED` 报错。
   - [ ] 打开「豆码 Douma」状态页，确认显示正确 `versionName`/`versionCode`、`libdouma_android.so` 加载正常、`aniw` 自检首屏正常、能准确识别本机豆包输入法版本。
   - [ ] Android 15/16 设备确认加载 `libdouma_android.so` 无 16 KiB 页对齐告警或崩溃。
2. **LSPosed（Root）模式验收**
   - [ ] LSPosed 启用模块并勾选 `com.bytedance.android.doubaoime`，重启豆包输入法。
   - [ ] 切换到小鹤双拼，依次测试：`aniw`（原生第 1、`案` 第 2、① 消失）、`ofyu`（① 保留首位，后排 ⑥–⑩ 点击正常上屏）、`uiui` → `uiuic` → 退格（五码辅码筛选与退格恢复）、`xo`（两码飞键）、点击候选/空格/标点上屏与显示一致、长句分段选词尾段不错位。
   - [ ] 打开豆包「设置 → 关于」，验证出现「快捷候选键 2 / 3」与「豆码 Android 兼容优化」卡片；开启 2/3 覆盖键并切换「左2右3 / 左3右2」，在 26 键、双拼、九键、英文 26 键下测试点选第 2 / 第 3 候选，并在展开更多候选、打开工具箱菜单、切手写/符号/数字键盘时确认自动隐藏。
   - [ ] 切换至英文 26 键、手写、笔画及语音输入，确认原生行为不受干扰。
3. **NPatch 整合版（免 Root）验收**
   - [ ] 卸载官方签名豆包后安装 `DoubaoIME_Douma_1.5.10_arm64.apk`，确认可正常启动、系统启用为输入法、打字、云联想与上述用例均正常；若发生闪退或签名校验拦截，测试将 `DOUMA_NPATCH_SIGBYPASS_LEVEL` 调整为 `2` 后复测。
   - [ ] 重复用同一固定密钥构建的新版本整合包覆盖安装，确认无需卸载且输入法设置与 `files/douma/` 配置完整保留。
4. **配置热重载与卸载恢复**
   - [ ] 在 `Android/data/com.bytedance.android.doubaoime/files/douma/config.properties` 写入 `single_char=true` 或 `enabled=false`，等待 5 秒后清空输入测试生效。
   - [ ] 放入自定义 `code_table.txt` 验证覆盖生效；删除后验证自动回退内置简单鹤码表。
   - [ ] 卸载独立模块（或卸载整合版后重装官方豆包），确认设备恢复纯净原生输入法。
5. **Release 首签与升级闭环**
   - [ ] 配置 GitHub Secrets 后先推一个 Beta 标签（如 `v0.1.0-beta.1`）确认签名指纹、校验和与预发布标记正确。
   - [ ] 再推一个更高标签验证同签名覆盖升级无签名冲突。
