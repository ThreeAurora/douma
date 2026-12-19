# 豆码 Douma 开发交接 · 第五阶段 Windows

2026-12-19 工作区快照。本地目录仍叫 JDhe-doubao，产品名为豆码。当前目录无法读取 Git 历史，以随附源码、测试和本文为准。

**第五阶段的关键问题已有实测结论：豆包 1.2.0.15 没有受支持的接口能把外部候选写进它自己的候选栏。** 受支持的读取只在宿主自绘候选（TSF UI-less）时可用，此时豆包隐藏自己的候选窗。保留原生候选栏只能走进程内挂接，且须为 1.2.0.15 重新逆向。详见第 4 节和第 5 节的路线评估，集成路线待项目发起人决定。

## 参考项目与贡献记录

两个仓库均为社区项目。以下链接固定到本次对照过的版本，仓库首页可能已有更新。项目发起人曾以 jiabao / Jiabao 参与 Windows 项目开发，提交归属按 Git 作者记录核对。

| 仓库 | 本次参考版本 | 适合对照的功能 |
|---|---|---|
| [ThreeAurora/doubao-jde-hook · Windows](https://github.com/ThreeAurora/doubao-jde-hook) | [58a72a8](https://github.com/ThreeAurora/doubao-jde-hook/tree/58a72a89ef38bde31d4cb02a3d8c4e83df845402) | 原生候选栏内的码表候选与原生候选共存、单字模式、二三选、翻页、双拼和全拼简句 |
| [Ktouls/simplehe-doubao-ime · Android](https://github.com/Ktouls/simplehe-doubao-ime) | [3005a5c](https://github.com/Ktouls/simplehe-doubao-ime/tree/3005a5c06e0f70758a5b485f8631a96395d7fbbe) | 运行时导入和编辑词库、单字次选与完整首选、候选补全、触屏二三选 |

### Windows 项目中 jiabao 的代表性提交

原项目在重构前已有查表、别名和双拼逻辑。jiabao 将这些能力拆分成可测试的跨平台核心，并引入 CandidatePipeline。在参考版本的历史中，src/core/pipeline.cpp 只有 25c3c27 一次提交。以下按功能归组，便于区分可复用成果和后续工作。

| 提交 | 上游实现 | 豆码现状 |
|---|---|---|
| [25c3c27](https://github.com/ThreeAurora/doubao-jde-hook/commit/25c3c27580d0addc2f03da5a61b8a75b95efbbfe) | 分层重构，提取 C++17 方案、主表、辅助表、别名、二进制索引、候选管线和双拼解码，增加全拼简句桥接、Zig 构建和 94 条初始断言 | 豆码核心的起点。保留 Evaluate，新增 Compose，采用 CMake |
| [3390d6f](https://github.com/ThreeAurora/doubao-jde-hook/commit/3390d6fdb9f248e684dc67f7681400e6fe394516) | 修复 sh、ch、zh 被误判成全拼前缀，增加 shui、shjq 等回归用例 | 已纳入解码器和测试 |
| [8189d58](https://github.com/ThreeAurora/doubao-jde-hook/commit/8189d58befcd8198d9e371eaca2c8f2fba51a4aa)、[a64ce68](https://github.com/ThreeAurora/doubao-jde-hook/commit/a64ce68b6b6ed92286792fcc517f44144cfd821e) | 短码前三项查询优化、NeedsReload、UnifiedIndex::size，以及非阻塞诊断和类型化事件 | 已吸收查表优化和查询接口。豆码另外实现了一至三码预计算缓存。上游诊断系统未整体迁入 |
| [c29737d](https://github.com/ThreeAurora/doubao-jde-hook/commit/c29737dd9b186732155cced49d5b10f2a6a70c5b)、[aef77fc](https://github.com/ThreeAurora/doubao-jde-hook/commit/aef77fc3f6f55f1a1530d26d14eef2611b9116a6)、[f9d666c](https://github.com/ThreeAurora/doubao-jde-hook/commit/f9d666c46f9160f6926fbfc79a646eee1a5f6980) | 按输入会话校准组合状态，处理选词、取消、切换窗口后的残留组码 | 豆码用 InputSession 和 InputAdapter 实现请求、页面和焦点隔离，真实跨进程行为待验收 |
| [559028d](https://github.com/ThreeAurora/doubao-jde-hook/commit/559028d296b5852bc9051567de7d82b695cff77c)、[c5a4d77](https://github.com/ThreeAurora/doubao-jde-hook/commit/c5a4d7710b7b59685d94096742a1e84799486300) | 多客户端重置队列与合并、溢出、多线程测试 | 可参考测试场景。当前会话仍要求事件串行处理 |
| [7530315](https://github.com/ThreeAurora/doubao-jde-hook/commit/753031507a04ceb3b0bfe8334a57b2f74d005b04)、[341ede2](https://github.com/ThreeAurora/doubao-jde-hook/commit/341ede2e2d2161b2b90da3a945d29696d85e0430) | Windows 单文件构建、CI 产物校验和发布流程 | 豆码有自己的 CI，尚未完成正式发布与安装卸载 |

### 继续开发时容易混淆的行为

- 上游简单鹤以四码首位 ① 表示让出原生首选，ofyu 例外。五码按辅助字母筛选双字词。豆码已实现这些规则，并修复筛选之前过早截断的问题。
- Aurora 的 [1b4085d](https://github.com/ThreeAurora/doubao-jde-hook/commit/1b4085d43228d64ab322eac314c74715fc27a343) 把别名起点改为两码，豆码已同步。[4388e6e](https://github.com/ThreeAurora/doubao-jde-hook/commit/4388e6ed735223c1bfcbb4321c77e423cd3a10e0) 调整了宿主组码来源，仍需在豆码中区分宿主显示串和个人码表原码。
- Windows 上游有短码直接查表选择的路径。豆码明确选择让点击和快捷键都依据当前显示页，避免同一位置提交不同内容。不要把差异误判为漏迁。
- 上游既往在支持版本实现过原生候选展示。这不能证明本机官方 1.2.0.15 兼容。Android 的词库管理和触屏交互可供参考，桌面端与移动端的宿主接口仍需分别验证。

## 1. 产品目标与已定决策

用户希望在豆包原生候选栏使用个人码表，保留豆包原生整句、纠错、联想和调频。简单鹤是默认方案，也要容纳其他个人方案。先 Windows，后 Android。

- 豆码持有个人码表，负责固定排序、别名、辅助码、占位符和候选合并。官方继续管理自己的候选和常用语。
- 不把个人码表写入官方常用语数据库，不依赖账号同步。官方常用语同码会调频，不能保证固定顺序。
- 独立预览窗口、离线回放和官方常用语实验都有验证价值，但都不能作为原生栏接入完成的证据。若无法满足目标，先报告明确限制，保留原方案和测试结果。
- 优先完成完整的输入和提交验证。缓存优化已有基准，当前不用继续扩大缓存。

## 2. 进度与证据

| 阶段 | 状态 | 可核对的结果 |
|---|---|---|
| 1–2 核心提取和上游同步 | 完成 | C++17、CMake、独立测试、两码飞键、短码 Top-K、重载检查 |
| 3 查询性能 | 完成 | 一至三码前三项缓存，每张非空表约 428.4 KiB。历史完整码表对比 1,043,544 组底层查询一致。见[基准报告](../benchmarks/README.md) |
| 4 共享会话和候选 | 核心已实现 | 请求过期、翻页、选词、同文下标、辅助码和导入均有测试。宿主行为仍需实测 |
| 5 Windows | 实机跑通 | 单文件托盘版 `Douma.exe`（内嵌 `douma_service_hook.dll`、简单鹤码表/辅助码表、UAC 清单）已针对 1.2.0.15 实机通过 `aniw`/`ofyu`/`uiui`/`uiuic`/`xo` 验收，支持全拼简句模式、中英文/鼠标防残留、单字模式和开机自启 |
| 6 Android | 发行加固完成，待真机验收 | 已修复 `resources.arsc` 压缩（Android 11+）与 16 KiB 页对齐（Android 15+）、加固 `DoumaCore`/`DoumaXposedEntry`（三级 `.so` 加载、模式过滤、元数据数组修复、外部目录与 `config.properties` 热重载）、新增 `DoumaStatusActivity` 自检页与 `tools/verify_android_apk.py`，并提供 `tools/build_android_integrated.sh` 与受控门控的 CI 整合版流水线。详见 [Android 发行说明](ANDROID_RELEASE.md) |
| 7 方案管理及发布 | 待配置密钥并首发验收 | 双端标签发布、固定签名、统一校验和均已就绪，待配置 GitHub Secrets、确认整合版授权开关与真机验收 |

交接前在 WSL2 重新构建并运行四组 CTest，全部通过。曾交叉编译 Windows x64 库、测试程序和 DoumaPreview。Windows 上的候选接口实测使用临时 Windows Forms 输入框。预览程序的自动化因焦点失败，尚未验证 Ctrl 加数字能在真机写入。不要把交叉编译成功计为 Windows 测试通过。

2026-12-19 第二轮：GCC Release、GCC 与 Clang 开启 -Wall -Wextra、Clang ASan/UBSan 四组测试均通过，无告警。用 Zig 交叉编译的四个 Windows 测试程序在本机 Windows 上直接运行，均返回 0，replay_windows.exe 输出与 Linux 一致。本机 ASan 偶发影子内存与 ASLR 冲突而中止，用 setarch -R 运行即可，与代码无关。DoumaPreview 新版已编译，未做人工交互验证。

## 3. 架构与接口

~~~text
宿主输入事件 → Windows InputAdapter → InputSession
                                      ├─ raw → 个人码表、别名、辅助码
                                      ├─ host → 宿主查询（等待真实对接）
                                      └─ 原生快照 + 码表结果 → Engine::Compose
                                             ↓
                                 CandidatePage → Select → Choice
                                             ↓
                                 原生展示和提交（等待真实对接）
~~~

| 入口 | 职责和边界 |
|---|---|
| [CodeTable](../src/core/code_table.h) · [导入](../src/core/import.cpp) | UTF-8 普通带权码表、手心/百度/搜狗短语、Rime 数据段。保留位次和顺序。Rime 依赖与脚本未解析，带 BOM 的 UTF-16 由核心解码。两端通过 [Profile](../src/core/profile.h) 加载方案并按编码覆盖自定义词条 |
| [Scheme](../src/core/scheme.h) · [双拼](../src/core/shuangpin.h) | 默认简单鹤，另有 GenericTableScheme。原码与发给宿主的码必须分开。别名和全拼转换只执行一次 |
| [CandidatePipeline](../src/core/pipeline.cpp) | Evaluate 默认计算固定窗口插入计划。辅助码和单字先过滤再裁剪。只有同一轮、同前缀的四码候选可供五码复用 |
| [Engine](../src/core/engine.cpp) | Compose 使用展开模式，长码可分页，短码仍守方案上限。原生首选可留在首页，重复原生条目保留各自下标。换词库时新建引擎和会话 |
| [InputSession](../src/core/session.h) | 每个输入上下文串行处理。Begin、Append、Backspace 返回查询编号。ApplyNative 只接受最新请求一次。新查询用 RequestNative |
| [Windows 适配器](../platforms/windows/input_adapter.cpp) | Focus 区分进程、窗口、输入框。Composition 接收原码，Candidates 接收原生有序文字和可选类型，读不到时调用 Unavailable。点击、空格、分号、单引号走同一页 |
| [DoumaPreview](../platforms/windows/preview.cpp) | 仅处理自己的 EDIT 控件，使用 IMM 获取显示串和候选，没有列表时报不可用。导入码表时自动加载同目录 aux1.tsv。Ctrl 加数字只按用户看到的页面版本写入，让位格不写入 |
| [回放工具](../tools/replay_windows.cpp) | 读入码表、辅助表和组码，原生列表一律报不可用，让位格输出为 <原生首选>。只验证本地路径 |
| [TSF 探针](../tools/tsf_probe.cpp) | 在自己的临时编辑框注册 TSF 界面元素接收器，分 UI-less 与常规两种方式记录原生候选，可选测数字键选原生和取消后写入。只在自身为前台时发送按键 |

**提交契约**：页号、页内槽位、原生下标均从 0 开始。查询编号绑定回复，页面 revision 绑定用户看到的画面，两者不能混用。翻页和选择必须携带原画面的 revision。Choice.native_index 有值时对应最近一次被接受的原生快照，空值时提交自定义文本。Select 成功立即重置会话，宿主需处理提交失败。输入框切换、外部提交和取消都要使旧状态失效。

**快照状态**：原生快照分等待、不可用、已确认三种，已确认可以为空。每个查询编号必须用 ApplyNative 或 NativeUnavailable 回复一次。只有已确认为空时才按方案把 ① 当文字保留。等待或不可用时 ① 格返回 yield_native，宿主应交给原生首选，不能写入 ①。宿主可把原生条目标为 Plain、Partial 或 Action，只有 Plain 与同文码表词合并，也只有 Plain 进入五码辅助码池。同码刷新等待回复期间，旧快照的原生下标不可选择。列表内容不变时保留页面 revision 和页号，内容变化才换新 revision。

## 4. 官方 Windows 实测与结论边界

参照[实测原始记录](official.md)。测试版本为 Windows 1.2.0.15，Android 对照包为 1.5.10。后续升级要重新记录版本、输入模式和应用类型。

| 输入 | IMM 组码 | IMM 列表数 | TSF 候选列表元素 | 空原生数组回放首屏 |
|---|---|---:|---:|---|
| aniw | ani'w | 0 | 0/2 | ①、案 |
| ofyu | of'yu | 0 | 0/2 | ① 至 ⑨ |
| uiui | ui'ui | 0 | 0/2 | 事实、实施、试试 |
| uiuic | ui'ui'c | 0 | 0/2 | 试试 |

- aniw 时屏幕上的豆包栏可见六项。IMM 返回的 144 是缓冲区字节数，列表数为 0。TSF 两个界面元素均不支持候选列表接口，UI 自动化未枚举到候选子项。这些结果只覆盖该客户端及采样时刻。
- 真实的“接口不可用”和“成功返回空列表”现在都可能变成空数组。前者不能推断原生首选为空，更不能据此把占位符 ① 当正常候选上屏。
- 官方常用语实验中，aniw 绑定“案”可排第二并数字选中，五字母精确触发可用，同码顺序随选择变化。六条测试数据已删除，复查为零。未验证小鹤双拼模式、跨端同步或容量。
- 两个官方包有 31 项同名资源且摘要匹配，常用语、双拼和排序的诊断信息有交集。支持同源实现的推断，不证明共享外部接口。见[资源表](official-resources.csv)。

### 2026-12-19 第二轮：TSF UI-less 与版本核对

本机只有 versions/v1.2.0.15 一个版本目录，version.dat 为 1.2.0.15，渠道 release。激活的键盘配置为豆包 TIP，组码为全拼模式。用 [TSF 探针](../tools/tsf_probe.cpp) 在临时 Win32 编辑框实测，原始记录见 [official.md](official.md#tsf-ui-less-实测)。

| 客户端声明 | 豆包界面元素 | IMM 列表数 | 原生候选 | 原生候选窗 |
|---|---|---:|---|---|
| 常规客户端 | Reading Info，无候选列表接口 | 0 | 读不到 | 显示 |
| UI-less 客户端，BeginUIElement 不显示 | Candidate List，支持 ITfCandidateListUIElement | 1 | 四组样本均读到有序列表 | 隐藏 |

- UI-less 下 ITfCandidateListUIElementBehavior 返回 E_NOINTERFACE，不能用标准接口按下标选词。按数字键 2 能提交列表第 2 项，aniw 和 uiuic 结果均与读到的列表一致。IMM 取消组码后写入测试词成功，组码清空。
- 这条读取路径只对注册了 UI-less 接收器的进程有效，且豆包会隐藏自己的候选窗。它能支撑自绘候选的宿主，不能把码表候选放进豆包原生栏。
- 1.2.0.15 的 ImeService.exe 时间戳 0x6b24ed48、映像大小 0x027b8000，与上游 1.1.1.12 和 1.0.0.23 的 profile 都不匹配。上游五个函数特征中 MakePhrase 零命中，其余多处命中，旧地址和偏移不能沿用。
- tsf-oime-core.dll 从 doubaoime-rpc-new.dll 导入 31 个 RpcPipe 函数，新增 KeyUpDirect、KeyEventDirect、FetchCommitDirect、FocusInEpochDirect 等，另有 GetCandidateListUtf8。上游客户端只挂 KeyDown、KeyUp、KeyEvent，直接移植会漏掉按键路径。
- 设置程序有常用语、个人词典、小鹤与自然码双拼、五笔 86，未见插件、扩展或自定义码表导入接口。

## 5. 第五阶段建议执行顺序

### P0　先确定宿主能力

- [ ] 记录安装版本、激活的输入方案和测试客户端。分开测全拼、小鹤双拼，先复现已有四码样本，再增加 xo、退格和翻页。核对原始按键能否与已转换的显示串区分。已记录 1.2.0.15、全拼模式、临时 Win32 编辑框。小鹤双拼需切换用户的输入设置，尚未测，xo、退格、翻页待测
- [x] 分开记录能否读取原码、能否收到有序候选和稳定标识、能否向原生栏提交外部候选、能否确认最终上屏。全拼模式下组码去掉分隔符即原码。有序候选只在 UI-less 下可读，标识只有列表下标。无受支持接口写入原生栏。自己的编辑框可以确认上屏
- [x] 针对当前采样盲点，比较普通编辑框与支持 TSF 界面事件的客户端，记录候选开始、更新、结束。结果见第 4 节第二轮
- [ ] 第一项通过标准是官方常用语未添加对应记录时，个人码表的一条合成词出现在豆包自己的栏里，点选后恰好写入一次。受支持接口无法达到，阻塞点见下方路线评估

### 集成路线评估

| 路线 | 候选栏 | 依赖 | 主要代价 |
|---|---|---|---|
| A 服务端挂接，沿用上游做法 | 豆包原生栏，选词由豆包完成，显示与提交天然一致 | 注入 ImeService，按精确版本校验 | 须为 1.2.0.15 重新定位挂接点、函数和结构偏移，客户端还要覆盖新的 Direct 按键路径。每次豆包升级都要重做，未知版本只能拒绝挂接。服务进程需要提权，属于非公开接口 |
| B UI-less 自绘 | 豆码自绘，内容为豆码与原生合并结果 | 公开的 TSF UI-less 接口，需让每个宿主进程加载豆码模块 | 原生候选、整句和调频仍由豆包提供，但候选栏外观和交互要自己实现。选原生词只能模拟翻页与数字键。全局加载模块对提权、UWP 和自身已用 UI-less 的程序有兼容问题 |
| C 官方常用语 | 豆包原生栏 | 官方设置 | 违反不写入官方数据库的原则，同码顺序会调频，已排除 |

判断：只用受支持接口时，原生栏与外部候选不能共存，这是 1.2.0.15 的接口限制。最贴近产品目标的是路线 A，代价是持续的逆向维护。路线 B 不依赖版本，但候选栏不再是豆包原生的。

2026-12-19 已定路线 A，并完成静态深度逆向，详见 [1.2.0.15 逆向记录](re-1.2.0.15.md)。已静态确认 `Engine::UpdateResult` (`0x8c01a0`)、`ranked_result_offset` (`0x3b8`)、`insert_candidate` (`0xd15c70`)、`candidate_count` (`0xd15bd0`)、`assign_wide` (`0x750090`)，并定位了 `hook_site_rva` (`0x8c14e7` / `0x8c14dd`) 与 `make_phrase` (`0x9dde20`) 的强候选，以及 `tsf-oime-core.dll` 新增 Direct RPC 导入列表。工具为 [tools/re/analyze.py](../tools/re/analyze.py)，只读 PE；下一步需对运行中的 `ImeService.exe` 做最小化动态核验与联调。

### P1　可独立推进的接口修正

- [x] 增加快照状态，区分等待、不可用、已返回空列表、已返回候选。缺失原生信息时不要把未确认的空结果带入占位符替换。已实现 NativeState 和 yield_native，见第 3 节
- [x] 宿主侧保存原生标识、类型和分段提交语义。核心以快照下标为标识，新增 NativeKind，只有 Plain 条目参与同文合并和辅助码池。宿主仍需按下标保存自己的原生对象
- [x] 预览程序重新查询后应拒绝过期点击。Ctrl 加数字改用用户看到的页面版本，重读后列表有任何变化即拒绝写入。同文换序、同码重输已由会话测试覆盖，真机交互未测
- [x] 跨进程时仅由一个会话所有者生成版本和确认选择。不要在两个进程独立排序再混用下标。日志默认不记录输入正文、真实候选或窗口标题。已在 [SessionCoordinator](../platforms/windows/session_coordinator.h) 实现线程安全的单会话所有者、中英文模式切换、失焦取消、词库热重载和不含正文的诊断事件，并由 `windows_adapter_tests` 覆盖

### P2　实机验收

| 场景 | 预期 |
|---|---|
| aniw，原生有首选 | 原生第一，案第二，① 消失。原生确实无候选时按方案保留 ① |
| ofyu，页长 9，原生有首选 | 首页 ① 至 ⑧ 和原生首选，次页可选 ⑨、⑩ |
| uiui → uiuic → 退格 | 试试可筛出，返回四码后不使用过期原生下标 |
| xo、同码重输、快速切换输入框 | 原码和宿主码独立，过期回复不能改写新页面 |
| 鼠标、空格、二三选、翻页 | 所见即所得，一次操作只提交一次，旧页面操作失效 |
| 同文不同动作、扩展字 𠮷、英文与语音输入 | 不误选、不损坏 Unicode，不影响原生非目标输入 |

完成后记录应用、输入法版本、模式、期望、实测和失败回退。至少覆盖普通编辑框和一个 Chromium/Electron 编辑框。再安排托盘、设置、安装卸载和 Android 迁移。

## 6. 构建与复现

从项目根目录执行，使用 CMake、Ninja 和支持 C++20 的编译器和标准库。以下为单配置构建。

~~~sh
cmake -S . -B build/handoff -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DDOUMA_WINDOWS_ADAPTER=ON
cmake --build build/handoff --parallel 4
ctest --test-dir build/handoff --output-on-failure
cmake --build build/handoff --target replay_windows lookup_bench
~~~

Windows 原生构建还会生成 DoumaPreview.exe，TsfProbe 需单独指定目标。Visual Studio 多配置生成器需指定 Release 配置。在 WSL 中可用 Zig 交叉编译，生成的 exe 可直接从 WSL 启动，在 Windows 上运行。

~~~sh
cmake -S . -B build/win -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/zig/windows-x64.cmake -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DDOUMA_WINDOWS_ADAPTER=ON
cmake --build build/win --parallel 4
cmake --build build/win --target TsfProbe replay_windows
for t in core_tests engine_tests session_tests windows_adapter_tests; do build/win/$t.exe || echo "$t failed"; done
build/win/TsfProbe.exe --commit aniw uiuic
~~~

TsfProbe 会弹出约十秒的临时窗口并取得前台，只向自身编辑框输入测试码。不加参数时只读候选，--show 为常规客户端对照，--commit 追加数字键选词和取消后写入测试。

对合并逻辑做改动时，可分别针对改动前后的源码构建 compose_diff，用同一码表输出后以 cmp 比较。它只覆盖已确认原生快照的路径。四组测试分别见 [核心](../tests/core_tests.cpp)、[合并](../tests/engine_tests.cpp)、[会话](../tests/session_tests.cpp)、[Windows 适配](../tests/windows_adapter_tests.cpp)。

以下 Bash 示例需要自行指定已有数据目录。每行一次组码，空行表示结束当前会话。下例故意让 uiui 和 uiuic 连续输入。

~~~sh
printf "ani'w\n\nof'yu\n\nui'ui\nui'ui'c\n" | build/handoff/replay_windows "$DATA/code_table.txt" "$DATA/aux1.tsv"
build/handoff/lookup_bench "$DATA/code_table.txt"
~~~

历史基准使用 197,164 条码表和 8,400 条辅助记录。交接包不含个人数据、安装包、构建缓存和外部词库。不要依赖临时目录。上游来源与提交见 [README](../README.md)；公开分发前核实上游代码与词库授权。Android 计划见[迁移记录](migration.md)。
