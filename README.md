# 豆码 · Douma

**豆包输入法的跨平台自定义码表挂接：Windows + Android，共用一套 C++20 核心。**

在豆包输入法里正常打字，个人码表（默认简单鹤音形）的候选会直接出现在豆包自己的候选栏中，与豆包原生候选、整句、联想、调频共存。电脑上是一个单文件托盘程序（注入 `ImeService`），手机上是 LSPosed / NPatch 模块。

> 非字节跳动官方项目。通过挂接豆包输入法进程实现，非公开接口，仅用于学习与个人使用。

[开发路线图](ROADMAP.md) · [豆包官方双端对照与豆码协作分工](docs/PLATFORMS.md) · [首个 Beta 发布说明](docs/RELEASE-v0.1.0-beta.1.md)

## 两个平台

| | Windows | Android |
|---|---|---|
| 宿主 | `Douma.exe` 单文件托盘（内嵌 hook DLL、码表资源、UAC 清单）；另有控制台版 `DoumaHost.exe` | 独立 Xposed / LSPosed / NPatch 模块 `Douma-android-arm64.apk`（含 `libdouma_android.so`、内置简单鹤码表与状态自检页）；另提供基于 NPatch CLI 的整合版构建脚本与受控 CI 流水线 |
| 适配版本 | 豆包输入法 **1.2.0.15**（PE `timestamp 0x6b24ed48`、`SizeOfImage 0x027b8000` 精确匹配，不匹配时安全跳过） | 豆包输入法 **1.5.10** 的 `KeyboardJni` / `InputConnectionWrapper` 布局 |
| 挂接方式 | 把 `douma_service_hook.dll` 注入 `ImeService.exe`，在 `Engine::UpdateResult` 返回前向 `ranked_result` 插入码表候选 | Hook `KeyboardJni.notifyCandidateBarSnapshot`（改写候选数组及按下标对应的元数据数组）、`onCandidateBarItemButtonUp`、`onFunctionKeyUp`、`DoCommit`、`InputConnectionWrapper.commitText` |
| 交互 | 托盘菜单：启用/暂停、仅挂接单字、全拼简句模式、开机自启（计划任务）、方案与个人词库、重新加载码表、打开码表目录、退出（安全卸载） | 点击候选 / 空格 / 提交时把显示槽位映射回原生下标，或把自定义文字替换进 `DoCommit` / `commitText` |
| 词库 | `%LOCALAPPDATA%\Douma\data\` 下 `code_table.txt`、`custom_entries.txt`、`aux1.tsv`、`scheme.ini`（已存在则不覆盖，可手改） | 优先外部目录 `Android/data/com.bytedance.android.doubaoime/files/douma/`，其次私有目录 `/data/data/com.bytedance.android.doubaoime/files/douma/`（支持 `code_table.txt`、`custom_entries.txt`、`aux1.tsv`、`scheme.ini`、`config.properties` 自动热重载）；均无则回退 APK 内置 `assets/douma/` |

## 跨平台方案目录

Windows 从托盘打开「方案与个人词库」，Android 从豆包「设置 → 关于 → 豆码 · 方案与个人词库」进入。
导入时填写新方案名，普通码表可选通用或简单鹤，预览显示基础词条数和跳过行数。同名方案不会被覆盖。
导出为 `.douma` 文件，包含基础码表、辅助码、方案规则和个人词条，不含设备设置和缓存。另一端可用新方案名导入，文件上限 128 MiB。
新方案保存在数据目录的 `profiles/p-方案名/`，Android 使用豆包私有目录。`active.txt` 记录当前方案名，切回「默认目录」后恢复原来的文件优先级。
归档将非当前方案移到 `archive/` 并保留文件。建议先导出备份，恢复时重新导入。
个人词条每行一条，`vgrf=2,中国人` 插入或移动到第 2 位，`vgrf=1,中国人` 置顶，`-vgrf 中国人` 屏蔽该码下的词条。
先应用整组覆盖，再按行执行插入和屏蔽，超出当前长度的位次追加到末尾。清空编辑框并保存可恢复基础码表。

将[示例目录](examples/profile/)中的文件复制到上表的词库目录即可试用。请先备份同名文件。Windows 在托盘点「重新加载码表」，Android 在输入时约每 5 秒后台检查一次文件变化，在两次组码之间切换。输入 `ji` 应看到「𠮷、吉」，输入 `abc` 仍有「保留」。实际位置还受原生候选和单字模式影响。

| 文件 | 作用 |
|---|---|
| `scheme.ini` | 首行写 `preset=jde`（默认简单鹤）、`preset=generic`（通用码表）或 `preset=empty`（忽略基础表，仅使用自定义词条）。兼容键名 `scheme_preset`。其他规则写在预设之后。 |
| `code_table.txt` | 基础码表，格式自动识别，见下文。普通模式至少需要一条有效记录，跳过无效行。 |
| `custom_entries.txt` | 可选。除按位次插入和屏蔽外，原有的「小写编码 词 可选整数权重」仍整组替换相同编码。权重高者在前，同权按文件顺序。 |
| `aux1.tsv` | 可选的辅助码数据。需要辅助码筛选时一并复制。 |

两份词表支持 UTF-8 和**带 BOM** 的 UTF-16LE / BE。配置与辅助码使用 UTF-8。词表编码损坏、未知预设或自定义词条含无效行时，重载保留上一次成功加载的方案。在两端管理界面保存个人词条后自动重载。

默认方案下，Android 按**外部目录 → 私有目录 → APK 内置**的顺序选择基础码表。`scheme.ini` 和 `aux1.tsv` 跟随基础码表。使用内置表时，可在外部或私有目录提供 `scheme.ini`，外部优先。

`custom_entries.txt` 单独查找，先外部、后私有，只使用找到的第一份。只在外部目录放这个文件，就能覆盖私有或内置基础码表。删除它后会恢复私有词条，两处都没有时只用基础表。

跨端迁移只需复制方案文件，Windows 注册表、Android 的 `config.properties` 和 `android_ui.properties` 仍保存各自的设备偏好。

### 原始码表与二进制缓存

`code_table.txt` 可直接导入以下写法。下表的 ⇥ 表示 Tab 键。

| 示例 | 导入结果 |
|---|---|
| `中国 vgrf` | 词在前、字母编码在后，按文件顺序排列 |
| `vgrf⇥中国 中果` | 一个编码对应两个候选，按从左到右的顺序排列 |
| `vgrf⇥中国 中果⇥10` | 作为一个带空格的词条，权重为 10 |

仅在两列 TSV 的候选以空格分隔且各项都以非 ASCII 字符开头时自动拆分。要保留中文正文中的空格，可加第三列权重（例如 0）或使用空格分隔编码与正文。`custom_entries.txt` 不自动拆分候选。

首次加载会生成基础码表缓存。Windows 位于方案目录的 `cache/dictionary.bin`，Android 位于豆包私有目录的 `cache/douma/dictionary.bin`。每次加载仍读取源文件核对内容，命中后直接读取紧凑词条、UTF-8 字符池、短码索引和四码位图，跳过基础表的文本解析、排序与索引构建。修改自定义词条、辅助码或方案规则无需重写基础表缓存。个人词库独立保存修改过的编码组，只为受影响的一至三码前缀生成候选缓存。

缓存内容包含基础词条，无需随方案复制。缓存缺失、版本过旧或损坏时会从原文件重建，目录不可写时仍能使用文本码表。超过 128 MiB 的源文件或缓存、超过 200 万条的基础表不写缓存。不要删除原始词表。

## 共享核心（`douma::core`，C++20 静态库）

- **方案规则**（`Scheme`）：简单鹤音形默认规则——两码起飞的别名映射（如 `xo→xq`）、四码 + 一字母的五码辅助码筛选、四码首位 ① 占位符让位豆包原生首选（`ofyu` 例外）、1–3 码短码最多 3 项、单字模式（只挂单字且原生首选留在首位）、全拼简句桥（双拼按键转全拼串交给豆包整句引擎；首键 `o` 走简拼，只传声母）。
- **词库导入**：普通带权码表（`编码\t词[\t权重]`）、手心 / 百度 `码=位次,词`、搜狗 `码,位次=词`、Rime 词典制表符数据段。
- **候选管线**：`CandidatePipeline::Evaluate` 负责固定窗口插入计划、先过滤再截断；`Engine::Compose` 负责展开分页；`InputSession` 管请求编号、页面 `revision`、翻页、选词、原生快照（等待 / 不可用 / 已确认）与 `yield_native`。
- **性能**：一至三码预计算前三项，四码使用位图定位候选区间，长码复用前四码的区间。见[性能测试](benchmarks/README.md)。

```cpp
#include "core/engine.h"
#include <sstream>
using namespace douma::core;

