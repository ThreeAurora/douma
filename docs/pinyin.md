# 用双拼打整句

把豆包设为**全拼**，用小鹤双拼输入 `bczi`，豆码会把 `baozi` 交给豆包查词。要用简拼，先按一次 `o`，再依次按每个字的声母。输满三个声母才开始简句，例如 `owjt` 会查询 `wjt`。选词或取消后，下一轮自动按普通双拼处理。

豆码 v1.1.0 的 `Douma.exe` 已支持首键 `o`。下文的快捷键助手和预览窗口可单独从源码构建。

## 在电脑上试用

### 常驻全拼简句模式

`Douma.exe` 的“全拼简句模式”可在托盘菜单中一次开启。当前源码的常驻版适配豆包 **1.2.0.15** 和 **1.2.2.16**。开启后直接在原输入框打字。码表用原码查词，豆包候选栏显示转换后的拼音。[版本范围](guide.md#平台实现与兼容范围)

**临时输入英文**　豆包中文模式下，输入 `github` 后按回车（含小键盘回车）或轻按 Shift，正文会写入 `github`。回车后可以继续打中文。候选栏在输入过程中仍显示展开的拼音。空格照常选中文，Shift 的中英文切换沿用豆包设置。输入包含大写、数字和符号的长串时，可以先切到英文模式。

### 用快捷键在原输入框选词

1. 启动 `DoumaPinyin.exe`。在记事本等软件里点一下要打字的位置，切到豆包**全拼、中文**。
2. 按 **Ctrl + 分号**，松开后在光标旁输入 `owjtilygbz`。小条显示你的原码。退格逐键修改，Esc 取消。
3. 按一次空格，焦点回到原输入框。豆包收到 `wjtclygbz`，用自己的候选栏显示简拼和候选。再按空格或数字选词。

每次转换都用快捷键开始，输入条一次最多接收 128 个字母，简句前缀固定为 `o`。右键点击托盘图标可切换“简句只取首字母”或退出。豆码把拼音字母交回原输入框，由当前输入法显示候选并上屏。[Windows 快捷键](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-registerhotkey) · [按键输入](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-sendinput)

### 在预览窗口里合并个人码表

1. 打开 `DoumaPreview.exe`，在输入框中切换到豆包输入法。把豆包的拼音方案选为**全拼**，进入中文输入状态。
2. 勾选**双拼转全拼**。试着输入 `nihc`，窗口显示你按下的 `nihc`，豆包用 `nihao` 查词。按空格选第一项，或按数字选对应候选。
3. 再试 `owjt`。豆包收到 `wjt`，可以查“我今天”。按一次退格回到 `owj`，豆包重新收到完整的 `owj`。回车输入原码，Esc 取消，Page Up 和 Page Down 翻页。

预览程序只处理自己的输入框。要沿用豆包当前的拼音方案，取消勾选即可。此时 Ctrl 加主键盘数字可输入预览列表里的文字，空格和数字键交给豆包选词。

## 首键 o 怎么用

| 你按下的键 | 豆包收到的字母 | 读法 |
|---|---|---|
| `bczi` | `baozi` | 两个双拼音节 `bao`、`zi` |
| `ou`、`owj` | `ou`、`owj` | 二码和三码保留原码 |
| `uiui` | `shishi` | 两个双拼音节 `shi`、`shi` |
| `ksgeyihz` | `konggeyihou` | 空格以后 |
| `owjt` | `wjt` | “我今天”的声母 |
| `ovui` | `zsc` 或 `zhshch` | 取首字母或保留完整声母 |
| `owjtilygbz` | `wjtclygbz` 或 `wjtchlygbz` | “我今天吃了一个包子”的简拼 |
| `owjyglz` | `wjyglz` | “我举一个例子”的声母 |

以 `o` 开头的一至三码按普通短码选词。按到第四键后，`o` 后面的每键代表一个声母，`v`、`u`、`i` 分别代表 `zh`、`sh`、`ch`。直接按声母即可，完整双拼里的韵母键也会被当成下一字的声母。豆包根据收到的连续字母分词、排序，实际首选随输入模式和上下文变化。

“简句只取首字母”让 `v`、`u`、`i` 分别只送 `z`、`s`、`c`。`DoumaPinyin.exe` 默认开启。预览窗口可勾选同名选项。预览及常驻模式默认保留完整声母，可在 `scheme.ini` 的预设后加入 `single_letter_initials=true`。普通双拼仍按完整音节展开。

### 预览窗口的候选顺序

例如，打完“我吃了一个”“草原上一只”或“蘑菇喷出了”，再输入 `bczi`，豆包可以结合前文判断“包子”“豹子”“孢子”的顺序。豆码把豆包返回的首选放在第一位，再把同码词补在后面。每次开始新一轮输入，预览程序取当前编辑框中光标之前的正文。有选区时取选区之前的内容。

在预览窗口中，等“等待系统候选”变成“系统返回”后再按空格，可以按豆包给出的顺序选首项。首批候选返回前，窗口可能先显示码表词。

开启转换后，四码及以上的普通整句和指定前缀的简句优先保留豆包首选。个人码表用原码查词。普通短码（一至三码）、`ofyu` 圈号和辅助码保留原有优先级。简句里的第五键继续表示声母。普通双拼的 `uiuic` 则用 `c` 筛选“试试”。

## 无引导简拼

在默认 `o` 或 `op` 配置下，优先按双拼解析，末尾可以跟一个声母。六键起，如果有一对无法组成音节，且当前不是辅助码，整串按原始声母查询，也遵循“简句只取首字母”。例如 `wjtilygbz` 在输入 `gb` 时转为简拼，查询 `wjtchlygbz` 或 `wjtclygbz`。退格删掉 `b` 和后面的键后，前七键恢复为 `wan'ti'lun'g`。

两种解释都成立时，双拼优先。例如 `wj` 查 `wan`。要指定两个声母，可以将前缀设为 `op`，再输入 `opwj`。

## 双拼简拼混输（实验）

混输默认关闭。常驻和预览模式在 `scheme.ini` 的预设后加入以下配置并重新载入方案。独立的 `DoumaPinyin.exe` 在托盘菜单勾选“双拼简拼混输（实验）”，重启后需重新勾选。

```ini
full_pinyin_bridge=true
initials_prefix=o
single_letter_initials=true
mixed_pinyin=true
```

| 原码 | 分段 | 交给豆包 |
|---|---|---|
| `wojtilygbczi` | `wo · j · t · i · l · y · g · bc · zi` | `wojtclygbaozi` |
| `wjtilygbz` | 全部按声母 | `wjtclygbz` |
| `ksgeyihz` | 完整双拼 | `konggeyihou` |

只有进入无引导长简句时才尝试混拆。遇到能组成音节的键对，如果第二键是 `a/e/o`，优先合成音节。在第一对不合法的双拼之后，连续两个合法音节也可以重新开始双拼，直到再次遇到无法配对的按键。其他位置按声母处理。每次只发送一种拼写，原码仍用于查个人词库。

混输可能把连续声母误判为双拼，也可能漏掉孤立的双拼音节。整串可以按双拼读时仍优先双拼。用 `o` 或配置的 `op` 可强制整句简拼。将 `mixed_pinyin` 设为 `false` 可单独关闭混输。Windows 预览窗口和 1.2.2.16 常驻版均已在上述设置下验证第一行混输示例的上屏。

## 常用 o 开头的词怎么办

预览和常驻模式可在码表同目录的 `scheme.ini` 中设置前缀。以下三行放在预设之后。第三行让简句使用首字母，改为 `false` 则保留完整声母。预览窗口可以通过“导入码表”重新载入方案。[码表位置与导入](guide.md#更换词库)

```ini
full_pinyin_bridge=true
initials_prefix=o
single_letter_initials=true
```

- **`o`** 是启用全拼查询后的默认前缀。只在一轮输入的开头生效。
- **`op`** 适合经常输入“欧”“偶”等字的人。输入 `ouui` 时按 `ou`、`shi` 查“欧式”，要打“我们”则用 `opwm`。当前简单鹤基础表中没有以 `op` 开头的编码。
- **`off`** 关闭指定前缀，沿用自动判断双拼或简句的方式。将 `full_pinyin_bridge` 设为 `false` 可关闭全拼转换。

## 可用范围

在豆包输入法 **1.2.2.16** 上，若直接打 `nihc` 得到“你好”，而 `nihao` 被拆成 `ni'ha'o`，请先检查豆包的拼音方案。切到全拼后，直接输入 `nihao` 应显示 `ni'hao`。在豆码托盘勾选“全拼简句模式”，输入 `nihc` 即可按 `nihao` 查词。[常驻版实测](official.md#windows-12216-常驻版)

在豆包输入法 **1.1.3.7** 上，预览窗口已验证原码显示、查询、候选合并和选词，快捷键输入条已验证将拼音交回原输入框。在 **1.2.0.15** 上，普通输入框已验证直接输入 `wjtclygbz` 后按空格选词。这次直接输入的测试只覆盖豆包全拼。[本机验证记录](official.md#本窗口试用) · [安装指南](guide.md#安装豆码)

### 预览窗口的输入与选词

保留完整声母时，同一个查询码可能对应不同的输入。例如 `owju` 与 `owjsh` 都会生成 `wjsh`。窗口始终显示你实际按下的字母。退格按原码逐键撤销，光标移到别处时清空本次组合。候选已经变化时，请按新列表重选。选择豆包首选时，预览程序会核对输入法确认的文字与显示内容。用辅助码选词时，第五码参与筛选，整个词一次写入。[Windows 适配层测试](../tests/windows_adapter_tests.cpp) · [会话测试](../tests/session_tests.cpp)

### 从源码构建 Windows 试用程序

在 Windows 的仓库根目录运行以下命令，所需工具见[构建说明](guide.md#构建)。

```sh
cmake -S . -B build/host -DCMAKE_BUILD_TYPE=Release
cmake --build build/host --config Release --target DoumaPinyin
cmake --build build/host --config Release --target DoumaPreview
cmake --build build/host --config Release --target TsfProbe
```

把 `code_table.txt` 放入 `DoumaPreview.exe` 旁的 `data/` 目录即可自动载入。可选文件有 `custom_entries.txt`、`aux1.tsv` 和 `scheme.ini`。没有基础码表时，程序提供少量示例，可试 `aniw`、`ofyu` 和 `msd`。

## 对照豆包的候选查询接口

用上面的构建命令生成 `TsfProbe.exe`。在程序所在目录打开 PowerShell，切到豆包中文全拼，关闭大写锁定。探针针对当前输入法运行，打开临时窗口后有三秒钟可以切换输入法。测试期间保持该窗口在前台。

```powershell
.\TsfProbe.exe --apis
.\TsfProbe.exe --compare
.\TsfProbe.exe --compare nihao wjtclygbz wojtclygbaozi
```

- `--apis` 调用标准接口，不模拟打字。Search 传入拼音和空应用标识，Alternates 使用新建的私有 TSF 文档中的文本范围，IMM 使用探针编辑框的输入上下文。
- `--compare` 先查询上述接口，再在临时编辑框逐串试打相同的字母，读取原生候选并按 Esc 取消。两个模式都不能和 `--commit` 合用。参数为发给豆包的查询码，不经过豆码双拼转换。
- 默认测试 `nihao`、`baozi`、`wjtclygbz`、`wojtclygbaozi` 和 `wojintianchileyigebaozi`。可用小写字母替换。输入法可能使用在线服务，日志也会包含候选词，建议只用合成示例。需要 UTF-8 文件时在 cmd 中执行 `TsfProbe.exe --compare > result.txt`。

先核对 `profile` 和 `profile_after` 是否都是目标输入法。若出现 HKL 或 unknown，不能据此判定豆包的 TSF 接口是否可用。`status 0` 只表示流程完成。接口行中 `available=1` 表示取得了接口，仍要看每条查询的 `count` 和前十项。将 `query` 下各行的第一项与相同 `code` 下的 `words` 比较。建议重复运行检查稳定性。

`80004002` 表示此次请求未取得该接口，`00000001` 为 S_FALSE。IMM 返回零字节不能区分无结果和不支持。Alternates 的范围准备失败不代表输入法拒绝查询。接口不返回可跨查询比较的概率，`ms` 是粗略的调用时间，含 Alternates 文档准备开销。即使结果一致，也不能据此断言支持前文预测或用户调频。
