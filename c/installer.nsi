; POJIA STUDIO — NSIS 安装包（MUI2 向导，仿 electron-builder / ARTEX 版式）
; 编译： makensis /DAPP_VER=1.0.2 /DAPP_BUILD=22 /DSTAGE=... installer.nsi

Unicode true
SetCompressor /SOLID lzma
SetCompressorDictSize 32

!include "MUI2.nsh"
!include "nsDialogs.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "WinVer.nsh"
!include "x64.nsh"

!ifndef APP_VER
  !define APP_VER "1.0.2"
!endif
!ifndef APP_BUILD
  !define APP_BUILD "22"
!endif
!ifndef STAGE
  !define STAGE "C:\Users\Public\pojia-nsis\app"
!endif
!ifndef OUTDIR
  !define OUTDIR "C:\Users\Public\pojia-nsis"
!endif
!ifndef ICONFILE
  !define ICONFILE "C:\Users\Public\pojia-nsis\pojia.ico"
!endif

!define APP_NAME    "POJIA STUDIO"
!define APP_DESC    "POJIA STUDIO - 一键破甲"
!define APP_ID      "POJIA-STUDIO"
!define APP_PUB     "POJIA STUDIO"
!define APP_URL     "https://github.com/StanlFeek/pojia-studio"
!define UNINST_KEY  "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_ID}"
!define REG_KEY     "Software\${APP_ID}"

Name "${APP_NAME}"
OutFile "${OUTDIR}\POJIA-STUDIO-Setup-${APP_VER}-x64.exe"
BrandingText "${APP_NAME} ${APP_VER}"

InstallDir "$LOCALAPPDATA\Programs\${APP_ID}"
InstallDirRegKey HKCU "${REG_KEY}" "InstallDir"
RequestExecutionLevel user

VIProductVersion "${APP_VER}.0"
VIAddVersionKey /LANG=2052 "ProductName"     "${APP_NAME}"
VIAddVersionKey /LANG=2052 "FileDescription" "${APP_DESC}"
VIAddVersionKey /LANG=2052 "CompanyName"     "${APP_PUB}"
VIAddVersionKey /LANG=2052 "FileVersion"     "${APP_VER}.${APP_BUILD}"
VIAddVersionKey /LANG=2052 "ProductVersion"  "${APP_VER}"
VIAddVersionKey /LANG=2052 "LegalCopyright"  "MIT License"
VIAddVersionKey /LANG=2052 "Comments"        "QQ 群 1053023889"

!define MUI_ICON   "${ICONFILE}"
!define MUI_UNICON "${ICONFILE}"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_ID}.exe"
!define MUI_FINISHPAGE_RUN_TEXT "运行 ${APP_NAME}(R)"
!define MUI_FINISHPAGE_NOREBOOTSUPPORT
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\使用说明.txt"
!define MUI_FINISHPAGE_SHOWREADME_TEXT "查看使用说明"
!define MUI_FINISHPAGE_SHOWREADME_NOTCHECKED

Page custom pgOptionsCreate pgOptionsLeave

!define MUI_PAGE_HEADER_TEXT "选定安装位置"
!define MUI_PAGE_HEADER_SUBTEXT "选定 ${APP_NAME} 要安装的文件夹。"
!define MUI_DIRECTORYPAGE_TEXT_TOP "安装程序将把 ${APP_NAME} 安装到下面的文件夹。若要安装到其他文件夹，请单击「浏览」并选择另一个文件夹，或者直接键入路径。"
!define MUI_DIRECTORYPAGE_TEXT_DESTINATION "目标文件夹"
!define MUI_DIRECTORYPAGE_VARIABLE $INSTDIR
!insertmacro MUI_PAGE_DIRECTORY
!ifdef MUI_PAGE_HEADER_TEXT
!undef MUI_PAGE_HEADER_TEXT
!endif
!ifdef MUI_PAGE_HEADER_SUBTEXT
!undef MUI_PAGE_HEADER_SUBTEXT
!endif

