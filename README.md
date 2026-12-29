![QiDock · 把桌面留给自己的习惯。湖面、时钟与玻璃底栏的设计示意](docs/images/cover.png)

# QiDock · 栖

我给自己的 Windows 桌面做了一排可以挪动的 Dock，又加了收纳盒、桌面卡片和灵动岛。这个项目最重要的一条设计约束很简单，**我亲手排过的图标，下次回来还在原处。**

**[读创作手记](docs/field-notes.md)**　·　[翻阅图文版 PDF](docs/QiDock.pdf)　·　[使用手册](docs/guide.md)　·　[从源码构建](#构建与运行)

## 桌面有两种用法

![QiDock 桌面设计示意，左侧是时间、日历和两个收纳盒，中间留出壁纸，右侧是音乐、状态和专注卡片](docs/images/desktop.png)

| 在哪里操作 | QiDock 桌面（默认） | Windows 原生桌面 |
| --- | --- | --- |
| 卡片外 | 可以直接新建、就地改名，框选可跨过多个收纳盒 | Windows 资源管理器接管空白处和系统图标 |
| 收纳盒 | 已收纳的入口只显示在盒子里 | 保留盒子，Windows 也会显示原来的桌面图标 |
| Dock 与灵动岛 | 保留，开始与搜索默认打开系统面板 | 同样保留 |

右键 Dock 就能切换。两种模式共用同一个桌面目录，重命名和删除都会作用于实际文件。**切换前后，文件只有一份。**

## 让图标跟着手走

![底栏换位动图。把文件资源管理器从搜索旁拖到计算器右边，邻居依次让位，蓝色短线指示落点](docs/images/reorder.gif)

按住图标左右拖动，松手保存。开始、搜索、正在运行的应用和右侧工具都能跨过分隔线移动。想挪得更准，右键选 **调整位置**。拖动中按 `Esc` 可以取消，松手后也能在同一次运行中撤销上次移动。

[查看静态落点图](docs/images/drag.png)　·　[底栏操作说明](docs/guide.md#底部-dock)

## 为什么要自己做一个桌面

有一版已经能弹出 Windows 的“新建”菜单。右键，移到“新建”，点“文件夹”……桌面却毫无反应。后来还有一次，五个窗口的缩略图全都在，鼠标一斜着移上去，整排预览就消失了。

这些小动作，成了这套桌面的验收标准。[读完整故事，看看那一小段鼠标轨迹怎么改变了设计。](docs/field-notes.md)

## 构建与运行

这是 Windows 原生 C++20 项目。仓库提供源码，不附带已编译的程序或个人桌面配置。准备好 Visual Studio 的“使用 C++ 的桌面开发”工具、MSVC x64 和 Windows SDK，在项目根目录打开 PowerShell。

```powershell
.\build.cmd
.\QiDock.exe --test
```

`--test` 只做简短自检。正式使用时再双击生成的 `QiDock.exe`。升级前先正常退出旧版本，另存 `QiDock.ini`，并确保程序所在目录可写。

> [!IMPORTANT]
> 运行时 QiDock 会临时隐藏 Windows 任务栏，完整模式还会隐藏原生桌面图标。右键 Dock 选择 **退出并恢复 Windows 任务栏** 即可退出。`Ctrl + Alt + B` 可以临时调出原任务栏。桌面自动化工具依赖原生坐标或系统图标时，可先[暂停 QiDock](docs/guide.md#computer-use-兼容模式)。

## 继续读代码

| 问题 | 入口 |
| --- | --- |
| 玻璃层和鼠标区域如何配合 | [dock.cpp](src/dock.cpp) · [glass.cpp](src/glass.cpp) |
| 怎样换位而不改动收纳盒 | [dock_order.h](src/dock_order.h) · [config.cpp](src/config.cpp) |
| 新建、改名、框选怎样协作 | [desktop.cpp](src/desktop.cpp) · [surface.cpp](src/surface.cpp) · [widgets.cpp](src/widgets.cpp) |
| 媒体出错时怎样保住桌面 | [media_bridge.h](src/media_bridge.h) · [sound.cpp](src/sound.cpp) · [taskbar.cpp](src/taskbar.cpp) |

[回归测试与测量方法](docs/testing.md) · [测试源码](tests/) · [使用与恢复](docs/guide.md#恢复原样)

---

*配图为演示数据制作的界面插图，部分图标由项目绘制代码直接导出，湖景使用 AI 生成。图中的文件名、曲目和状态读数仅作演示。*
