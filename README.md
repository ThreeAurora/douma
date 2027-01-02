# 豆码 · Douma

**在豆包输入法里，用自己熟悉的码表打字。**

给常用的人名、地名和短语设个短码，打字时直接在豆包候选栏里选。写长句时，继续用豆包的整句输入和联想。

豆码支持多种码表，默认使用简单鹤音形。你也可以导入自己的码表，把同一个编码下的常用词排在前面。Windows 电脑和安卓手机可以共用一份码表。

[下载豆码](https://github.com/ThreeAurora/douma/releases) · [下载豆包输入法最新版（官网）](https://ime.doubao.com/pc) · [安装指南](docs/guide.md#安装豆码) · [更换词库](docs/guide.md#更换词库) · [反馈问题](https://github.com/ThreeAurora/douma/issues)

## 下载与安装

[豆码 v1.3.3 正式版](https://github.com/ThreeAurora/douma/releases/tag/v1.3.3) 支持下列豆包输入法版本。下载前请核对版本号。

| 设备 | 豆包输入法 | 安装方式 |
|---|---|---|
| Windows x64 电脑 | 1.2.2.16、1.2.0.15 | 已安装豆包时，下载 [Douma.exe](https://github.com/ThreeAurora/douma/releases/download/v1.3.3/Douma.exe)，以管理员身份运行。整合安装包自带豆包 1.2.0.15。 |
| Android ARM64 手机 | 1.5.10 | 安装 `Douma-android-arm64.apk`，需要 LSPosed 或 NPatch 等模块环境。 |

**电脑上试打**　退出旧版豆码，启动新版后切到豆包中文。输入 `jde` 按空格打出“简单鹤”，输入 `github` 后按回车或轻按 Shift，直接打出英文 `github`。[常驻版用法](docs/guide.md#windows-x64) · [实测记录](docs/official.md#windows-12216-常驻版)

## 用三个字母打出“马上到”

在 `custom_entries.txt` 里加一行 `msd 马上到`。保存后在电脑的“方案设置”里点“刷新”，在聊天框输入 `msd`，就能从候选栏里选出“马上到”。[添加自定义词条](docs/guide.md#添加自定义词条) · [示例码表](examples/profile/)

## v1.3.3 常用功能

- **Windows 开机自启动**　原先已开启自启动时，删除旧 EXE 后双击新版，豆码会自动修复本机固定磁盘上的失效路径。[单文件升级](docs/guide.md#发布与升级)
- **Windows 小窗和全屏游戏**　修复部分聊天框里豆包原生候选正常显示、简单鹤候选却消失的问题。
- **Windows 托盘图标**　资源管理器重启后，运行中的豆码会自动补回图标。手动退出后，豆码会保持关闭。
- **Windows 一简角标**　使用默认简单鹤方案时，输入 `s`，前三项“三、时、送”都带有和 `p` 一样的角标。
- **Windows 方案设置**　右键豆码图标，打开码表目录，放入 `.txt` 码表或 `.tsv` 辅助码。在“方案设置”里点“刷新”，两项分别选择，选中立即保存。[管理方案](docs/guide.md#方案与个人词库)
- **Windows 双拼简句**　把豆包设为全拼，按小鹤双拼打字。`bczi` 查 `baozi`，`o` 后输满三个声母才开始简句，如 `owjt` 查 `wjt`。长句支持自动识别简拼，也可以试用双拼和简拼混输。[试用方式与验证范围](docs/pinyin.md)

豆码由社区独立开发，供个人学习和使用。[使用与开发指南](docs/guide.md) · [开发路线图](ROADMAP.md)
