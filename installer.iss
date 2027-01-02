; Inno Setup 7 安装脚本：塞壬唱片音乐下载器
; 要求：Inno Setup 7，简体中文界面，强制深色模式（modern dark），按计算机安装（perMachine，需管理员权限）

#ifndef MyAppVersion
  #define MyAppVersion "1.0.0"
#endif

; 自动构建后缀，例如 "-autoBuild01"（由 CI 传入；本地编译时为空）
#ifndef MyAppBuild
  #define MyAppBuild ""
#endif

#define MyAppName "塞壬唱片音乐下载器"
#define MyAppExeName "MonsterSirenDownloader.exe"
#define MyAppPublisher "Monster Siren Downloader"

[Setup]
AppId={{B7E2D4A1-5C3F-4E8B-9A61-3D8F2C41A90B}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}{#MyAppBuild}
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
OutputBaseFilename=MonsterSirenDownloader-Setup-{#MyAppVersion}{#MyAppBuild}
Compression=lzma2/ultra64
SolidCompression=yes
; 极限压缩：fast bytes 拉到上限 273，内部数据最高压缩
LZMANumFastBytes=273
InternalCompressLevel=max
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

#if FileExists("build\7za.exe")
[Files]
Source: "build\7za.exe"; DestDir: "{app}"; Flags: ignoreversion
#endif

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\卸载 {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{commondesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

#ifdef HasBundledVlc
[Files]
Source: "vendor\vlc-3.0.24-win64.exe"; DestDir: "{tmp}"; Flags: ignoreversion; Tasks: installvlc
#endif

[Registry]
; 记录用户选择的下载目录，程序启动时从注册表读取（避免装到 Program Files 后无写入权限）
Root: HKLM; Subkey: "SOFTWARE\MonsterSirenDownloader"; ValueType: string; ValueName: "DownloadDir"; ValueData: "{code:GetDownloadDir}"; Flags: uninsdeletevalue

[Code]
var
  DownloadDirPage: TInputDirWizardPage;

procedure InitializeWizard;
begin
  { 自定义下载目录页：允许装到任意可写目录（默认 公共音乐\塞壬唱片） }
  DownloadDirPage := CreateInputDirPage(wpSelectProgramGroup, '选择下载目录',
    '歌曲、歌词与 ZIP 压缩包将保存到哪个目录？',
    '安装目录位于 Program Files 时没有写入权限，因此下载目录需要单独指定。' + #13#10 +
    '建议选择非系统盘（例如 D:\Music\塞壬唱片）。直接点“下一步”即使用下方默认目录。',
    False, '新建文件夹');
  DownloadDirPage.Add('下载目录：');
  DownloadDirPage.Values[0] := ExpandConstant('{commondocs}\Music\塞壬唱片');
end;

function GetDownloadDir(Param: String): String;
begin
  if Assigned(DownloadDirPage) and (DownloadDirPage.Values[0] <> '') then
    Result := DownloadDirPage.Values[0]
  else
    Result := ExpandConstant('{commondocs}\Music\塞壬唱片');
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if Assigned(DownloadDirPage) and (CurPageID = DownloadDirPage.ID) then begin
    if DownloadDirPage.Values[0] = '' then begin
      MsgBox('请先选择下载目录。', mbError, MB_OK);
      Result := False;
      Exit;
    end;
    if not DirExists(DownloadDirPage.Values[0]) then begin
      if not ForceDirectories(DownloadDirPage.Values[0]) then begin
        MsgBox('无法创建目录：' + DownloadDirPage.Values[0] + #13#10 + '请换一个可写入的位置。', mbError, MB_OK);
        Result := False;
      end;
    end;
  end;
end;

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

[Run]
#ifdef HasBundledVlc
; 不加 postinstall：在安装阶段静默运行官方 VLC 安装器（NSIS 静默参数为大写 /S）并等待结束
; {tmp} 目录会由安装程序退出时自动清理
Filename: "{tmp}\vlc-3.0.24-win64.exe"; Parameters: "/S"; StatusMsg: "正在安装 VLC 播放组件（约需半分钟）..."; Tasks: installvlc; Check: ShouldInstallVLC
#endif
Filename: "{app}\{#MyAppExeName}"; Description: "安装完成后启动 {#MyAppName}"; Flags: nowait postinstall skipifsilent
