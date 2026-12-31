# Douma 重构与行为一致性保障路线（基于 v1.2.0 / `17e71a7`）

本方案由 Gemini 与 Codex（`gpt-6.3-astra`）基于 `v1.1.0`–`v1.2.0` 交叉评审收敛而成，目标是**在不改变任何线上输入手感与行为的前提下，清除历史遗留复杂度、减少跨文件跳转、补齐生产核心状态机的自动化测试**。

## 核心原则与验收标准

1. **衡量标准不是“删了多少行”**，而是后续调整某一具体输入手感时，协作者能否只看 1~2 个文件找到唯一真源，并用自动化测试证明没有破坏其他手感：
   - 改候选让位/合并规则 → 只看 `src/core/engine.cpp`
   - 改飞键别名规则 → 只看 `src/core/alias_rule.cpp`
   - 改词库导入格式 → 只看 `src/core/code_table_import.cpp`
   - 改 Windows Shift/Enter 原码上屏与快捷键 → 看 Windows 纯逻辑按键状态机与对应测试
   - 改 Android 点击/空格提交与分段选词 → 看 Android 纯逻辑提交决策与对应测试
2. **每阶段独立提交、独立验证**：不把文件重命名、死代码清理、逻辑重构和行为修复混在同一个提交里。
3. **跨平台边界保持清晰**：`src/core/` 共享候选计算与词库规则；Windows 与 Android 各自维护独立的平台交互状态机，不强行统一成同一套会话层。

---

## 第一轮明确禁止事项（护栏红线）

为严格保证行为一致性，本轮重构**禁止**以下改动：

1. **禁止删除 `PackedTable::Validate()` 或缓存校验逻辑**（`service_hook.dll` 运行在外部 IME 进程内，边界与结构校验是内存安全承重墙）。
2. **禁止为了消除跨进程加载而新造共享词典 IPC 协议**。
3. **禁止把 Windows 和 Android 强行统一成同一个会话状态机**，也不要重新接入 `SessionCoordinator` 或把 TSF 预览逻辑并入常驻服务。
4. **禁止将 `NativeKind::Partial` 候选与普通同文候选无条件去重**（必须保留 3/4 码单字防残码和五码辅助码语义）。
5. **禁止改变磁盘缓存格式、配置文件格式（含旧 `ProfileLibrary` 兼容扫描）、共享内存协议或用户数据目录布局**。
6. **禁止悄悄夹带未验证的行为修改**（例如静默修改 `service_hook.cpp` 重载失败时的 `g_loaded_reload_seq` 语义——这类问题需单独立项、先写失败用例再修复）。

---

## 分阶段执行路线

### P0：建立行为基线与平台核心逻辑测试（先钉死手感再动刀）

- [x] **扩展 `benchmarks/compose_diff.cpp` 差分基线工具**：
  - 输出除 `text` / `native_index` 外，补充 `yield_native` 标记；
  - 覆盖 `NativeState::Pending` / `Unavailable`、`NativeKind::Partial` / `Action`、重复同文原生候选、16/17 边界、跨页候选（第 9/10 项）等场景；
  - 使用真实 19 万条码表与辅助码生成重构前黄金基线文件（存放于临时构建目录，不提交大文件入库）。
- [x] **提取并测试 Windows 按键状态机纯逻辑**（从 `platforms/windows/host/host_runtime.cpp` 抽出不依赖 Win32 API 的按键决策模块）：
  - 覆盖：Shift 单击提交原码、Shift 连续按住、Shift+字母组合键重放、Shift 等待期切窗取消、Enter 原码上屏、全拼差分补键与退格、跨输入法首键放行与 `composing_epoch` 校验、合成事件防递归、分号/引号/Tab 快捷键。
- [x] **提取并测试 Windows 服务端候选分类与模板选择纯逻辑**（从 `platforms/windows/host/service_hook.cpp` 抽出不依赖豆包内存指针的纯函数）：
  - 覆盖：3/4 码单字标 `Partial` 与挑选 2 字模板下标、辅助码全部标 `Partial`、`v1.2.0` 一简角标重排、32 项读取窗口与 512 上限裁剪、4 码辅助缓存按 `epoch` 隔离。
- [x] **验证门禁**：Linux 全套 `ctest` 通过 + `compose_diff` 黄金基线生成 + Windows 交叉编译通过。

### P1：删除未接入生产的死抽象与旧重载接口

- [x] 删除 `platforms/windows/session_coordinator.{h,cpp}` 及 `CMakeLists.txt`、`tests/windows_adapter_tests.cpp` 中对应条目。
- [x] 删除 `src/core/unified_index.{h,cpp}` 及其在 `Engine` / `CandidatePipeline` / `CMakeLists.txt` / `tests/core_tests.cpp` 中的依赖与 DBIX 分支。
- [x] 删除零生产调用的旧热重载接口：`CodeTable::ReloadIfChanged` / `NeedsReload`、`AuxTable::ReloadIfChanged`、`LoadSchemeOverridesFile`，以及不再使用的 `last_write_time_` / `last_file_size_` 成员。
- [x] 审查并清理 `CandidatePipeline::ComputeLimit` 中仅测试使用、生产入口均为 `expanded = true` 的固定窗口死分支（保留 `short_code_limit` 与 `max_candidates == 0` 语义）。
- [x] **验证门禁**：全套 `ctest` 通过 + `compose_diff` 与 P0 黄金基线逐字节一致 + Windows 交叉编译通过。