!define MUI_PAGE_HEADER_TEXT "正在安装"
!define MUI_PAGE_HEADER_SUBTEXT "正在安装 ${APP_NAME}，请稍候。"
!define MUI_INSTFILESPAGE_COLORS "000000 F0F0F0"
!insertmacro MUI_PAGE_INSTFILES
!ifdef MUI_PAGE_HEADER_TEXT
!undef MUI_PAGE_HEADER_TEXT
!endif
!ifdef MUI_PAGE_HEADER_SUBTEXT
!undef MUI_PAGE_HEADER_SUBTEXT
!endif

!ifndef WELCOMEBMP
  !define WELCOMEBMP ""
!endif
!if "${WELCOMEBMP}" != ""
  !define MUI_WELCOMEFINISHPAGE_BITMAP "${WELCOMEBMP}"
!endif
!define MUI_PAGE_HEADER_TEXT "正在完成 ${APP_NAME} 安装"
!define MUI_PAGE_HEADER_SUBTEXT "${APP_NAME} 已安装到你的电脑上。"
!insertmacro MUI_PAGE_FINISH
!ifdef MUI_PAGE_HEADER_TEXT
!undef MUI_PAGE_HEADER_TEXT
!endif
!ifdef MUI_PAGE_HEADER_SUBTEXT
!undef MUI_PAGE_HEADER_SUBTEXT
!endif

!define MUI_PAGE_HEADER_TEXT "卸载 ${APP_NAME}"
!define MUI_PAGE_HEADER_SUBTEXT "正在从你的电脑上移除 ${APP_NAME}。"
!insertmacro MUI_UNPAGE_CONFIRM
!ifdef MUI_PAGE_HEADER_TEXT
!undef MUI_PAGE_HEADER_TEXT
!endif
!ifdef MUI_PAGE_HEADER_SUBTEXT
!undef MUI_PAGE_HEADER_SUBTEXT
!endif
!insertmacro MUI_UNPAGE_INSTFILES
!ifdef MUI_PAGE_HEADER_TEXT
!undef MUI_PAGE_HEADER_TEXT
!endif
!ifdef MUI_PAGE_HEADER_SUBTEXT
!undef MUI_PAGE_HEADER_SUBTEXT
!endif
!insertmacro MUI_UNPAGE_FINISH
!ifdef MUI_PAGE_HEADER_TEXT
!undef MUI_PAGE_HEADER_TEXT
!endif
!ifdef MUI_PAGE_HEADER_SUBTEXT
!undef MUI_PAGE_HEADER_SUBTEXT
!endif

!insertmacro MUI_LANGUAGE "SimpChinese"

Var IsAllUsers
Var OptName
Var OptHint
Var OptResumed
Var HintText
Var CBall
Var CBuser

; ---------------- 安装选项页 ----------------

Function pgOptionsCreate
  ${If} ${Silent}
    Abort
  ${EndIf}
  ${If} $OptResumed == "1"
    Abort
  ${EndIf}

  !insertmacro MUI_HEADER_TEXT "安装选项" "为哪位用户安装该应用？"

  ${If} $IsAllUsers == "1"
    StrCpy $INSTDIR "$PROGRAMFILES64\${APP_ID}"
    StrCpy $R2 "1"
  ${Else}
    StrCpy $R2 "0"
  ${EndIf}

  nsDialogs::Create 1018
  Pop $0
  ${If} $0 == error
    Abort
  ${EndIf}

  ${NSD_CreateLabel} 0 0 100% 22u "请选择 ${APP_NAME} 的安装范围。"
  Pop $0

  ${NSD_CreateRadioButton} 0 26u 100% 12u "为使用这台电脑的任何人安装（所有用户）"
  Pop $CBall
  ${NSD_CreateRadioButton} 0 44u 100% 12u "仅为我安装（$OptName）"
  Pop $CBuser

  ${NSD_CreateLabel} 0 68u 100% 40u "$OptHint"
  Pop $HintText
  SetCtlColors $HintText 0x666666 transparent

  ${If} $R2 == "1"
    ${NSD_Check} $CBall
  ${Else}
    ${NSD_Check} $CBuser
  ${EndIf}

  GetDlgItem $0 $HWNDPARENT 1
  SendMessage $0 ${WM_SETTEXT} 0 "STR:下一步(N) >"

  nsDialogs::Show
FunctionEnd

