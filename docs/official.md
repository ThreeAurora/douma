# 豆包官方双端对照与 Windows 预览

2026-12-19 从[官网](https://ime.doubao.com/pc)下载的两个版本。只读比较安装清单和资源摘要，未运行安装器。发布接口会随官网更新。

| 平台 | 官方发布信息 | 对照目录 | 文件数 |
|---|---|---|---:|
| [Windows](https://ime.doubao.com/api/v1/app/download_url?platform=windows) | V1.2.0，安装包 1.2.0.15，2026-12-18 | files/data/dict | 33 |
| [Android](https://ime.doubao.com/api/v1/app/download_url?platform=android) | 1.5.10，100510012，2026-12-14 | assets/dict | 36 |

31 个相对路径同时出现，且这些 Android 文件的 SHA-256 均在 Windows 安装清单记录中出现。合计 160,636,996 字节，含 asr 子目录 3 项。Windows 多出两个 Inferdeepfm 的 x64 文件，Android 多出 hw 下五项。清单没有给出所有资源的用途。相同数据不能证明两端引擎实现、调用方式、排序或云端结果相同。

[逐项结果](official-resources.csv) 由 [核对工具](../tools/compare_official.py) 生成。使用 Python 3.11 以上运行 `python3 tools/compare_official.py Windows安装包.exe Android安装包.apk`。仅读取此次 Inno 6.7 打包布局，不执行安装包，不提取模型供豆码使用。Windows 摘要检查针对整个数据记录区，不逐项解包验证路径绑定。

## 本窗口试用

Windows x64 的 `DoumaPreview.exe` 仅在自己的编辑框中处理输入。程序启动时自动读取旁边的 `data/code_table.txt`，或通过“导入码表”选择词表。同时加载同目录中的 `aux1.tsv`、`custom_entries.txt` 和 `scheme.ini`。没有基础表时提供少量示例。[双拼整句与简句](pinyin.md)

普通输入从当前编辑框读取组合串和可用的候选。候选列表不可用时，豆码只显示个人词条并为原生首选留位。按 Ctrl 加数字选择预览列表中的文字，程序先复核当前页面再取消组合并写入。数字键或空格仍交给系统输入法。系统组合串可能已经过转换。[组码读取](https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immgetcompositionstringw) · [候选列表](https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immgetcandidatelistw) · [组合通知](https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immnotifyime)

勾选“双拼转全拼”后，窗口显示双拼按键。在每次组合起始，程序把当前编辑框选区前的文字同步到本线程的 TSF 文档，将插入点放在正文后，再按转换后的字母查询豆包。候选通知返回后读取当前文档的列表。选择原生首选时，由输入法确认选词，程序核对实际提交的文字，再写入编辑框一次。辅助码和其余候选按显示文字输入。调频积累和原生分段提交仍需另测。

### Windows 1.1.3.7 窗口实测

测试进程用注册的豆包输入法，沿用本机拼音设置。以下结果来自预览窗口与公开 TSF 接口，范围限于当前编辑框。测试表为默认简单鹤及合成自定义词条。

| 试打 | 结果 |
|---|---|
| 普通模式 `aniw`、`uiuic`、`msd` | Ctrl+2 写入“案”，Ctrl+1 分别写入“试试”和“马上到”。取消后候选清空 |
| `owm` 后按空格 | 前台显示 `owm`，查询 `wm`，首选“我们”写入一次。快速连打四轮均通过 |
| 保留完整声母，输入 `ovui` 后退一键 | 前台从 `ovui` 变成 `ovu`，查询从 `zhshch` 变成 `zhsh` |
| 选区中间插入 `owm`，连续再输入一次 | 光标前文与右侧正文保留，选中部分被替换，每轮只写入一次。取消下一轮组码后正文保留 |
| `ofyu` 翻页，切换前缀为 `op` | 第二页可见 ⑨，`opwm` 可选“我们”，`ouui` 可选“欧式” |

本机沿用小鹤双拼设置时，`nihc` 得到“你好”，`nihao` 得到“你哈”。输入法拼音设置会影响候选。上述验收覆盖查询字母、前文同步、候选合并和上屏。全拼模式下的联想举例来自使用反馈，具体用法见[双拼与简句](pinyin.md)。

### Windows 1.2.0.15 简拼对照

在同一台电脑上直接输入 `wjtclygbz`，两次通过 TSF 读取的首选依次为“我今天吃了一个标准”和“我今天吃了一个包子”。另一次在普通 Windows 编辑框中，组码显示为 `w'j't'c'l'y'g'b'z`，按空格后“我今天吃了一个包子”写入一次，组码清空。

首选随查询变化。转换测试核对了 `owjtilygbz` 在单字母模式下生成 `wjtclygbz`，以及输入和退格时保留原码。常驻模式在日常软件里直接键入双拼、原生栏持续显示原码及长期调频仍待实机验证。[Windows 适配测试](../tests/windows_adapter_tests.cpp)

### Windows 1.2.2.16 候选读取

在 Windows 上运行豆包输入法 1.2.2.16，用临时编辑框对照直接查询和逐键输入。测试进程单独选择豆包，沿用本机的拼音方案。[官方下载页](https://ime.doubao.com/pc) · [对照方法](pinyin.md#对照豆包的候选查询接口)

| 豆包方案 | 直接输入 | 豆包组码 | 本次首选 |
|---|---|---|---|
| 小鹤双拼 | `nihc` | `ni'hc` | 你好 |
| 小鹤双拼 | `bczi` | `bc'zi` | 包子 |
| 小鹤双拼 | `nihao` | `ni'ha'o` | 你哈哦 |
| 全拼 | `nihao` | `ni'hao` | 你好 |
| 全拼 | `wjtclygbz` | `w'j't'c'l'y'g'b'z` | 我今天吃了一个包子 |

逐键输入时，测试窗口通过 TSF 的 UI-less 模式读到了候选。两种方案直接查询时，`GetFunctionProvider` 均返回 `0x80040503`，IMM 返回零字节。

#### 豆包全拼下的豆码预览窗口

预览窗口使用内置示例表，开启“双拼转全拼”“简句只取首字母”和实验混输。逐键输入时核对了窗口显示的原码、查询码和豆包返回的首选。

| 预览窗口显示的原码 | 发给豆包的字母 | 本次首选 |
|---|---|---|
| `nihc` | `nihao` | 你好 |
| `owjtilygbz` | `wjtclygbz` | 我今天吃了一个包子 |
| `wjtilygbz` | `wjtclygbz` | 我今天吃了一个包子 |
| `wojtilygbczi` | `wojtclygbaozi` | 我今天吃了一个包子 |

最后一行按空格后，整句写入一次，组码清空。首选可能随前文和输入历史变化。以上验证限于预览窗口，日常软件中的常驻输入、原生栏原码显示和长期调频仍待验证。

## 官方引擎共用程度

本机 Windows 1.2.0.15 安装目录和 Android 1.5.10 官方 APK 的只读对照。可用以下命令复查，不需要用户词库或运行时内存。

```sh
python3 tools/compare_engine.py '/mnt/c/Program Files/DoubaoIME/versions/v1.2.0.15' build/official/android.pkg
```

Windows ImeService.exe 与 Android libshell.so 有 3,725 条完全一致的可打印 ASCII 字符串（至少 6 字节，含通用库内容）。更有辨识度的是相同的常用语词典初始化、插入上限、同步状态、双拼和全拼音节图生成、DeepFM 本地与云端候选排序、置顶删除诊断。结合资源摘要，强烈支持两端复用了同源核心。未验证具体运行分支和参数是否一致。

Windows 设置中存在触发词、推荐、预览和校验，服务中存在常用语联想项。Android 键盘中存在常用语输入码及候选栏快照。不能只凭这些字段确认两端允许任意编码、同码多词或固定位次。共同的记录模型可尝试用官方 UI 验证，不能直接视作外部候选写入接口。

建议用不含个人信息的合成对照组，在用户明确允许修改常用语后测试。先核实同步开关，在一端手工添加 dmaq 对应「豆码测试甲」，分别观察 dma、dmaq 和 dmaqa 的候选栏、常用语面板和点击上屏。再试同码「豆码测试乙」，检查同码是否允许、选词后排序是否改变。标记同步带来的记录，避免误判为算法一致。只清理本次创建的记录。本次未改写常用语或同步设置。

## Windows 1.2.0.15 常用语实测

2026-12-19，在官方设置界面逐条添加，使用临时 Windows 文本框和系统候选窗验证。沿用当前输入模式，组码显示为 d'ma'q 和 ani'w，没有切换到小鹤双拼。触发词编辑框提示接受至多 8 个汉字、英文字母或数字。测试前常用语为空。

| 操作 | 观察 |
|---|---|
| 依次为 dmaq 添加豆码临测甲七四、豆码临测乙七四 | 第 1 位打麻雀，第 2 位乙，第 3 位甲 |
| 选 3 提交甲后再次输入 | 甲升到第 2 位，连续两次选 2 均提交甲，原生首选保持 |
| 输入 dma、dmaqa | 首屏均未出现上述常用语 |
| dmaqc 单独绑定豆码临测丙七四 | 第 2 位，按 2 成功提交。仅证明独立五字母触发，不代表辅助码过滤 |
| aniw 绑定案 | 第 2 位，按 2 成功提交，再次输入仍在第 2 位 |
| 为 dmaq 再添加打麻将、打麻雀 | 同码可保存四条，首屏仅见两条带常用语标识的候选。与第 1 位同文的打麻雀未在首屏重复显示。未核实展开列表 |

本次六条均已逐项删除，设置显示共 0 条。重新输入 dmaq、dmaqc、aniw 均未见临时常用语。未清空用户学习数据，未改变账号或同步设置。没有验证 Android 同步、词库容量、批量导入或双拼模式下的触发行为。

## 1.2.0.15 实机候选接口检查

在本机临时 Windows Forms 文本框输入四组测试码。每组新起组码，等待约 500 ms 后检查当前输入线程，不读取其他窗口的输入。未安装插件或写常用语。

| 输入 | IMM 组码 | IMM 候选列表数 | TSF 元素中支持候选列表的数量 | 独立回放首屏 |
|---|---|---:|---:|---|
| aniw | ani'w | 0 | 0/2 | ①、案 |
| ofyu | of'yu | 0 | 0/2 | ① 至 ⑨ |
| uiui | ui'ui | 0 | 0/2 | 事实、实施、试试 |
| uiuic | ui'ui'c | 0 | 0/2 | 试试 |

ImmGetCandidateListCountW 的缓冲区字节数为 144，列表数为 0，ImmGetCandidateListW 的第 0 项所需字节为 0。aniw 时原生栏可见六项；再次检查两个 TSF 界面元素均返回 E_NOINTERFACE，候选窗未暴露可枚举的 UIA 子项。这个结论仅覆盖当前应用、输入模式与采样时刻，未覆盖所有 TSF 客户端模式。

构建 `replay_windows` 目标，传入码表和辅助表路径。标准输入每行一条实际组码，空行重置。离线回放把原生列表记为不可用，`aniw` 的首格输出 `<原生首选>`。这个占位符表示应由输入法提供首选，实际结果需在对应客户端中核对。

以上结论只覆盖常规客户端。下一节表明，客户端声明 UI-less 后豆包会提供候选列表。

## TSF UI-less 实测

2026-12-19，本机豆包 1.2.0.15，全拼模式，[TsfProbe](../tools/tsf_probe.cpp) 的临时 Win32 编辑框。探针按 DXUT 示例的做法以 TF_TMAE_UIELEMENTENABLEDONLY 激活线程管理器并注册 ITfUIElementSink。按键前确认自身为前台窗口和焦点，输入后等待约 900 ms 读取。测试前后激活的键盘配置不变。

| 输入 | 组码 | UI-less：IMM 列表数 · 候选数 · 前三项 | 常规：IMM 列表数 · 元素 |
|---|---|---|---|
| aniw | ani'w | 1 · 20+ · 奶我、啊你屋、奶味 | 0 · Reading Info |
| ofyu | of'yu | 1 · 20+ · 佛语、哦发育、哦防御 | 未测 |
| uiui | ui'ui | 1 · 10 · 一会、一堆、意义 | 未测 |
| uiuic | ui'ui'c | 1 · 6 · 已寄出、以一次、UIUI吃 | 0 · Reading Info |

- UI-less 下元素描述为 Doubao IME Candidate List，GUID {BF30291E-1F24-48BB-93A1-6E12D45A9B6C}，IsShown 为假。豆包自身日志显示 showLocal=0，原生候选窗不显示。
- 常规模式下只有 Doubao IME Reading Info 元素，GUID {C4FA19B0-2E35-49AA-8A56-7CE18D9B4A5D}，不支持候选列表接口，与上一节结果一致。
- 候选列表元素不支持 ITfCandidateListUIElementBehavior，SetSelection 和 Finalize 不可用。
- --commit 测试中，aniw 和 uiuic 按数字键 2 分别写入列表第 2 项，组码清空。用 IMM 取消组码后写入测试词，组码清空，编辑框内容为测试词。
- 探针只读取四组样本，候选数上限记录 20 项。小鹤双拼模式、翻页键、页长和多页下标映射未测。
