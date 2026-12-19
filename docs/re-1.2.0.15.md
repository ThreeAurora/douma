# 豆包 1.2.0.15 服务端挂接调查报告

路线 A 第一阶段。目标：为 1.2.0.15 重建上游 DoubaoProfile，供在上游仓库 doubao-jde-hook 做动态验证并新增 ProfileV12015。挂接代码在上游仓库，不在豆码核心；豆码核心通过现有契约对接，路线 A 不需要改它。

本文分三部分：静态已核实事实、候选与上游对照、动态验证方案。标注严格区分已核实、推测、待验证。

复查命令（只读 PE 头和节区，不运行、不提取豆包代码）：
`python3 -I tools/re/analyze.py '/mnt/c/Program Files/DoubaoIME/versions/v1.2.0.15/ImeService.exe'`

## 一、静态已核实

PE 身份：machine x86-64，timestamp 0x6b24ed48，SizeOfImage 0x027b8000，image base 0x140000000，.pdata 函数 116911 个。上游精确版本校验用 timestamp + SizeOfImage，这两值即 1.2.0.15 的新身份，填入 MatchExactDoubaoPe。
旧挂接点失效：上游 detour 期望字节 45 84 ff 75 28 全镜像仅 1 次命中，在 0x6bf53，前导为 d8 45 84 ff 的半条指令，是反汇编错位的假信号，非真挂接点。旧 hook_site_rva 和期望字节不能沿用，必须在新版重新定位。
insert_candidate 形态已确认：序言特征命中 0xb4cee0、0xd15c70、0xe39190 三处，三者字节完全相同，均为 std::vector<void*> 按下标插入（读 [rcx+8] 取 begin，(end-begin)>>3 求长度，下标越界则走 push_back 增长路径，等长则原位写入）。这就是上游 insert_candidate(void*, unsigned int, void*) 的形态，edx 为下标。三份是同一模板的副本，选哪份取决于候选构建函数调用的是哪一个，见下。
排序函数锚点：字符串 "DeepFM local ranking" 被 0xe69240 引用，"DeepFM local/cloud ranking" 被 0xe697d0 引用。两者是带栈 cookie 的大函数，是本地/云端排序器，候选构建与挂接点在这一带。
MakePhrase 序言在新版 0 命中，序言已变，须重新取特征。
客户端 RPC：tsf-oime-core.dll 从 doubaoime-rpc-new.dll 导入 31 个 RpcPipe 函数，含 GetCandidateListUtf8、GetCompTextUtf8、GetCommitTextUtf8，以及 KeyDown、KeyUp、KeyEvent 及其 Direct 变体 KeyUpDirect、KeyEventDirect、FetchCommitDirect、FocusInEpochDirect。上游客户端只挂 KeyDown、KeyUp、KeyEvent，移植到 1.2.0.15 须覆盖新增的 Direct 按键路径，否则漏事件。
无扩展接口：设置程序 DoubaoIme.Settings.ViewModels.dll 只有常用语、个人词典、小鹤与自然码双拼、五笔 86，无插件、扩展或自定义码表导入符号。CommonPhraseDictPack 字符串被 0xa274e0 引用。

## 二、候选与上游对照

上游 ProfileV11112 的字段和本机候选对照。候选为序言特征命中，带 * 为 .pdata 函数起点，调用数来自 E8/E9 线性扫描（大函数内含跳转表，个别计数可能偏高，仅作强弱参考）。最终地址以动态验证为准，不要直接写死。