Function pgOptionsLeave
  ${NSD_GetState} $CBall $0
  ${If} $0 == ${BST_CHECKED}
    StrCpy $IsAllUsers "1"
    Call IsAdmin
    Pop $1
    ${If} $1 != "Admin"
      ; 需要提权：以 runas 复起自己，带 /allusers
      ${If} ${Silent}
        SetErrorLevel 5
        Quit
      ${EndIf}
      ExecShell "runas" "$EXEPATH" "/allusers" SW_SHOWNORMAL
      Quit
    ${EndIf}
    SetShellVarContext all
    StrCpy $INSTDIR "$PROGRAMFILES64\${APP_ID}"
  ${Else}
    StrCpy $IsAllUsers "0"
    SetShellVarContext current
    StrCpy $INSTDIR "$LOCALAPPDATA\Programs\${APP_ID}"
  ${EndIf}
FunctionEnd

; ---------------- 帮助函数 ----------------

Function IsAdmin
  UserInfo::GetAccountType
  Pop $0
  ${If} $0 == "Admin"
    Push "Admin"
  ${Else}
    Push "User"
  ${EndIf}
FunctionEnd

Function .onInit
  ; 64 位目录展开
  ${If} ${RunningX64}
    SetRegView 64
  ${EndIf}

  StrCpy $IsAllUsers "0"
  StrCpy $OptResumed "0"
  ReadEnvStr $OptName "USERNAME"

  ; 已存在安装：沿用它的范围
  ReadRegStr $0 HKLM "${REG_KEY}" "InstallDir"
  ${If} $0 != ""
    StrCpy $IsAllUsers "1"
    StrCpy $INSTDIR "$0"
    StrCpy $OptHint "已经存在一个安装到本机的安装（$0）。继续将覆盖原有文件，配置与备份会保留。"
  ${Else}
    ReadRegStr $0 HKCU "${REG_KEY}" "InstallDir"
    ${If} $0 != ""
      StrCpy $INSTDIR "$0"
      StrCpy $OptHint "已经存在一个安装到当前用户的安装（$0）。继续将覆盖原有文件，配置与备份会保留。"
    ${Else}
      StrCpy $OptHint "目标文件夹：$LOCALAPPDATA\Programs\${APP_ID}"
    ${EndIf}
  ${EndIf}

  ${GetParameters} $R0
  ${GetOptions} $R0 "/allusers" $R1
  ${IfNot} ${Errors}
    StrCpy $IsAllUsers "1"
    StrCpy $OptResumed "1"
    SetShellVarContext all
    StrCpy $INSTDIR "$PROGRAMFILES64\${APP_ID}"
  ${EndIf}
FunctionEnd

Function .onInstSuccess
FunctionEnd

; ---------------- 安装 ----------------

