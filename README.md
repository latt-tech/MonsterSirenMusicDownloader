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
- **多线程分片 + 断点续传下载**：下载线程数**按 CPU 逻辑核心数自动分配**（核心数的一半，最少 2 —— 16 核 → 8 线程，4 核 → 2 线程，1~2 核也是 2 线程），界面选项栏会直接显示当前自动分配的线程数。文件按线程数切成多段并行下载，每段各自保存为 `.partN` 分片文件；下载中断后再次下载会与已有分片对比，**只补未完成的部分**，全部完成后自动合并成最终文件。已下载过的歌曲会被直接跳过，不会重复下载。
- **曲目区间筛选**：「曲目区间」输入框支持 `1`、`1,3,5`、`5-8`、`1,3,5-8` 这类写法（留空表示当前列表全部），对「下载当前列表全部」和专辑卡片的「下载专辑」都生效；若超出范围会提示格式错误，不会误下载。
- **同步下载歌词**：勾选「同时下载歌词」后，下载歌曲会把对应 `.lrc` 歌词文件保存到音频文件旁边（同名不同后缀），离线可直接读取。
- **自动打包 ZIP（内置 7za.exe）**：勾选「下载后自动打包 ZIP」后，批量下载完成会自动调用随程序分发的 `7za.exe`，以 **极限压缩（`-mx=9`）** 打包本次下载的音频与歌词，且 **7za 会按 CPU 核心数自动分配压缩线程（`-mmt=on`）**；整专下载时以专辑名命名（如 `Innocence.zip`），保存在下载目录下。
- **崩溃报告器（CrashRpt）**：
  - 仅当主程序发生未处理异常崩溃时，才自动带专用参数拉起 `CrashRpt.exe`；
  - **手动双击 `CrashRpt.exe` 会直接静默退出，不弹任何窗口**；
  - 崩溃报告器界面也是深色中文风格，关闭窗口即取消，不会误触发上报。

## 命令行用法

除图形界面外，也可以直接用命令行批量下载（不带参数或参数无法识别时仍会打开图形界面）：

```bat
MonsterSirenDownloader.exe --list
MonsterSirenDownloader.exe --download 232224 953947 --threads 8 --zip
MonsterSirenDownloader.exe --album "Innocence" --tracks 1,2 --threads 4 --zip
MonsterSirenDownloader.exe --download-all --tracks 1-50 --threads 8
```

| 参数 | 说明 |
|---|---|
| `--list` | 列出全部歌曲（序号、歌名、歌手、CID） |
| `--download <CID...>` | 按歌曲 CID 下载 |
| `--album <专辑名或CID>` | 下载整张专辑（专辑名支持模糊匹配） |
| `--download-all` | 下载全部歌曲 |
| `--tracks <区间>` | 只下载指定曲目区间，如 `1,3,5-8` |
| `--threads <N>` | 每首歌的分片下载线程数（默认按 CPU 核心数自动：核心数一半，最少 2；可手动覆盖） |
| `--zip` | 下载完成后用内置 `7za.exe` 自动打包 ZIP |

## 为什么选择本项目

横向对比了 GitHub 上另外三个塞壬唱片下载工具（信息根据其 README 与仓库公开元数据整理）：

