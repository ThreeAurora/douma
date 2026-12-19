# 豆码双端迁移顺序

目标是让两端对相同输入产生相同的候选顺序和提交动作，同时保留各自的界面与输入会话。以下记录共享核心与 Windows 适配库的实现边界，两个上游仓库未改动。

## 1. 先固定可回放的选词行为

以 [Engine::Compose](../src/core/engine.cpp) 和 [合并测试](../tests/engine_tests.cpp) 为起点。为每次查询记录原码、方案、页长、原生候选、同一轮输入的四码快照和预期选词动作。测试使用合成文字。仅凭显示文字无法判断同文候选是否有相同的分段上屏行为。

| 用例 | 迁移验收条件 |
|---|---|
| 一至三码、飞键 xo、同文候选 | 点击、空格、二三选对应同一份显示结果。若保留 Windows 旧的码表直选语义，单独列为兼容选项 |
| aniw、ofyu、单字模式 | 让位只执行一次，符号 ① 不被误删。展开页能找到首屏外的 ⑨⑩ |
| uiui → uiuic → 退格 | 只消费同一会话的四码快照，先按辅助码过滤再裁剪展示。补测目标词排在首页外的情况 |
| 同一编码换输入框、选词后重输 | 旧快照失效，即使四码相同也不能复用。增加会话标识和版本号，提交时验证 |
| 扩展汉字 𠮷、同文不同原生下标 | 两端 UTF-8 往返无损，区分提交自定义文字与选择原生条目 |

[会话回放测试](../tests/session_tests.cpp) 已覆盖上表中的共享逻辑。用 197,164 条词表和 8,400 条辅助表回放，页长 9 时 ofyu 的第 9 格保留原生首选，第二页前两格为 ⑨、⑩。实际宿主的提交效果仍需验证。

请求编号和页面版本仅在持有会话的进程内生成。Windows 的多个进程须由一个会话所有者统一分发页面和接收选择动作，不能在两个进程各自重算再混用下标。

## 2. Windows 适配库

[输入适配器](../platforms/windows/input_adapter.cpp) 和 [回放测试](../tests/windows_adapter_tests.cpp) 已统一候选、Tab 翻页和快捷键。宿主接入顺序如下。

1. Focus 传进程、窗口和输入框标识，失焦传空上下文。相同窗口切换输入框必须更新 field。收到取消或外部上屏调用 Cancel。
2. Composition 接收小写原码，返回请求编号。宿主查询使用 host_code，回传 Candidates 时提供原始请求编号和同一快照的有序原生文字，可附原生条目类型。读不到原生列表时调用 Unavailable，不传空列表。别名映射和全拼转换只运行一次。
3. 保存 Page 中的 revision，Tab 触发 PageDown，点击用 Click，空格、分号和单引号用 Shortcut。没有动作时交还宿主处理。成功后按 native_index 选择原生候选或提交自定义文字，yield_native 时让原生首选上屏。

待接入 Windows 宿主的部分如下。

对照 [服务端候选](https://github.com/ThreeAurora/doubao-jde-hook/blob/58a72a8/src/service/service_hook.cpp#L439-L449) 和 [键盘直选](https://github.com/ThreeAurora/doubao-jde-hook/blob/58a72a8/src/loader/keyboard.cpp#L550)。将两条路径接入同一会话，防止快捷键再次独立查询码表。窗口、输入服务、按键、诊断继续归平台管理。

2026-12-19 实测：豆包 1.2.0.15 只在 TSF UI-less 客户端中提供候选列表，且同时隐藏原生候选窗，没有受支持的接口写入原生栏。上游服务端挂接的版本特征与 1.2.0.15 不符。服务端挂接和 UI-less 自绘两条路线的取舍见[交接文档](HANDOFF.md#集成路线评估)，待确认后再接入。

## 3. Android 接入

对照 [导入整理](https://github.com/Ktouls/simplehe-doubao-ime/blob/3005a5c/src/com/jdh/simplehe/DictManager.java#L317-L338) 和 [候选补全](https://github.com/Ktouls/simplehe-doubao-ime/blob/3005a5c/src/com/jdh/simplehe/HeEntry.java#L1195-L1215)。先用 NDK 构建 JNI 测试宿主，复用上述回放用例。保留 Java 文件选择、设置和触屏交互。导入时保留原始位次、词序和方案语义，避免重复删除占位符或二次排序。传入核心前区分原生常用语与模块产生的条目，保留原始位置映射。

两端分别测量启动、换表峰值内存、连续输入与实际提交结果。核实上游代码和码表的再分发授权后再打包发布。
