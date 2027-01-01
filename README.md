# 塞壬唱片音乐下载器（Monster Siren Downloader）

基于 **C++17 + 原生 Win32** 编写的《明日方舟》塞壬唱片（Monster Siren Records）音乐浏览、试听与下载工具。界面保持朴素系统原生风格，不使用自定义配色或花哨标题栏；所有网络请求、封面加载与音频下载均在后台线程执行，**点击按钮不会卡死主界面**。

## 界面预览

### 1. 歌曲封面卡片列表

全量展示约 946 首曲目，每张卡片显示专辑封面、歌名、歌手、所属专辑名以及独立的「试听 / 下载」按钮。无翻页限制，支持滚轮与滚动条浏览，支持按歌名、歌手或专辑名搜索。

![歌曲封面卡片列表](docs/images/songs-grid.png)

### 2. 搜索、试听与缓存复用

例如搜索 `Misty` 后试听曲目：如果该曲已经下载过，试听会直接复用 `downloads` 中的文件；如果之前试听过了，则会复用试听缓存，不会重复下载，底部状态栏也会明确提示来源（复用已下载 / 复用试听缓存）。「停止试听」只停止播放，**不会删除任何音频文件**。

![搜索与试听缓存复用](docs/images/search-preview.png)

### 3. 专辑标签页

顶部标签栏可切换到「专辑」，展示全部 **307 张专辑**的封面与信息。点击「查看曲目」（或双击专辑卡片）会自动切回歌曲页并筛选出该专辑的所有歌曲；点击「下载专辑」可在后台批量下载整张专辑。

![专辑标签页](docs/images/albums.png)

## 功能特性

