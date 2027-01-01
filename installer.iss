; Inno Setup 7 安装脚本：塞壬唱片音乐下载器
; 要求：Inno Setup 7，简体中文界面，强制深色模式（modern dark），按计算机安装（perMachine，需管理员权限）

#ifndef MyAppVersion
  #define MyAppVersion "1.0.0"
#endif

#define MyAppName "塞壬唱片音乐下载器"
#define MyAppExeName "MonsterSirenDownloader.exe"
#define MyAppPublisher "Monster Siren Downloader"

[Setup]
AppId={{B7E2D4A1-5C3F-4E8B-9A61-3D8F2C41A90B}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
; perMachine：安装到所有用户公共程序目录，并以管理员权限安装
PrivilegesRequired=admin
DefaultDirName={autopf}\MonsterSirenDownloader
DefaultGroupName={#MyAppName}
UninstallDisplayIcon={app}\{#MyAppExeName}
; 强制现代深色模式（Inno Setup 7 语法）
WizardStyle=modern dark
WizardSizePercent=120,120
; 简体中文
ShowLanguageDialog=no
LanguageDetectionMethod=none
; 仅允许 64 位 Windows 安装到 64 位 Program Files
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; 输出到独立目录，不触碰 dist
OutputDir=installer_output
OutputBaseFilename=MonsterSirenDownloader-Setup-{#MyAppVersion}
Compression=lzma2/ultra64
SolidCompression=yes
UsePreviousAppDir=yes
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "chinesesimplified"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"

#if FileExists("vendor\vlc-3.0.24-win64.exe")
  #define HasBundledVlc "1"
#else
  #pragma message "未找到 vendor\vlc-3.0.24-win64.exe，本安装包将不捆绑 VLC（可由 CI 下载后放入 vendor）"
#endif

[Tasks]
Name: "desktopicon"; Description: "在桌面创建快捷方式"; GroupDescription: "附加图标："
#ifdef HasBundledVlc
Name: "installvlc"; Description: "同时安装 VLC 播放组件（用于歌曲试听，推荐勾选）"; GroupDescription: "播放组件依赖（已安装 VLC 的电脑会自动跳过）："; Flags: checkedonce
#endif

[Files]
Source: "build\MonsterSirenDownloader.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "build\CrashRpt.exe"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\卸载 {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{commondesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

#ifdef HasBundledVlc
[Files]
Source: "vendor\vlc-3.0.24-win64.exe"; DestDir: "{tmp}"; Flags: ignoreversion; Tasks: installvlc

[Code]
function ShouldInstallVLC: Boolean;
begin
  { 64 位、32 位或当前用户安装过官方 VLC（注册表存在）都直接跳过，不覆盖用户现有 VLC }
  if RegKeyExists(HKLM64, 'SOFTWARE\VideoLAN\VLC') or
     RegKeyExists(HKLM32, 'SOFTWARE\VideoLAN\VLC') or
     RegKeyExists(HKCU, 'SOFTWARE\VideoLAN\VLC') then
    Result := False
  else
    Result := True;
end;
#endif

[Run]
#ifdef HasBundledVlc
; 不加 postinstall：在安装阶段静默运行官方 VLC 安装器（NSIS 静默参数为大写 /S）并等待结束
; {tmp} 目录会由安装程序退出时自动清理
Filename: "{tmp}\vlc-3.0.24-win64.exe"; Parameters: "/S"; StatusMsg: "正在安装 VLC 播放组件（约需半分钟）..."; Tasks: installvlc; Check: ShouldInstallVLC
#endif
Filename: "{app}\{#MyAppExeName}"; Description: "安装完成后启动 {#MyAppName}"; Flags: nowait postinstall skipifsilent
