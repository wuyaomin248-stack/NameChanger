# 玩家改名

《蓝色星原：旅谣》的 Cabbird 插件：查看当前昵称，手动提交改名，核对服务器回执和昵称同步结果。

[下载安装包](https://github.com/wuyaomin248-stack/NameChanger/releases/latest) · [来源](NOTICE.md) · [免责声明](DISCLAIMER.md)

## 使用

1. 安装 [Cabbird v1.5.1](https://github.com/CabbirdAP/Cabbird/releases/tag/v1.5.1)，下载本仓库 Release 的 **Windows x64 安装包**。
2. 退出游戏，把压缩包内的 `NameChanger` 文件夹放入 `Cabbird/plugins/`。
3. 启动游戏，在 Cabbird 启用 **玩家改名**；进入游戏世界后展开窗口。
4. 输入新名字，点击 **提交改名**，查看结果；**刷新**只读取名字和既有请求结果。

- 服务器返回成功，并且当前昵称与提交值一致后，才显示「已改名为」。
- 输入限 1–64 个单行 Unicode 字符，排除空白名字、控制字符及 `< >`；实际长度、重名、冷却等仍由游戏服务器处理。
- 请求期间阻止重复提交，最多自动查询 30 秒；结果未明时先点击刷新。切换账号会清空输入，不自动改名或重发请求。
- 版本 `0.1.1`；离线验证覆盖请求与状态处理，真实服务器改名结果待验证。

## 构建

Windows x64、MinGW GCC、Python 3.11：

```powershell
python -m pip install -r requirements.txt
python tests/run.py
```

产物：`out/NameChanger/`。公开 SDK 头文件已随源码提供；完整源码也在 Release 中。

非官方项目，按现状提供。采用 **AGPL-3.0-only**，来源见 [NOTICE.md](NOTICE.md)，条款见 [LICENSE](LICENSE)。
