![QiDock · 栖，雪山晚霞下的一排玻璃底栏](docs/images/cover.png)

# QiDock · 栖

给 Windows 桌面加一排可以随手换位的 Dock、几个收纳盒和一座灵动岛。开始、搜索和快捷设置默认打开 Windows 自己的面板。

**[下载安装包 · Windows x64](https://github.com/Tupo-Xiaoman/QiDock/releases/download/v1.0.0/QiDock-1.0.0-windows-x64.msi)**　/　[免安装 ZIP](https://github.com/Tupo-Xiaoman/QiDock/releases/download/v1.0.0/QiDock-1.0.0-windows-x64.zip)　/　[全部版本](https://github.com/Tupo-Xiaoman/QiDock/releases)　/　[使用手册](docs/guide.md)

## 第一次用

以 Windows 11 x64 为目标。两种下载任选一种，都不需要编译。

| 下载 v1.0.0 | 怎么打开 |
| --- | --- |
| **[安装版 MSI](https://github.com/Tupo-Xiaoman/QiDock/releases/download/v1.0.0/QiDock-1.0.0-windows-x64.msi)** · 828 KiB | 双击安装，完成后在开始菜单搜索 **QiDock**。只装给当前用户，不会替你启动程序。 |
| **[便携版 ZIP](https://github.com/Tupo-Xiaoman/QiDock/releases/download/v1.0.0/QiDock-1.0.0-windows-x64.zip)** · 约 655 KiB | 解压到自己可写的空文件夹，双击里面的 `QiDock.exe`。不要在压缩包内运行。 |

程序和安装包暂未进行代码签名，Windows 可能提示“未知发布者”。请从[正式发布页](https://github.com/Tupo-Xiaoman/QiDock/releases/tag/v1.0.0)下载，可用 PowerShell 的 `Get-FileHash` 对照 [SHA-256 校验清单](https://github.com/Tupo-Xiaoman/QiDock/releases/download/v1.0.0/SHA256SUMS.txt)。GitHub 自动生成的 `Source code` 是源码。

两份包都没有预装桌面布局、文件列表或日志。空目录首次运行时，QiDock 根据本机的任务栏、显示器和桌面内容建立自己的配置。已有版本请先[备份和退出](docs/guide.md#安装升级与卸载)。

> [!IMPORTANT]
> **启动后，Windows 任务栏会暂时隐藏。** 右键底部 Dock，选择 **退出并恢复 Windows 任务栏** 即可退出。`Ctrl + Alt + B` 可临时显示系统任务栏。使用依赖系统图标或原生坐标的自动化工具时，可以[暂停 QiDock](docs/guide.md#computer-use-兼容模式)。

## 我的桌面，怎么连文件夹也建不了了？

“壁纸动了，然后新建了没反应。”这是开发到一半时的实测反馈。另一次，一个盒子明明写进了 1,250 条测试路径，重开只读到了 877 条。还有两次，整套桌面直接消失了。

**[读创作手记](docs/field-notes.md)**　/　[下载图文 PDF](https://github.com/Tupo-Xiaoman/QiDock/releases/download/v1.0.0/QiDock.pdf)　/　[在线翻阅 PDF](docs/QiDock.pdf)　/　[测试记录和测量方法](docs/testing.md)

## 两种桌面，右键切换

![演示桌面全景，左侧是时间、日历和收纳盒，右侧是音乐、系统状态与专注卡片](docs/images/desktop.png)

| 操作 | QiDock 桌面（默认） | Windows 原生桌面 |
| --- | --- | --- |
| 空白处 | 新建、就地改名、跨盒框选 | 资源管理器处理右键、框选和拖放 |
| 图标 | 已收纳的入口只显示在盒子里 | 显示系统图标，也保留收纳盒，位置可能重叠 |
| Dock、卡片与灵动岛 | 保留 | 保留 |

两种模式共用同一个桌面目录。把图标放进盒子只改变显示位置。**改名和删除会作用于实际文件。**

## 底栏的每一个图标都能挪

![拖动文件夹图标到计算器右边，沿途图标让位，蓝色短线提示落点](docs/images/reorder.gif)

按住图标左右拖动，松手保存。开始、搜索、临时打开的应用和右侧工具都可以跨过分隔线。中途按 `Esc` 取消，右键 **调整位置** 还能挪一格、移到两端或撤销。挪动一个临时应用不会把它固定下来。

[查看静态演示](docs/images/drag.png)　/　[底栏操作说明](docs/guide.md#底部-dock)

## 构建与运行

只想使用的话，下载上面的 MSI 或 ZIP 即可。修改源码需要 Visual Studio 的“使用 C++ 的桌面开发”工具、MSVC x64 和 Windows SDK。在干净的源码目录打开 PowerShell。

```powershell
.\build.cmd
.\QiDock.exe --test
```

`--test` 做简短自检，不接管桌面。正式运行时双击 `QiDock.exe`。另见[回归测试与打包](docs/testing.md)和[安装包定义](packaging/QiDock.wxs)。

| 想了解 | 从这里看 |
| --- | --- |
| 玻璃层与五个窗口的预览 | [dock.cpp](src/dock.cpp) · [glass.cpp](src/glass.cpp) |
| 拖动排序与配置保存 | [dock_order.h](src/dock_order.h) · [config.cpp](src/config.cpp) |
| 新建、改名与跨盒框选 | [desktop.cpp](src/desktop.cpp) · [surface.cpp](src/surface.cpp) · [widgets.cpp](src/widgets.cpp) |
| 音乐进程与任务栏恢复 | [media_bridge.h](src/media_bridge.h) · [sound.cpp](src/sound.cpp) · [taskbar.cpp](src/taskbar.cpp) |

---

*配图按交互逻辑重绘，图标取自项目绘制代码。桌面、曲目和读数为演示内容，雪山背景由 AI 生成。程序不会替换你的壁纸。*