| profile 字段 | 上游 v1.1.1.12 | 1.2.0.15 候选 | 说明 |
|---|---|---|---|
| timestamp | 0x6b0174c1 | 0x6b24ed48 | 已核实 |
| image_size | 0x02092000 | 0x027b8000 | 已核实 |
| hook_site_rva | 0x0101274b | 0x008c14e7（备选 0x008c14dd） | 静态定位在 `Engine::UpdateResult` (`0x8c01a0`) 尾部，`ApplyPinDeleteToResult` 之后、复制到显示页向量 `[rdi+0x398]` 之前；动态待验证 |
| detour_expected_bytes | 45 84 ff 75 28 | e8 e4 53 45 00（备选 e8 9e 01 00 00） | 完整 5 字节 `call` 指令，不跨边界；此时 `rdi=Engine*`，`rsi=rdi+0x3b8` |
| insert_candidate_rva | 0x01159160 | 0x00d15c70 | 已静态确认：`Engine::UpdateResult` 与 `ApplyPinDeleteToResult` 直接以 `rcx=rdi+0x3b8` 调用此副本 |
| candidate_count_rva | 0x01256de0 | 0x00d15bd0 | 已静态确认：紧邻 `insert_candidate` 前 `0xa0` 字节，指令为 `mov rax,[rcx+10]; sub rax,[rcx+8]; sar rax,3; ret` |
| input_state_rva | 0x0105c410 | 0x00b7c6d0 / 0x00758050 等 | `0xb7c6d0` 被候选构建链高频调用（86 处），需动态确认返回 `NativeString` 且不死锁 |
| assign_wide_rva | 0x00ed5760 | 0x00750090 | 已静态确认：`0x8f15d3..0x8f15f1` 初始化 SSO `std::wstring`(cap=7) 后调用 `0x750090(&wstr, ptr, count)` |
| build_syllables_rva | 0x00b27230 | 0x009d86b0（待比对原型） | 在常用语候选构建 `0x8c3390` 中紧接 `make_phrase` 之前调用，待动态核对参数形态 |
| make_phrase_rva | 0x00f12060 | 0x009dde20 | 强候选：`0x8c3390` 在 `0x8c3693` 调用并返回 `Candidate*`，随后由 `UpdateResult` 传给 `0xd15c70` |
| ranked_result_offset | 0x3a0 | 0x3b8 | 已静态确认：`0x8c05a0` 与 `0x8f168b` 均为 `lea reg, [rdi+0x3b8]`，内部 vector 起点在 `+0x3c0`，较 v1.1.1.12 偏移 `+0x18` |
| page_size_offset | 仅 v1.0.0.23 有 | 待验证 | v1.1.1.12 不读该字段，1.2.0.15 能力位待定 |

### 静态深度分析补充（2026-12-19 反汇编核实）

通过 `llvm-objdump` 对 `ImeService.exe` 调用图与反汇编的只读分析，已核实以下函数锚点：

- `0x8c01a0`（大小 `0x145c`）：`oime_engine::pinyin::Engine::UpdateResult(oime_engine::UpdateResultType)`（内嵌签名字符串确认）。在 `0x8c05a0` 加载 `rsi = rdi + 0x3b8` 作为排序结果对象，依次在 `0x8c1044`、`0x8c1428`、`0x8c14ad` 调用 `insert_candidate`（`0xd15c70`），随后在 `0x8c14dd` 调用 `Engine::ApplyPinDeleteToResult`（`0x8c1680`），在 `0x8c14e7` 调用 `0xd168d0`，最后于 `0x8c14ec..0x8c1561` 将 `[rdi+0x3c0]` 拷贝至显示页向量 `[rdi+0x398]`。
- `0x8dd850`（大小 `0x7a6`）：`oime_engine::pinyin::Engine::CanditateSortByFeature(bool)`，调用 `0xe69240`（DeepFM local ranking）。
- `0x8c3390`（大小 `0x6a1`）：由 `UpdateResult` 在 `0x8c145d` 调用，构造 `{insert_pos, Candidate*}` 列表并在 `0x8c14a0..0x8c14ad` 循环插入 `ranked_result`；其中 `0x8c366e -> 0x9d86b0`、`0x8c367f -> 0x809f30`、`0x8c3693 -> 0x9dde20` 是 1.2.0.15 构造自定义词条候选的原生路径。
- `tsf-oime-core.dll` 导入的 31 个 `doubaoime-rpc-new.dll` 函数已逐项列出，按键与焦点新增路径确认为 `RpcPipe_KeyUpDirect`、`RpcPipe_KeyEventDirect`、`RpcPipe_FetchCommitDirect`、`RpcPipe_FocusInEpochDirect`。