### P2：压平 `src/core` 候选计算链（减少对象构造、拷贝与跨文件跳转）

- [x] **`AliasEngine` 函数化**：将 `src/core/alias_rule.{h,cpp}` 改为接收 `const Scheme&` 的自由函数（`MapPairSecond`、`MapFullCode`、`ExpandVariants`），消除 `pipeline`/`session`/`host_runtime` 的重复 `vector<PairAlias>` 拷贝，同时避免对临时 `Scheme`（如 `native_pinyin.cpp`）产生悬空引用。
- [x] **合并 `pipeline.{h,cpp}` 到 `engine.{h,cpp}`**：
  - 删除有状态的 `CandidatePipeline` 类；
  - 在 `engine.{h,cpp}` 保留清晰的两阶段纯计算入口：`BuildInsertionPlan(...)` 与 `MergeCandidates(...)`，以及常规入口 `Engine::Compose(...)`；
  - 保留 `CodeTable::MatchViews()` 的零拷贝视图借用优化，确保不引入额外字符串分配；
  - 将 `full_pinyin_bridge` 运行时覆写作为查询参数，消除 `service_hook.cpp` 每次回调拷贝整份 `Scheme`；
  - 同步更新 `service_hook.cpp` 与 `tests/core_tests.cpp`。
- [x] **验证门禁**：全套 `ctest` 通过 + `compose_diff` 与 P0 黄金基线逐字节一致 + `compose_bench`/`lookup_bench` 无性能回退 + Windows 交叉编译通过。

### P3：整理词表文件归属、配置来源与低风险重复代码

- [x] 重命名 `src/core/import.cpp` → `src/core/code_table_import.cpp`、`src/core/table_cache.cpp` → `src/core/code_table_cache.cpp`（保持 `packed_table.{h,cpp}` 与 `personal_table.{h,cpp}` 独立）。
- [x] 收敛核心 `NormalizePageSize()` 辅助函数，统一 `engine.cpp` / `session.cpp` 中重复的页大小边界逻辑。
- [x] 抽取 Windows 内部 UTF-8/UTF-16 转换小工具（显式区分严格与宽松 flags），消除 `host_runtime.cpp` / `service_hook.cpp` / `preview.cpp` 重复实现。
- [x] 明确 `HostConfig` 配置来源（显式区分托盘 `data_dir` 模式与 CLI 显式路径模式），把 `douma-selection.ini` 跨进程兼容约定收敛到边界一处；消除 `profile_dialog.cpp` + `TableSelection::Read()` 的双重 `ScanTables()` 扫描。
- [x] 收紧 `CMakeLists.txt` 依赖，不再让 `douma_service_hook` 依赖无关的 `InputAdapter`。
- [x] **验证门禁**：全套 `ctest` + Python 测试通过 + `compose_diff` 与基线逐字节一致 + Windows 交叉编译通过。

### P4：治理 Android `DoumaXposedEntry.java` 状态一致性与可测试性

- [x] 将 `DoumaXposedEntry.java` 中同一次更新产生的候选快照字段（`lastPage`、`lastCode`、`lastEngineFirst`、`lastMode`、`snapshotAt`）封装为不可变对象，通过单一 `volatile` 引用原子发布。原生候选栏独立发布不可变快照。
- [x] 提取不依赖 Android Framework 的纯 Java 决策类：
  - 分段长句选择判定（编码缩短检测与退出条件）；
  - 空格/首项提交覆写判定（时间窗口、原生首选比对、近期点击保护、组码一致性）；
  - 触摸浮层选词沿用核心的 `revision` 校验，保留延迟点击和空结果回退行为。
- [x] 补充纯 Java 单元测试覆盖上述状态机边界（点击后编码缩短/不变、延迟执行遇到快照变化、空格窗口过期、连续点击、重入保护、候选清理边界）。
- [x] **验证门禁**：全部 C++、Python 及 Java 测试通过，Linux CI 独立运行纯 Java 会话测试。

---

## 已知遗留问题（本轮不混入重构，后续单独立项）

1. `service_hook.cpp` 重载失败时更新 `g_loaded_reload_seq` 可能导致宿主与服务 `Scheme` 短期不一致。
2. `DoumaXposedEntry.java` 中 `UI.post()` 延迟点击及 `selectOverlayKey` 返回 `null` 后直接回退 `page.items[slot]` 存在快打选错过期候选风险。
3. 工作区根目录 `/home/uahq/work/JDhe-doubao/` 遗留有一份旧代码副本，建议用户确认无用后归档，避免全局搜索误跳转。
