# 豆码使用与开发指南

[返回首页](../README.md) · [下载正式版](https://github.com/ThreeAurora/douma/releases) · [添加自定义词条](#添加自定义词条) · [方案与个人词库](#方案与个人词库) · [更换词库](#更换词库) · [构建](#构建) · [发布与升级](#发布与升级)

豆码是社区独立开发的豆包输入法扩展，供个人学习和使用。电脑和手机共用一套码表规则。两端都依赖豆包的非公开接口，升级输入法前请核对版本并备份个人词库。

## 安装豆码

在发布页展开 Assets，按设备选择文件。[豆码 v1.3.3 正式版下载页](https://github.com/ThreeAurora/douma/releases/tag/v1.3.3)

### Windows x64

在[豆包输入法官网](https://ime.doubao.com/pc)选择 **Windows 版**，即可下载官方最新版。豆码 v1.3.3 支持 **1.2.2.16** 和 **1.2.0.15**。[查看实测范围](official.md#windows-12216-常驻版)

1. 退出旧版豆码或豆包简单鹤，以管理员身份启动 `Douma.exe`。右键系统托盘里的豆码图标，查看“已挂接豆包”和实际版本号。
2. 在要打字的窗口切到豆包中文，输入 `jde`，按空格选“简单鹤”。输入 `jd` 后，分号选“见到”，单引号选“觉得”。组码期间按 Tab 翻到下一页。
3. 使用豆包小鹤双拼时保持默认设置。豆包设为全拼、想按小鹤双拼打长句时，在豆码托盘勾选“全拼简句模式”，试打 `nihc` 和 `owjt`。[简句用法](pinyin.md)

4. 中文组码时，输完小写英文再按回车或单独轻按左、右 Shift，即可按原样输入。例如 `github` 按回车后，正文是 `github`，接着可以继续打中文。按错字母可以先退格。若豆包随后切到了英文，再轻按一次 Shift 即可切回中文。

使用默认简单鹤方案时，输入 `s`，前三项“三、时、送”都带角标。按空格选“三”，按数字 2 选“时”，按数字 3 选“送”。豆包原有的同字候选会排到列表末尾，翻到末页时可能再次看到。

**小窗和全屏游戏**　在豆包 Ctrl+G 小窗或游戏聊天框切到豆包中文，输入 `s` 查看一简角标。按 Esc 取消后输入 `pkq`，检查候选栏是否出现“屏”。[实测范围](official.md#v132-windows-小窗和全屏游戏)

**托盘图标恢复**　豆码运行时每 1.5 秒检查一次托盘状态。资源管理器重启后，任务栏恢复就绪时，豆码会重新添加图标。选择“退出（安全卸载）”会停止检查并关闭豆码。已开启“开机自启动”时，下次登录 Windows 会启动豆码。

### 电脑安装包怎么选

- 已安装豆包输入法 **1.2.2.16** 或 **1.2.0.15** 时，以管理员身份运行 `Douma.exe`，在系统托盘中管理豆码。
- 首次安装可选 `DoubaoIME_Douma_Installer_1.2.0.15.exe`，一起安装豆包输入法和豆码。整合安装包由社区重新打包，原厂数字签名已移除，校验值见同一发布页的 `SHA256SUMS.txt`。

当前源码另提供两个 Windows 试用程序。在豆包 1.1.3.7 上，`DoumaPinyin.exe` 可通过快捷键将转换后的拼音交给原输入框，`DoumaPreview.exe` 可在自己的输入框试用个人码表和双拼原码显示。[双拼与简句](pinyin.md)

### Android ARM64

豆码安卓版适配豆包输入法 **1.5.10**，需要 LSPosed 或 NPatch 等模块环境。下载 `Douma-android-arm64.apk`，其中已包含简单鹤码表和 `libdouma_android.so`。使用 LSPosed 时，启用豆码、勾选豆包输入法并重启输入法。

打开豆码可查看模块版本、豆包版本和内置码表自检结果。再到实际输入框试打，确认候选能选中并上屏。安卓专属选项在豆包输入法“设置 → 关于”中。

## 添加自定义词条

给聊天时常用的“马上到”设一个短码。在 `custom_entries.txt` 中单独写一行，编码和正文之间留一个空格。

```text
msd 马上到
```

- **Windows**　右键点击豆码托盘图标，选择“打开码表目录”，用记事本编辑 `custom_entries.txt`。保存后在“方案设置”点“刷新”。
- **Android**　在下表的外部目录中新建或编辑 `custom_entries.txt`，以 UTF-8 保存。豆码在输入时约每 5 秒检查一次文件变化。

重新输入 `msd`，在豆包候选栏选择“马上到”。同一个短码可以写多行，每行对应一个候选。这种写法会替换该编码下的整组候选，想保留的词也要一起写进去。

## 方案与个人词库

### Windows 方案设置

右键点击豆码托盘图标，选择“打开码表目录”。把自己的 `.txt` 码表和可选的 `.tsv` 辅助码直接放进这个文件夹。再打开“方案设置”，点“刷新”。

| 下拉菜单 | 默认显示 | 默认文件 | 选择“无” |
|---|---|---|---|
| 当前方案 | 简单鹤 | `简单鹤.txt` | 关闭主码表候选 |
| 选用辅助码 | 简单鹤辅助码 | `简单鹤辅助码.tsv` | 关闭辅助码筛选 |

下拉菜单显示去掉扩展名的文件名。选择立即生效，重启后继续使用。刷新会重新扫描文件并加载当前选择。右键菜单的“使用帮助”提供按键速查和两个快捷入口。

启动时只补齐缺少的默认文件，已有同名文件沿用原内容。旧版 `code_table.txt` 和 `aux1.tsv` 保留在原处，可以在列表中选用。以前导入的方案以“（旧方案）”标识。`active.txt` 与 `custom_entries.txt` 是保留文件。个人词条随所选主码表所在目录加载。

### Android 方案管理

从豆包的“设置 → 关于 → 豆码 · 方案与个人词库”进入。保存个人词条后会自动重载。

### 调整单个候选

Windows 在 `custom_entries.txt` 中编辑，Android 可在个人词条编辑框中编辑。每行填写一条规则。

| 想做什么 | 写法 |
|---|---|
| 将“中国人”插入或移到第 2 位 | `vgrf=2,中国人` |
| 将“中国人”置顶 | `vgrf=1,中国人` |
| 在这个编码下隐藏“中国人” | `-vgrf 中国人` |

豆码先应用整组覆盖，再按行执行插入、移动和屏蔽。位次超过组内候选数时，词条排在末尾。清空个人词条并保存，可恢复基础码表的候选。

### Android 导入与导出方案

1. 导入普通码表或 `.douma` 文件，填写新方案名。普通码表可选通用或简单鹤。预览会显示基础词条数和跳过的行数。同名方案会保留，换一个名称即可导入。
2. 导出当前方案得到 `.douma` 文件，包含基础码表、辅助码、方案规则和个人词条。设备设置和缓存留在本机。文件上限为 128 MiB。
3. 在另一台设备上用新方案名导入，切换到该方案即可使用。

新方案放在数据目录下的 `profiles/p-方案名/`，Android 使用豆包私有目录。`active.txt` 记录当前方案名。切回“默认目录”后，豆码按下文的顺序加载词库。

归档前先导出一份 `.douma` 文件。归档可将当前使用以外的方案移到 `archive/` 保留文件，恢复时重新导入导出的方案。

## 更换词库

先备份同名文件，再把码表放入对应目录。只想添加几个常用词时，单独放入 `custom_entries.txt` 即可。

| 设备 | 词库目录 |
|---|---|
| Windows | `%LOCALAPPDATA%\Douma\data\`，可从托盘菜单打开 |
| Android 外部目录 | `Android/data/com.bytedance.android.doubaoime/files/douma/` |
| Android 私有目录 | `/data/data/com.bytedance.android.doubaoime/files/douma/` |

1. Windows 可直接放入任意名称的 `.txt` 码表。Android 把自己的基础码表命名为 `code_table.txt`，放入词库目录。使用通用码表时，在同一目录的 `scheme.ini` 首行写 `preset=generic`。
2. 按需复制辅助码和自定义词条。也可直接复制示例中的全部文件试用。[示例码表](../examples/profile/)
3. 在 Windows 托盘打开“方案设置”并点“刷新”，Android 约每 5 秒在后台检查文件变动，在两轮输入之间切换。使用示例时，输入 `ji` 可看到“𠮷、吉”，输入 `abc` 可看到“保留”。候选位置还受原生候选与当前模式影响。

| 文件 | 作用 |
|---|---|
| `scheme.ini` | 首行写 `preset=jde`（默认简单鹤）、`preset=generic`（通用码表）或 `preset=empty`（忽略基础表，仅使用自定义词条）。兼容键名 `scheme_preset`。其他规则写在预设之后。 |
| Windows `简单鹤.txt` 或自选 `.txt`，Android `code_table.txt` | 基础码表，格式自动识别，见下文。普通模式至少需要一条有效记录，跳过无效行。 |
| `custom_entries.txt` | 可选。每行写小写英文字母编码、词、可选整数权重，以空格或制表符分隔。权重高者在前，同权按文件顺序。当前源码也支持按位次插入和按编码屏蔽。移除某组的自定义规则再重载即可恢复基础表的对应词条。 |
| Windows `简单鹤辅助码.tsv` 或自选 `.tsv`，Android `aux1.tsv` | 可选的辅助码数据。需要辅助码筛选时一并复制。 |

两份词表支持 UTF-8 和**带 BOM** 的 UTF-16LE / BE。配置与辅助码使用 UTF-8。词表编码损坏、未知预设或自定义词条含无效行时，重载保留上一次成功加载的方案。

使用默认目录时，Android 按**外部目录 → 私有目录 → APK 内置 `assets/douma/`** 的顺序选择基础码表。`scheme.ini` 和 `aux1.tsv` 跟随基础码表。使用内置表时，可在外部或私有目录提供 `scheme.ini`，外部优先。

`custom_entries.txt` 单独查找，先外部、后私有，只使用找到的第一份。只在外部目录放这个文件，就能覆盖私有或内置基础码表。删除它后会恢复私有词条，两处都没有时只用基础表。

跨端迁移只需复制方案文件，Windows 注册表、Android 的 `config.properties` 和 `android_ui.properties` 仍保存各自的设备偏好。

### 原始码表与二进制缓存

基础码表支持以下写法。下表的 ⇥ 表示 Tab 键。

| 示例 | 导入结果 |
|---|---|
| `中国 vgrf` | 词在前、字母编码在后，按文件顺序排列 |
| `vgrf⇥中国 中果` | 一个编码对应两个候选，按从左到右的顺序排列 |
| `vgrf⇥中国 中果⇥10` | 作为一个带空格的词条，权重为 10 |

仅在两列 TSV 的候选以空格分隔且各项都以非 ASCII 字符开头时自动拆分。要保留中文正文中的空格，可加第三列权重（例如 0）或使用空格分隔编码与正文。`custom_entries.txt` 保持原有单行单词条写法。

首次加载时，豆码会尝试生成基础码表缓存。Windows 位于方案目录的 `cache/dictionary.bin`，Android 位于豆包私有目录的 `cache/douma/dictionary.bin`。每次加载仍读取源文件核对内容，命中后直接读取紧凑词条、UTF-8 字符池、短码索引和四码位图，跳过基础表的文本解析、排序与索引构建。修改自定义词条、辅助码或方案规则时可以复用基础表缓存。个人词库独立保存修改过的编码组，只为受影响的一至三码前缀生成候选缓存。

缓存内容包含基础词条，无需随方案复制。缓存缺失、版本过旧或损坏时会从原文件重建，目录不可写时仍能使用文本码表。超过 128 MiB 的源文件或缓存、超过 200 万条的基础表不写缓存。请保留原始词表。

## 平台实现与兼容范围

| | Windows | Android |
|---|---|---|
| 宿主 | `Douma.exe` 单文件托盘（内嵌 hook DLL、码表资源、UAC 清单）。另可从源码构建控制台版 `DoumaHost.exe` | 独立 Xposed / LSPosed / NPatch 模块 `Douma-android-arm64.apk`（含 `libdouma_android.so`、内置简单鹤码表与状态自检页）。另提供基于 NPatch CLI 的整合版构建脚本与受控 CI 流水线 |
| 适配版本 | 豆包输入法 **1.2.0.15**、**1.2.2.16**（按版本精确匹配，见 [版本表](../platforms/windows/host/doubao_profile.h)） | 豆包输入法 **1.5.10** 的 `KeyboardJni` / `InputConnectionWrapper` 布局 |
| 挂接方式 | 把 `douma_service_hook.dll` 注入 `ImeService.exe`，在 `Engine::UpdateResult` 返回前向 `ranked_result` 插入码表候选 | Hook `KeyboardJni.notifyCandidateBarSnapshot`（改写候选数组及按下标对应的元数据数组）、`onCandidateBarItemButtonUp`、`onFunctionKeyUp`、`DoCommit`、`InputConnectionWrapper.commitText` |
| 交互 | 托盘菜单支持启用/暂停、仅挂接单字、全拼简句模式、开机自启（计划任务）、方案设置、使用帮助、打开码表目录、退出 | 点击候选 / 空格 / 提交时把显示槽位映射回原生下标，或把自定义文字替换进 `DoCommit` / `commitText` |

Windows 托盘程序首次运行时释放内置码表和辅助码，保留目录中已有的同名词表。Android 的 `config.properties` 支持 `enabled` 和 `single_char`，可设为 `true` 或 `false`，输入时会自动重载。

## 共享核心（`douma::core`，C++20 静态库）

- **方案规则**　`Scheme` 默认使用简单鹤音形。从两码起支持别名映射（如 `xo → xq`）。四码后加一个字母可按辅助码筛选双字词。四码首项 ① 给豆包原生首选让位，`ofyu` 例外。一码至三码最多提供 3 个码表候选。单字模式默认对四码只保留单字，并优先保留原生首选。全拼转换规则见[双拼与简句](pinyin.md)。
- **词库导入**　支持普通带权码表（`编码\t词[\t权重]`）、手心 / 百度 `码=位次,词`、搜狗 `码,位次=词` 和 Rime 词典的制表符数据段。
- **候选处理**　`Engine::Compose` 先调用 `BuildInsertionPlan` 筛选码表候选、确定插入位置，再调用 `MergeCandidates` 合并原生候选。`InputSession` 管理请求编号、页面 `revision`、翻页、选词、原生快照（等待、不可用、已确认）和 `yield_native`。
- **性能**　一码至三码预计算前三项，四码使用位图定位候选区间，长码复用前四码的区间。[性能测试](../benchmarks/README.md) · [版本对比](../benchmarks/PERFORMANCE.md)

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

## 仓库目录

以下路径均相对于仓库根目录。

- `src/core/`、`src/common/` —— 跨平台核心（不依赖平台 API）
- `platforms/windows/` —— Windows 适配库。`host/` 是托盘、运行时、服务端 hook 与 `doubao_profile.h`（版本表）。`preview.cpp` 与 `preview_tsf.cpp` 实现预览窗口，`native_pinyin.cpp` 实现快捷键输入条。
- `platforms/android/` —— Android 适配库、`douma_jni.cpp`、`java/com/douma/android/`（`DoumaCore`、`DoumaXposedEntry`、`DoumaStatusActivity`）、`build_apk.sh`
- `tools/` —— `tsf_probe.cpp`（TSF 候选探针）、`embed_installer.py`（把 `Douma.exe` 嵌进官方安装器）、`android_manifest.py` / `sign_android_release.sh` / `verify_android_apk.py` / `build_android_integrated.sh`（Android 版本、签名、校验与整合打包）、`re/`（只读 PE 分析脚本）、`replay_windows.cpp`、`verify_win_exe.py` 等
- `tests/` —— 核心、候选、会话、方案库、Windows 和 Android 适配层共六组 CTest，另有 Java 方案管理测试和 Android 发行脚本单测（`test_android_manifest.py`、`test_verify_android_apk.py`）。
- `docs/` —— [开发交接与路线评估](HANDOFF.md)、[Android 发行与验收](ANDROID_RELEASE.md)、[官方包实测](official.md)、[1.2.0.15 逆向记录](re-1.2.0.15.md)、[双端迁移](migration.md)
- `.github/workflows/` —— [core.yml](../.github/workflows/core.yml) 负责 Linux、Windows 测试和 Android 编译检查，[release.yml](../.github/workflows/release.yml) 负责双端构建及标签发布。

[开发路线图](../ROADMAP.md) · [双端对照与协作分工](PLATFORMS.md) · [首个测试版发布说明](RELEASE-v0.1.0-beta.1.md)

## 构建

需要 CMake 3.16+、支持 C++20 的编译器和标准库（包括 `std::popcount` 和 `starts_with`）。CMake 通过 `douma::core` 传递 C++20 要求。Android 最低 API 仍为 26。

```sh
cmake -S . -B build/host -DCMAKE_BUILD_TYPE=Release
cmake --build build/host --config Release --parallel
ctest --test-dir build/host -C Release --output-on-failure
```

- **Windows 单文件程序**　将 `DOUMA_EMBED_DATA_DIR` 指向包含 `code_table.txt` 和 `aux1.tsv` 的目录，例如 `-DDOUMA_EMBED_DATA_DIR=$PWD/build/win/data`。CI 从上游 `doubao-jde-hook` 的固定提交 `58a72a8` 拉取简单鹤码表。使用 Linux 或 WSL 时，可用 `cmake/zig/windows-x64.cmake` 交叉编译 `Douma.exe`。
- **Android 独立模块**　用 `bash platforms/android/build_apk.sh dist/android-arm64` 构建，需设置 `ANDROID_SDK_ROOT`、`ANDROID_NDK_HOME`，准备 `javac`、CMake 和 Ninja。用 `DOUMA_DATA_DIR` 指定内置码表目录。产物为 `Douma-android-arm64.apk` 和 `libdouma_android.so`。用 `python3 tools/verify_android_apk.py --mode module --require-data --require-16k --require-signed dist/android-arm64/Douma-android-arm64.apk` 校验带码表的已签名模块。
- **Android 免 Root 整合版**　可选构建脚本为 `tools/build_android_integrated.sh`，使用 NPatch CLI 的 `--embed` 将独立模块嵌入豆包输入法 1.5.10 ARM64 安装包。详见 [Android 发行说明](ANDROID_RELEASE.md)。
- 宿主工程也可 `add_subdirectory` 后 `target_link_libraries(host PRIVATE douma::core)`。

## 发布与升级

**Windows 单文件升级**　右键旧版托盘图标，选择“退出（安全卸载）”。删除旧 EXE，把新版放到常用目录，双击运行并确认管理员权限。原先已开启自启动时，豆码会在启动后检查一次。如果确认本机固定磁盘上的旧 EXE 已删除，就把已有登录任务指向当前文件。原先关闭或禁用的自启动会保持关闭。

如果同时保留两个版本，原自启动目标继续生效。要改用新版，在新版托盘菜单中点击“开机自启动（其他版本）”。再次打开菜单，“开机自启动”旁的勾表示任务已启用并指向当前 EXE。

Android 默认发布独立模块和单独的原生库。升级同包名应用需要签名一致。在主分支推送、提交 PR 或手动触发的构建中使用测试签名，安装前请核对原版本的签名。发布流程按预期证书指纹校验独立模块，首个测试版的签名信息见[发布说明](RELEASE-v0.1.0-beta.1.md)。

Android 整合包 `DoubaoIME_Douma_1.5.10_arm64.apk` 需要豆包官方 APK 再分发授权，并需履行 NPatch GPL-3.0 许可义务。CI 默认关闭这项构建，可在仓库设置 `DOUMA_ENABLE_ANDROID_INTEGRATED=true`，或在 `workflow_dispatch` 手动勾选 `build_android_integrated` 试跑。配置保留、升级和卸载流程见 [Android 发行说明](ANDROID_RELEASE.md)。

发布前在 GitHub Actions 配置以下仓库设置，妥善备份原始签名文件和密码，避免提交到 Git。

| 设置 | 用途 |
|---|---|
| Secret `DOUMA_MODULE_KEYSTORE_BASE64` | 独立模块专用发布密钥库的 Base64 内容，已有发布版本应沿用原密钥 |
| Secret `DOUMA_MODULE_KS_PASS` | 密钥库密码 |
| Secret `DOUMA_MODULE_KEY_PASS` | 可选，私钥密码默认与密钥库密码相同 |
| Variable `DOUMA_MODULE_KEY_ALIAS` | 可选，别名默认为 `douma` |
| Variable `DOUMA_ENABLE_ANDROID_INTEGRATED` | 可选，设为 `true` 才在 CI 与 Release 中构建并发布整合版 APK（须先确认授权与合规） |
| Variable `DOUMA_NPATCH_SIGBYPASS_LEVEL` | 可选，整合版 NPatch 签名绕过等级（`0`–`4`，默认 `1`） |
| Secret `DOUMA_ANDROID_KEYSTORE_BASE64`、`DOUMA_ANDROID_KS_PASS`、`DOUMA_ANDROID_KEY_PASS` | 启用整合版时单独配置的发布密钥库、库密码和可选私钥密码 |
| Variable `DOUMA_ANDROID_KEY_ALIAS` | 整合版密钥别名，默认为 `douma` |

推送版本标签时执行正式签名和发布。建议限制发布标签的创建权限。标签如 `v0.1.0` 或 `v0.1.0-beta.1`，带后缀的新版本标为预发布。Android 的 versionName 去掉标签前缀 v，versionCode 使用此工作流运行序号加 1，重跑保留原值。若重建工作流导致序号重置，发布前需确保版本号仍高于已发布版本。缺少签名配置将中止发布。

Release 附件中的 `SHA256SUMS.txt` 覆盖两个平台的全部发布文件（默认 4 个，启用 Android 整合版时加上 `DoubaoIME_Douma_1.5.10_arm64.apk`，共 5 个）。下载全部附件后可运行 `sha256sum -c SHA256SUMS.txt` 校验。

## 验证记录与已知限制

- 共享核心、候选、会话、方案库和双端适配层共六组 CTest，历史测试包含 ASan / UBSan。实机输入另按[共同验收用例](PLATFORMS.md#acceptance)核对。
- Windows 1.2.0.15 的实机记录覆盖 `aniw`、`ofyu`、`uiui`、`uiuic` 和 `xo`。Windows 托盘版按版本精确匹配，遇到未知版本会跳过。程序清单要求管理员权限（`requireAdministrator`），开机自启使用计划任务。
- Windows 1.2.0.15 在常规客户端中未提供可读的 TSF 候选列表。UI-less 客户端可读取并自绘候选窗，写入豆包原生候选栏仍受接口限制。[实测记录](official.md) · [路线评估](HANDOFF.md)
- Android 适配目标为 1.5.10。已处理 Android 11 及以上版本的 `resources.arsc` 压缩问题和 Android 15 及以上版本的 16 KiB 页对齐，并完善模块兼容性、三级 `.so` 加载、状态页和 APK 校验。真机签名升级、输入与配置恢复按[验收清单](ANDROID_RELEASE.md)核对。
- 源码包提供示例词表，CI 构建从上游固定提交拉取完整的简单鹤码表。

## 来源与致谢

- Windows 端源自 `ThreeAurora/doubao-jde-hook`。jiabao 在 `25c3c27` 中的分层重构是 `src/core` 的起点，后续同步了 `3390d6f`、`8189d58`、`1b4085d` 等修复。[上游项目](https://github.com/ThreeAurora/doubao-jde-hook)
- Android 端参考了 `Ktouls/simplehe-doubao-ime` 的输入行为，代码独立实现。[参考项目](https://github.com/Ktouls/simplehe-doubao-ime)
- 豆码将两端的通用规则合并到共享核心，分别由 Windows 和 Android 适配层接入。

上游 `doubao-jde-hook` 未提供 LICENSE 文件，`simplehe-doubao-ime` 采用 GPL-3.0 许可。公开分发前需核实上游授权。
