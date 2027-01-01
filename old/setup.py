from cx_Freeze import setup, Executable
import sys

# 基础配置
base = None

if sys.platform == "win32":
    base = "gui"  # 使用GUI模式，不显示控制台

# 可执行文件配置
executables = [
    Executable(
        script="downloader.py",
        base=None,
        target_name="MonsterSirenDownloader.exe",
        icon=None  # 可以添加图标文件路径
    ),
    Executable(
        script="crash_reporter.py",
        base=base,
        target_name="CrashRpt.exe",
        icon="crash.ico"  # 使用crash.ico作为图标
    )
]

# 打包配置
setup(
    name="Monster Siren Downloader",
    version="1.0",
    description="塞壬唱片无损音乐下载器",
    executables=executables,
    options={
        "build_exe": {
            "packages": ["requests", "tkinter", "vlc", "urllib", "json", "os", "argparse", "concurrent.futures", "tqdm", "threading", "tempfile", "mutagen", "traceback", "datetime", "subprocess", "queue"],
            "include_files": ["crash.ico", "crash.png"],
            "include_msvcr": True,  # 包含MSVC运行时
            "build_exe": "dist"  # 设置输出目录为dist
        }
    }
)