- [Sylvan-Cheng/MSR-Downloader](https://github.com/Sylvan-Cheng/MSR-Downloader)（下称 **MSR-Downloader**）
- [xiongnemo/monster-siren-downloader](https://github.com/xiongnemo/monster-siren-downloader)（下称 **xiongnemo 脚本版**）
- [Meph1sto666/MSRD](https://github.com/Meph1sto666/MSRD)（下称 **MSRD**）

| 功能 | **本项目** | **MSR-Downloader** | **xiongnemo 脚本版** | **MSRD** |
|---|:---:|:---:|:---:|:---:|
| 图形窗口界面（GUI） | ✅ | ❌ | ❌ | ❌ |
| 终端交互界面（TUI） | ❌ | ✅ | ❌ | ❌ |
| 纯命令行参数调用 | ❌ | ✅ | ✅ | ✅ |
| 封面卡片网格浏览 | ✅ | ❌ | ❌ | ❌ |
| 独立「专辑」标签页（全专辑封面） | ✅ | ❌ | ❌ | ❌ |
| 按歌名 / 歌手 / 专辑名搜索 | ✅ | ➖ 仅搜专辑名 | ➖ 仅匹配专辑名或 cid | ❌ |
| 内置在线试听 | ✅ | ❌ | ❌ | ❌ |
| 试听缓存复用（不重复下载） | ✅ | ❌ | ❌ | ❌ |
| 停止试听 / 退出时不删除音频 | ✅ | ➖ 无试听功能 | ➖ 无试听功能 | ✅ 缓存清理保留成品 |
| 下载 / 加载时界面不阻塞 | ✅ | ✅ | ➖ 输出到终端 | ➖ 输出到终端 |
| 单曲下载 | ✅ | ✅ | ✅ | ✅ |
| 整专 / 全量批量下载 | ✅ | ✅ | ✅ | ✅ |
| 断点续传（`.part`） | ✅ | ✅ | ❌ | ❌ |
| 指定曲目区间（如 `1,3,5-8`） | ✅ | ✅ | ❌ | ❌ |
| 配置文件（如 `msr.toml`） | ❌ | ✅ | ❌ | ❌ |
| 自定义目录 / 文件名模板 | ❌ | ✅ | ➖ 固定模板 | ❌ |
| 按专辑自动分文件夹整理 | ❌ | ➖ 可配模板 | ✅ | ➖ |
| 保存歌词文件 | ✅ | ✅ | ❌ | ❌ |
| 内置 7za 自动打包 ZIP | ✅ | ❌ | ❌ | ❌ |
| 写入音频标签（歌手 / 专辑等） | ✅ | ✅ | ✅ | ➖ 未提及 |
| 嵌入专辑封面到音频文件 | ✅ | ✅ | ✅ | ➖ 未提及 |
| 正确显示真实专辑名 | ✅ | ✅ | ✅ | ➖ 未提及 |
| WAV → FLAC 自动转码 | ❌ | ✅ 内置实现 | ✅ 需 ffmpeg | ❌ 可转 mp3 / m4a |
| 无需安装 ffmpeg | ✅ | ✅ | ❌ | ❌ |
| 无需安装 Python | ✅ | ✅ | ❌ | ❌ |
| 一键安装包（.exe 安装向导） | ✅ Inno Setup 7 | ❌ 仅压缩包 | ❌ | ❌ |
| 自动处理试听所需的 VLC | ✅ 可捆绑安装 | ➖ | ➖ | ➖ |
| CI 自动构建产物 | ✅ 含安装包 | ✅ 各平台压缩包 | ❌ | ❌ |
| 崩溃自动捕获与上报 | ✅ | ❌ | ❌ | ❌ |

图例：✅ 支持　❌ 不支持　➖ 不适用 / 情况特殊（见下方说明）

### 无法用勾叉表达的差异

| 项目 | 技术栈 | 界面形态 | 分发方式 | 许可证 |
|---|---|---|---|---|
| **本项目** | C++17 + 原生 Win32，clang++ 静态编译 | 窗口 GUI：封面卡片 + 歌曲/专辑双标签页 | Inno Setup 7 安装包（中文、深色、perMachine）+ 绿色版 exe，Release 自动发布 | 见仓库 |
| **MSR-Downloader** | Rust 为主（少量 Svelte/TS） | 终端 TUI + 完整 CLI | GitHub Release 各平台预编译压缩包，或 `cargo install` | MIT |
| **xiongnemo 脚本版** | Python（`requests` / `mutagen` / `pydub`） | 命令行脚本（`all` / `metadata` / `album`） | 直接运行 `script.py` | 未标注 |
| **MSRD** | Python（含 `setup.bat` / `msrd.bat`） | 命令行控制台（`download` / `convert` / `cache`） | 源码 zip + `setup.bat` 建环境 | 未标注 |

- **断点续传**：本项目与 MSR-Downloader 都支持。本项目把文件切成若干 `.part` 分片（多线程时每个分片独立保存），中断后再次下载会从已下载的字节处继续；MSR-Downloader 为单文件 `.part` 续传。
- **WAV 转码**：MSR-Downloader 为 Rust 内置实现（不依赖外部工具）；xiongnemo 与 MSRD 都依赖系统 PATH 里的 `ffmpeg`；本项目保留官方原始格式（`.wav`/`.flac`/`.mp3`）并直接写入 WAV 的 RIFF id3 标签，不做转码。
- **专辑名问题**：本项目的歌曲接口不返回专辑名，曾导致老版本 Python 方案显示“未知专辑”（其 `/api/album/{cid}` 路径实测 404）；本项目改为用 `/api/albums` 建立 `albumCid → 专辑名` 映射补齐，界面与音频标签都能显示真实专辑名。
- **最近提交时间**（截至 2027-01 查询）：MSR-Downloader 约 2026-06，xiongnemo 约 2026-03，MSRD 约 2026-03；本项目持续更新中。

## 下载与安装

推荐前往仓库的 **Releases** 页面下载安装包：

> 版本号格式为 `v<基础版本>-autoBuildNN`（例如 `v1.0-autoBuild01`）：基础版本取自 tag、手动触发时填写的版本，推 `main` 时默认 `1.0`；**每次发布构建号自动 +1**。
>
> **触发规则**：推送 `main`、推送任意 tag、在 Actions 页面手动运行工作流，都会编译并发布 Release；Pull Request 只编译验证、不发布。注意远端已有的旧 tag 仍指向旧提交，修改工作流后请直接推 `main`（或手动运行），不要为了触发发布去重推旧 tag。

- `MonsterSirenDownloader-Setup-<版本号>.exe`：
  - 基于 **Inno Setup 7** 制作，**简体中文界面 + 强制深色模式**。
  - **极限压缩**：`lzma2/ultra64` + 固实压缩（`SolidCompression`）+ LZMA fast bytes 上限 273，在保持功能不变的前提下把安装包体积压到最小（体积主体是已压缩的 VLC 安装包，无法再显著减小）。
  - **按计算机安装（perMachine）**：默认安装到 `C:\Program Files\MonsterSirenDownloader`，安装时需要管理员权限，快捷方式对全机用户可见。
  - **内置官方原版 VLC 3.0.24 安装包**：默认勾选「同时安装 VLC 播放组件」（用于试听播放）。安装器会先检测系统是否已安装 VLC（检查注册表 `SOFTWARE\VideoLAN\VLC`），**如果已经装过 VLC 会自动跳过，不会覆盖你现有的 VLC**；未安装时会在安装阶段静默运行官方安装器并等待完成。
  - **可自定义下载目录**：向导中有独立的「选择下载目录」页（默认 `C:\Users\Public\Music\塞壬唱片`，可改成任意可写目录，例如 `D:\Music\塞壬唱片`）。因为安装目录在 `Program Files` 下没有写入权限，把歌曲下载到那里会失败，所以下载目录与安装目录分开指定；选择结果写入注册表 `HKLM\SOFTWARE\MonsterSirenDownloader`，程序启动时自动读取。

也可以选择 Release 附件里的绿色版 `MonsterSirenDownloader-Portable-<版本号>.zip`（内含 `MonsterSirenDownloader.exe`、`CrashRpt.exe` 与 `7za.exe`，请让这三个文件保持**同一目录**，否则主程序崩溃时找不到崩溃报告器、也无法自动打包 ZIP；使用绿色版试听前请自行安装 VLC）。绿色版没有安装程序写入的下载目录配置，会自动使用程序所在工作目录下的 `downloads\`。

## 本地缓存与文件位置

| 内容                         | 路径                                             |
| ---------------------------- | ------------------------------------------------ |
| 封面图片缓存                 | `%APPDATA%\monster-siren-downloader\covers\`     |
| 试听音频缓存（复用，不删除） | `%APPDATA%\monster-siren-downloader\preview\`    |
| 歌曲列表缓存                 | `%APPDATA%\monster-siren-downloader\songs.json`  |
| 专辑列表缓存                 | `%APPDATA%\monster-siren-downloader\albums.json` |
| 正式下载的歌曲 / 歌词 / ZIP | **安装时自定义的下载目录**（默认 `C:\Users\Public\Music\塞壬唱片`）；绿色版未配置时用程序当前工作目录下的 `downloads\` |

> **下载目录说明**：安装到 `C:\Program Files\...` 时程序目录没有写入权限，所以安装向导新增了「选择下载目录」页，可自由指定（建议放在非系统盘）。选择结果会写入注册表 `HKLM\SOFTWARE\MonsterSirenDownloader`（`DownloadDir`），程序启动时自动读取并使用该目录；卸载时该键会被清理。
> 绿色版（未安装）没有这个注册表项，则回退为程序工作目录下的 `downloads\`。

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
- `build\7za.exe`（若 `vendor\7za.exe` 存在，编译脚本会自动复制；用于自动打包 ZIP）

> 需要自动打包功能时，从官方 7-Zip Extra 包中取出 `7za.exe` 放到 `vendor\`（同样被 gitignore 忽略）：
> `https://github.com/ip7z/7zip/releases/download/26.07/7z2607-extra.7z`
> 没有它程序仍可正常下载，只是「下载后自动打包 ZIP」不可用。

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
├── vendor/                      # 本地放置 7za.exe / VLC 安装包（不入库，由 CI 下载）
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
