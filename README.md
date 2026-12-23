# 青芽桌面助手

青芽桌面助手（QYa Desktop）是一款面向 Windows 10/11 的桌面效率工具，集成桌面整理、文件搜索、截图、便签待办、护眼管理与分类管理，常驻系统托盘，随手可用。

## 功能特性

- **桌面整理**：支持系统默认、自定义排序、自定义分区三种整理模式。
- **文件搜索**：内置本地文件快速搜索，支持关键词检索、筛选与多种视图。
- **截图工具**：区域截图、标注、撤销重做、贴图、OCR 文字识别、滚动长截图和隐私打码。
- **便签待办**：便签记录、待办事项与日历视图。
- **护眼管理**：读取并调整系统 Gamma，支持定时护眼。
- **分类管理**：维护桌面文件分类，支持图标、锁定与菜单操作。
- **桌面体验**：托盘常驻、全局快捷键、单实例运行、窗口置顶与边缘吸附。

## 系统要求

- Windows 10 / Windows 11（64 位）
- 安装包已包含运行所需组件，无需另行安装运行库

## 安装

下载 `dist/QYaDesktop.msi` 双击安装，按向导完成即可。默认安装目录为：

```text
%LOCALAPPDATA%\Programs\qingya\desktop
```

安装后会创建桌面快捷方式、开始菜单入口和应用卸载项。卸载可在「Windows 设置 → 应用」中完成。

## 从源码构建

### 环境

- CMake 3.24 及以上
- Visual Studio 2022（C++ 桌面开发工具集）

### 依赖项目

以下源码项目需要与本项目放在同一级目录：

- `qya-viewer`
- `qya-core`
- `qya-platform`
- `qya-common`
- `qya-shot`

### 构建命令

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

构建产物位于 `build/bin/Release/`。

## 目录结构

```text
app/
  main.cpp            程序入口
  app_host.cpp        应用外壳、托盘与快捷键
  pages/              页面与设置
  services/           搜索与图标服务
  partition/          桌面分区覆盖层
module/               预留业务模块
resources/            图标与版本资源
dist/                 安装包
```

## 许可证

Apache License 2.0，详见 [LICENSE](LICENSE)。