std::vector<Choice> example() {
    std::istringstream input("aniw\t①\naniw\t案\n");
    CodeTable table;
    if (!table.LoadFromStream(input) || !table.size()) return {};
    Engine engine(std::move(table));
    Query q;
    q.current = {"aniw", {"按我", "安慰"}};
    return engine.Compose(q);  // 按我(0)、案(nullopt)、安慰(1)
}
```

## 目录

- `src/core/`、`src/common/` —— 跨平台核心（不依赖平台 API）
- `platforms/windows/` —— Windows 适配库；`host/` 是托盘、运行时、服务端 hook 与 `doubao_profile.h`（1.2.0.15 档案）；`preview.cpp` 是 DoumaPreview
- `platforms/android/` —— Android 适配库、`douma_jni.cpp`、`java/com/douma/android/`（`DoumaCore`、`DoumaXposedEntry`、`DoumaStatusActivity`）、`build_apk.sh`
- `tools/` —— `tsf_probe.cpp`（TSF 候选探针）、`embed_installer.py`（把 `Douma.exe` 嵌进官方安装器）、`android_manifest.py` / `sign_android_release.sh` / `verify_android_apk.py` / `build_android_integrated.sh`（Android 版本、签名、校验与整合打包）、`re/`（只读 PE 分析脚本）、`replay_windows.cpp`、`verify_win_exe.py` 等
- `tests/` —— core / engine / session / windows adapter / android adapter 五组 CTest，以及 Android 发行脚本单测（`test_android_manifest.py`、`test_verify_android_apk.py`）
- `docs/` —— `HANDOFF.md`（总交接与路线评估）、`ANDROID_RELEASE.md`（Android 发行方案评估、配置保留与验收清单）、`official.md`（官方包实测）、`re-1.2.0.15.md`（1.2.0.15 逆向记录）、`migration.md`（双端迁移）
- `.github/workflows/` —— `core.yml`（Linux/Windows 测试 + Android 编译检查）、`release.yml`（推送 tag 时产出 Windows/Android 产物并发布 Release）

## 构建

需要 CMake 3.16+、支持 C++20 的编译器和标准库（包括 `std::popcount` 和 `starts_with`）。CMake 通过 `douma::core` 传递 C++20 要求。Android 最低 API 仍为 26。

```sh
cmake -S . -B build/host -DCMAKE_BUILD_TYPE=Release
cmake --build build/host --config Release --parallel
ctest --test-dir build/host -C Release --output-on-failure
```

- **Windows 单文件 `Douma.exe`**：需要有 `DOUMA_EMBED_DATA_DIR` 指向含 `code_table.txt`、`aux1.tsv` 的目录（例如 `-DDOUMA_EMBED_DATA_DIR=$PWD/build/win/data`）。CI 的 `release.yml` 会在构建前从上游 `doubao-jde-hook` 的固定提交拉取简单鹤码表。Linux/WSL 下可用 `cmake/zig/windows-x64.cmake` 交叉编译。
- **Android 独立模块 APK**：`platforms/android/build_apk.sh`，需要 `ANDROID_SDK_ROOT`、`ANDROID_NDK_HOME`、`javac`、ninja，产物是 `Douma-android-arm64.apk`（支持 Android 11+ 未压缩 `resources.arsc` 与 Android 15+ 16 KiB 页对齐）和 `libdouma_android.so`，可用 `python3 tools/verify_android_apk.py --mode module` 校验。
- **Android 免 Root 整合版 APK（可选）**：`tools/build_android_integrated.sh`，基于 NPatch CLI `--embed` 将 `Douma-android-arm64.apk` 嵌入官方豆包 `1.5.10` ARM64 APK；详见 `docs/ANDROID_RELEASE.md`。
- 宿主工程也可 `add_subdirectory` 后 `target_link_libraries(host PRIVATE douma::core)`。

## 发布与升级

Android 默认发布独立模块 `Douma-android-arm64.apk`（已包含共享 C++ 引擎、状态自检页和默认简单鹤码表，无需另装 `.so`）及 `libdouma_android.so`。它依赖兼容的模块环境（LSPosed 或 NPatch）和豆包输入法 `1.5.10`，不能单独作为输入法使用。普通分支、PR 和手动构建使用测试签名，无法覆盖安装到正式版或其他测试版。

针对免 Root 普通用户的单包整合方案（通过 NPatch CLI 内嵌模块至豆包 `1.5.10` 生成 `DoubaoIME_Douma_1.5.10_arm64.apk`）已接入 `tools/build_android_integrated.sh` 与 `.github/workflows/release.yml`，但出于豆包官方 APK 再分发授权及 NPatch GPL-3.0 合规前提，**CI 默认关闭**，仅在仓库显式配置 `DOUMA_ENABLE_ANDROID_INTEGRATED=true`（或手动触发 `workflow_dispatch` 试跑）时构建。详细评估、升级卸载与配置保留机制见 [docs/ANDROID_RELEASE.md](docs/ANDROID_RELEASE.md)。

发布前在 GitHub Actions 配置以下仓库设置，妥善备份原始签名文件和密码，不要提交到 Git。

| 设置 | 用途 |
|---|---|
| Secret `DOUMA_MODULE_KEYSTORE_BASE64` | 独立模块专用发布密钥库的 Base64 内容，已有发布版本应沿用原密钥 |
| Secret `DOUMA_MODULE_KS_PASS` | 密钥库密码 |
| Secret `DOUMA_MODULE_KEY_PASS` | 可选，私钥密码默认与密钥库密码相同 |
| Variable `DOUMA_MODULE_KEY_ALIAS` | 可选，别名默认为 `douma` |
| Variable `DOUMA_ENABLE_ANDROID_INTEGRATED` | 可选，设为 `true` 才在 CI 与 Release 中构建并发布整合版 APK（须先确认授权与合规） |
| Variable `DOUMA_NPATCH_SIGBYPASS_LEVEL` | 可选，整合版 NPatch 签名绕过等级（`0`–`4`，默认 `1`） |

仅推送版本标签会执行正式签名和发布。建议限制发布标签的创建权限。标签如 `v0.1.0` 或 `v0.1.0-beta.1`，带后缀的新版本标为预发布。Android 的 versionName 去掉标签前缀 v，versionCode 使用此工作流运行序号加 1，重跑保留原值。若重建工作流导致序号重置，发布前需确保版本号仍高于已发布版本。缺少签名配置将中止发布。

Release 附件中的 `SHA256SUMS.txt` 覆盖两个平台的全部发布文件（默认 4 个；启用 Android 整合版时自动包含 `DoubaoIME_Douma_1.5.10_arm64.apk` 共 5 个）。下载全部附件后可运行 `sha256sum -c SHA256SUMS.txt` 校验。

## 进度

| 阶段 | 状态 |
|---|---|
| 核心引擎 / 会话 / 适配层 | 完成，五组 CTest 全绿（含 ASan/UBSan） |
| Windows 挂接 | 针对 1.2.0.15 实机通过 `aniw` / `ofyu` / `uiui` / `uiuic` / `xo` 验收 |
| Android 模块与发行 | 对接 1.5.10，修复 Android 11+ `resources.arsc` 压缩与 15+ 16 KiB 页对齐、加固 Hook 与三级 `.so` 加载、新增状态自检页与 `verify_android_apk.py`，并接入受控门控的 NPatch 整合版流水线（见 `docs/ANDROID_RELEASE.md`） |
| 方案管理 / 正式签名发布 | 已配置标签发布与校验流程，独立模块签名需在首发时验证，待完成真机首签验收 |

## 已知限制

- 只能挂接精确匹配的豆包版本；版本一变（Windows 1.2.0.15 之后、Android 1.5.10 之后）只能拒绝挂接或重新定位特征。
- Windows 注入 `ImeService.exe` 需要管理员权限（清单 `requireAdministrator`），开机自启走计划任务。
- Windows 端走的是进程内挂接的非公开接口，官方输入法升级可能随时失效。实测表明 1.2.0.15 用受支持的 TSF 接口读不到原生候选栏内容，UI-less 自绘路径只能自绘候选窗，无法往原生栏写候选（见 `docs/HANDOFF.md` 第 4 节）。
- 源码包不含个人码表 / 词库数据；CI 构建时从上游固定提交拉取简单鹤码表。
- 授权状态：上游 `doubao-jde-hook` 没有 LICENSE 文件，`simplehe-doubao-ime` 为 GPL-3.0（本仓库 Android 端仅作参考对照，代码为独立实现）。公开分发前需核实上游授权。

## 来源与致谢

- Windows 上游：[ThreeAurora/doubao-jde-hook](https://github.com/ThreeAurora/doubao-jde-hook)。其中 `25c3c27` 的分层重构（jiabao）是 `src/core` 的起点，后续同步了 `3390d6f`、`8189d58`、`1b4085d` 等修复
- Android 参考：[Ktouls/simplehe-doubao-ime](https://github.com/Ktouls/simplehe-doubao-ime)
- 本仓库把两端合并为统一核心与两层平台适配（豆码 Douma）