- **原生 Win32 界面**：系统标准按钮、原生标签页、原生进度条与滚动网格。
- **封面卡片展示 + 本地缓存**：封面从专辑接口获取，按 `albumCid` 去重后缓存到 AppData（PNG/JPG），下次启动直接读本地文件。
- **独立「专辑」标签页**：浏览全部专辑、一键查看专辑内曲目、后台整专下载。
- **异步无阻塞**：歌曲列表加载、专辑信息获取、封面下载解码、单曲试听、单曲/整专/列表批量下载全部走后台工作线程。
- **智能试听复用**：
  1. 优先复用已下载到本地的歌曲文件；
  2. 其次复用 `%APPDATA%\monster-siren-downloader\preview\` 下的历史试听缓存；
  3. 只有两者都没有时才联网下载试听文件。
- **正确写入媒体元数据**：下载 `.mp3` / `.flac` / `.wav` 时写入歌名、歌手、真实专辑名（通过 `albumCid` 映射补齐，不再是“未知专辑”）和专辑封面。
- **崩溃报告器（CrashRpt）**：
  - 仅当主程序发生未处理异常崩溃时，才自动带专用参数拉起 `CrashRpt.exe`；
  - **手动双击 `CrashRpt.exe` 会直接静默退出，不弹任何窗口**；
  - 崩溃报告器界面也是深色中文风格，关闭窗口即取消，不会误触发上报。

## 下载与安装

推荐前往仓库的 **Releases** 页面下载安装包：

- `MonsterSirenDownloader-Setup-<版本号>.exe`：
  - 基于 **Inno Setup 7** 制作，**简体中文界面 + 强制深色模式**。
  - **按计算机安装（perMachine）**：默认安装到 `C:\Program Files\MonsterSirenDownloader`，安装时需要管理员权限，快捷方式对全机用户可见。
  - **内置官方原版 VLC 3.0.24 安装包**：默认勾选「同时安装 VLC 播放组件」（用于试听播放）。安装器会先检测系统是否已安装 VLC（检查注册表 `SOFTWARE\VideoLAN\VLC`），**如果已经装过 VLC 会自动跳过，不会覆盖你现有的 VLC**；未安装时会在安装阶段静默运行官方安装器并等待完成。

也可以选择 Release 附件里的绿色版 `MonsterSirenDownloader.exe` 与 `CrashRpt.exe`（请把这两个文件放在**同一个目录**下运行，否则主程序崩溃时找不到崩溃报告器；使用绿色版试听前请自行安装 VLC）。

## 本地缓存与文件位置

| 内容                         | 路径                                             |
| ---------------------------- | ------------------------------------------------ |
| 封面图片缓存                 | `%APPDATA%\monster-siren-downloader\covers\`     |
| 试听音频缓存（复用，不删除） | `%APPDATA%\monster-siren-downloader\preview\`    |
| 歌曲列表缓存                 | `%APPDATA%\monster-siren-downloader\songs.json`  |
| 专辑列表缓存                 | `%APPDATA%\monster-siren-downloader\albums.json` |
| 正式下载的歌曲               | 程序运行当前工作目录下的 `downloads\` 文件夹     |

> 提示：如果安装到 `C:\Program Files\...` 后以普通权限运行，而安装目录下的 `downloads\` 因权限不足无法写入，可以右键“以管理员身份运行”，或在有写权限的目录下使用绿色版。

## 本地编译

### 依赖环境

- Windows 10 / 11（64 位）
- **llvm-mingw**（工具链自带 `clang++` 和 `windres`，编译脚本使用 `clang++ -static` 静态链接，生成不依赖 MinGW 运行时 DLL 的 exe）
- **Inno Setup 7**（本地默认路径 `C:\Program Files\Inno Setup 7\ISCC.exe`，制作安装包时需要）

### 编译可执行文件

在项目根目录运行（输出全部到 `build\`，不会触碰 `dist\`）：

```bat
build.bat
```

生成产物：

- `build\MonsterSirenDownloader.exe`
- `build\CrashRpt.exe`

### 编译带 VLC 的安装包

1. 从官方源下载 `vlc-3.0.24-win64.exe`，放到项目根目录的 **`vendor\`** 文件夹下（`vendor/*.exe` 已被 `.gitignore` 忽略，不会被提交到 Git）：
   - 下载地址：`https://download.videolan.org/pub/videolan/vlc/3.0.24/win64/vlc-3.0.24-win64.exe`
   - 建议同时下载同目录下的 `.sha256` 文件核对完整性。
2. 运行 Inno Setup 7 编译（可通过 `/DMyAppVersion` 指定版本号）：

```bat
"C:\Program Files\Inno Setup 7\ISCC.exe" /DMyAppVersion=1.0.0 installer.iss
```

生成的安装包位于 `installer_output\MonsterSirenDownloader-Setup-1.0.0.exe`（同样已被 gitignore）。
如果 `vendor\` 下没有 VLC 安装包，`installer.iss` 也能正常编译，只是打出的安装包不捆绑 VLC。

## GitHub Actions 自动打包

仓库内已包含工作流 [`.github/workflows/build.yml`](.github/workflows/build.yml)：

- **触发方式**：推送到 `main` / `master`、提交 PR、推送 `v*` 格式的版本标签（如 `v1.0.0`），或在 Actions 页面手动运行。
- **自动化流程**：
  1. 下载 `llvm-mingw` 工具链并运行 `build.bat` 静态编译；
  2. 安装官方 **Inno Setup 7**；
  3. 自动下载官方 VLC 3.0.24 安装包并用官方公布的 **SHA256** 校验哈希（利用 `actions/cache` 缓存，避免每次重复下载），放到 `vendor/`；
  4. 调用 `ISCC.exe` 打包深色中文 perMachine 安装包；
  5. 上传构建产物（Artifact）供随时下载；如果推送的是 `v*` 标签，还会自动创建 GitHub Release 并上传安装包。

## 目录结构

```text
.
├── .github/workflows/build.yml  # CI 自动编译与 Inno 打包工作流
├── src/                         # C++ 源码（界面、下载、元数据、VLC 封装、崩溃处理）
├── build.bat                    # 本地 clang++ 静态编译脚本（输出到 build/）
├── installer.iss                # Inno Setup 7 安装脚本（深色、简体中文、perMachine）
├── .gitignore                   # 忽略音频、exe、编译中间文件与 vendor 安装包
├── Hypergryph-API.md            # 塞壬唱片公开 API 接口整理文档
└── docs/images/                 # README 展示截图
```

## 公开 API 文档

塞壬唱片音乐数据相关接口（歌曲列表、单曲详情、专辑列表、专辑详情、CDN 资源）整理见：

👉 **[Hypergryph-API.md](Hypergryph-API.md)**

## 第三方声明

- 本工具与鹰角网络（Hypergryph）、塞壬唱片官方无关联。所有音乐、专辑封面与歌词的版权归原作者所有，本工具仅供个人学习与播放测试使用，请支持正版音乐。
- 安装包中（可选）捆绑的 VLC 安装包为 **VideoLAN 官方原版未修改安装包**。VLC 使用 **GPL-2.0-or-later** 许可证发布，相关版权归 VideoLAN 及其贡献者所有。
  - VLC官方网站：<https://www.videolan.org/>
  - VLC官方下载与对应源码获取：<https://download.videolan.org/pub/videolan/vlc/3.0.24/win64/>