Section "install" SecInstall
  SetShellVarContext current
  ${If} $IsAllUsers == "1"
    SetShellVarContext all
  ${EndIf}

  ; 关掉正在运行的程序，避免文件占用
  ExecWait '"$SYSDIR\cmd.exe" /c taskkill /IM "${APP_ID}.exe" /F >nul 2>nul'

  SetOutPath "$INSTDIR"
  File "/oname=${APP_ID}.exe" "C:\Users\Public\pojia-nsis\${APP_ID}.exe"
  File "/oname=使用说明.txt" "C:\Users\Public\pojia-nsis\使用说明.txt"

  SetOutPath "$INSTDIR\app"
  File /r "${STAGE}\*.*"

  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\Uninstall.exe"

  ; 快捷方式
  CreateDirectory "$SMPROGRAMS\${APP_NAME}"
  CreateShortCut "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" "$INSTDIR\${APP_ID}.exe" "" "$INSTDIR\${APP_ID}.exe" 0 SW_SHOWNORMAL "" "${APP_DESC}"
  CreateShortCut "$SMPROGRAMS\${APP_NAME}\卸载 ${APP_NAME}.lnk" "$INSTDIR\Uninstall.exe" "" "$INSTDIR\Uninstall.exe" 0
  CreateShortCut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\${APP_ID}.exe" "" "$INSTDIR\${APP_ID}.exe" 0 SW_SHOWNORMAL "" "${APP_DESC}"

  ; 注册表
  ${If} $IsAllUsers == "1"
    WriteRegStr HKLM "${REG_KEY}" "InstallDir" "$INSTDIR"
    WriteRegStr HKLM "${REG_KEY}" "AllUsers" "1"
    WriteRegStr HKLM "${REG_KEY}" "Version" "${APP_VER}"
    WriteRegStr HKLM "${UNINST_KEY}" "DisplayName" "${APP_NAME} — 一键破甲"
    WriteRegStr HKLM "${UNINST_KEY}" "DisplayVersion" "${APP_VER}"
    WriteRegStr HKLM "${UNINST_KEY}" "Publisher" "${APP_PUB}"
    WriteRegStr HKLM "${UNINST_KEY}" "URLInfoAbout" "${APP_URL}"
    WriteRegStr HKLM "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\${APP_ID}.exe"
    WriteRegStr HKLM "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKLM "${UNINST_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKLM "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegDWORD HKLM "${UNINST_KEY}" "NoModify" 1
    WriteRegDWORD HKLM "${UNINST_KEY}" "NoRepair" 1
  ${Else}
    WriteRegStr HKCU "${REG_KEY}" "InstallDir" "$INSTDIR"
    WriteRegStr HKCU "${REG_KEY}" "AllUsers" "0"
    WriteRegStr HKCU "${REG_KEY}" "Version" "${APP_VER}"
    WriteRegStr HKCU "${UNINST_KEY}" "DisplayName" "${APP_NAME} — 一键破甲"
    WriteRegStr HKCU "${UNINST_KEY}" "DisplayVersion" "${APP_VER}"
    WriteRegStr HKCU "${UNINST_KEY}" "Publisher" "${APP_PUB}"
    WriteRegStr HKCU "${UNINST_KEY}" "URLInfoAbout" "${APP_URL}"
    WriteRegStr HKCU "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\${APP_ID}.exe"
    WriteRegStr HKCU "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINST_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegDWORD HKCU "${UNINST_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINST_KEY}" "NoRepair" 1
  ${EndIf}

  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  ${If} $IsAllUsers == "1"
    WriteRegDWORD HKLM "${UNINST_KEY}" "EstimatedSize" $0
  ${Else}
    WriteRegDWORD HKCU "${UNINST_KEY}" "EstimatedSize" $0
  ${EndIf}

  ; 卸载时留一份安装范围，供卸载器判断上下文
  WriteINIStr "$INSTDIR\install.ini" "setup" "allusers" "$IsAllUsers"
  WriteINIStr "$INSTDIR\install.ini" "setup" "version" "${APP_VER}"
SectionEnd

; ---------------- 卸载 ----------------

Function un.onInit
  ${If} ${RunningX64}
    SetRegView 64
  ${EndIf}
  SetShellVarContext current
  ReadINIStr $0 "$INSTDIR\install.ini" "setup" "allusers"
  ${If} $0 == "1"
    SetShellVarContext all
  ${EndIf}
FunctionEnd

Section "Uninstall"
  ExecWait '"$SYSDIR\cmd.exe" /c taskkill /IM "${APP_ID}.exe" /F >nul 2>nul'

  Delete "$DESKTOP\${APP_NAME}.lnk"
  Delete "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk"
  Delete "$SMPROGRAMS\${APP_NAME}\卸载 ${APP_NAME}.lnk"
  RMDir "$SMPROGRAMS\${APP_NAME}"

  RMDir /r "$INSTDIR\app"
  RMDir /r "$INSTDIR\locales"
  Delete "$INSTDIR\${APP_ID}.exe"
  Delete "$INSTDIR\使用说明.txt"
  Delete "$INSTDIR\install.ini"

  DeleteRegKey HKLM "${UNINST_KEY}"
  DeleteRegKey HKCU "${UNINST_KEY}"
  DeleteRegKey HKLM "${REG_KEY}"
  DeleteRegKey HKCU "${REG_KEY}"

  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"

  ; 用户数据（配置、备份、缓存）默认保留；静默卸载也保留
  ${IfNot} ${Silent}
    MessageBox MB_YESNO|MB_ICONQUESTION "是否同时删除本地数据（注入备份、组件开关、日志）？$\r$\n位置：$LOCALAPPDATA\${APP_ID}" IDNO skipdata
    RMDir /r "$LOCALAPPDATA\${APP_ID}"
    skipdata:
  ${EndIf}
SectionEnd
