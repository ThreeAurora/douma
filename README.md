# 豆码 · Douma

**在豆包输入法里，用自己熟悉的码表打字。**

给常用的人名、地名和短语设个短码，打字时直接在豆包候选栏里选。写长句时，继续用豆包的整句输入和联想。

豆码内置简单鹤音形，也支持导入个人码表。一个编码可以对应多个词，你可以把常用词排在前面。Windows 电脑和安卓手机可以共用一份码表。

[下载测试版](https://github.com/ThreeAurora/douma/releases) · [安装指南](docs/guide.md#安装豆码) · [更换词库](docs/guide.md#更换词库) · [反馈问题](https://github.com/ThreeAurora/douma/issues)

## 下载与安装

豆码 `v0.1.0-beta.2` 适配以下版本。安装前请核对豆包输入法版本。

| 设备 | 豆包输入法 | 安装方式 |
|---|---|---|
| Windows x64 电脑 | 1.2.0.15 | 已有豆包输入法时，以管理员身份运行 `Douma.exe`。首次安装也可选择整合安装包。 |
| Android ARM64 手机 | 1.5.10 | 安装 `Douma-android-arm64.apk`，需要 LSPosed 或 NPatch 等模块环境。 |

## 用三个字母打出“马上到”

在 `custom_entries.txt` 里加一行 `msd 马上到`。保存并重新加载后，在聊天框输入 `msd`，就能从候选栏里选出“马上到”。[添加自定义词条](docs/guide.md#添加自定义词条) · [示例码表](examples/profile/)

## 当前源码中的新功能

- **方案与个人词库**　调整单个候选的位置，隐藏生僻词，或用 `.douma` 文件在电脑和手机之间迁移整套方案。[管理方案](docs/guide.md#方案与个人词库)
- **Windows 双拼简句**　把豆包设为全拼，按小鹤双拼打字。输入 `bczi` 查 `baozi`，首键加 `o` 后按声母输入，像 `obz` 就查 `bz`。[试用方式与验证范围](docs/pinyin.md)

豆码由社区独立开发，供个人学习和使用。[使用与开发指南](docs/guide.md) · [开发路线图](ROADMAP.md)