能力位 native_selection、can_call_input_state、has_page_size_field 在新版的取值须动态确认。上游注释：v1.1.1.12 下 can_call_input_state 为假（重入会死锁），has_page_size_field 为假（避免读 engine+0）。1.2.0.15 是否同样须实测。

上游行为规格见 doubao-jde-hook/src/target/doubao_profile.cpp 与 src/service/service_hook.cpp。OnCandidateBuilderDetour(engine, state) 在 engine+ranked_result_offset 处的排序结果向量前插入码表候选；PrependCodeTable 用 candidate_count 读长度、insert_candidate 写入。动态定位即围绕这条路径。

## 三、动态验证方案

须对运行中的 ImeService 验证。该进程是系统输入法服务，补丁错址会使输入法崩溃，故：在可回滚的环境（快照虚拟机或可随时重装豆包的机器）进行；全程只用临时测试文本，不碰个人词库、账号和同步；验证阶段只读内存和下断点，不写内存、不做 detour。

准备：x64dbg 或 WinDbg，以管理员附加到 ImeService.exe（SessionId 与当前登录一致的那个）。符号没有，用本文地址加 image base 后的实际装载基址换算 RVA。先用 tools/re/analyze.py 复核本机 timestamp 与 SizeOfImage 和本文一致，确认是同一版本。

步骤，按序记录每项的 RVA、字节、偏移和观察：

1 定位排序器。对 0xe69240 和 0xe697d0 下断点，在测试框输入 aniw。命中说明是本地/云端排序器。单步到它构建排序结果向量、并调用 insert 形态函数处，记下被调用的 insert 副本地址，即 insert_candidate_rva。
2 确认 ranked_result_offset。在排序器内找到以引擎指针为基址、偏移约 0x3a0 读写的向量三指针（begin/end/cap）。读该向量，元素应为候选对象指针。用 CandidateTextUtf8 的取文逻辑（见上游）验证第 0 项文字与候选栏首项一致，偏移即 ranked_result_offset。
3 定位挂接点。排序结果填好、尚未返回给调用方处，即 detour 落点。记下该处指令的前 5 字节为 detour_expected_bytes，其 RVA 为 hook_site_rva。确认该处可安全插入 5 字节跳转（不跨指令边界、不是跳转目标中段）。
4 candidate_count。找读同一向量长度 (end-begin)>>3 的小函数，或直接内联；若上游按独立函数调用，记其 RVA。
5 input_state、assign_wide、build_syllables、make_phrase。对 assign_wide 候选下断，输入时命中并且入参为宽串即为所需；build_syllables 结合 kShuangPin26Key 路径确认；make_phrase 在排序器调用链中按“音节数组+原码→短语对象”的入参形态辨认并记新序言；input_state 取返回当前原码 NativeString 的那个，按被排序器读取确认。
6 能力位。验证重入 input_state 是否死锁决定 can_call_input_state；是否存在 page_size 字段决定 has_page_size_field 与 page_size_offset；二三选是否由豆包原生处理决定 native_selection。

通过标准（与上游一致）：官方常用语未加对应记录时，用验证得到的地址和偏移，能在豆包自己的候选栏插入一条码表合成词，点选后恰好写入一次，且不破坏原生候选与整句。达不到就记录阻塞点，保持原生输入可用。

全部字段验证齐后，在上游仓库按 ProfileV11112 的写法新增 ProfileV12015，补全 MatchExactDoubaoPe 的新分支，更新客户端覆盖新增 Direct 导入，再按上游的补丁校验与健康检查流程联调。
