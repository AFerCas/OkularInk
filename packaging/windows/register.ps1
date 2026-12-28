# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Start menu shortcut and "Open with" entry for the current user. No admin rights needed,
# the default PDF app is not changed.
#
#   powershell -ExecutionPolicy Bypass -File register.ps1              register
#   powershell -ExecutionPolicy Bypass -File register.ps1 -Uninstall   remove again
[CmdletBinding()]
param(
    [switch]$Uninstall,
    [string]$Exe,
    [string]$StartMenu = [Environment]::GetFolderPath('Programs')
)
$ErrorActionPreference = 'Stop'
# not a default value above: Windows PowerShell started with -File does not know $PSScriptRoot there yet
if (-not $Exe) { $Exe = Join-Path $PSScriptRoot 'bin\okularink.exe' }

$appId = 'OkularInk.OkularInk' # same as in shell/main.cpp
$progId = 'OkularInk.pdf'
$shortcut = Join-Path $StartMenu 'OkularInk.lnk'
$classes = 'Software\Classes'
$hkcu = [Microsoft.Win32.Registry]::CurrentUser

function Set-RegValue([string]$Key, [string]$Name, [string]$Value) {
    $k = $hkcu.CreateSubKey($Key)
    $k.SetValue($Name, $Value)
    $k.Close()
}

if ($Uninstall) {
    if (Test-Path -LiteralPath $shortcut) { Remove-Item -LiteralPath $shortcut }
    $hkcu.DeleteSubKeyTree("$classes\$progId", $false)
    $hkcu.DeleteSubKeyTree("$classes\Applications\okularink.exe", $false)
    $k = $hkcu.OpenSubKey("$classes\.pdf\OpenWithProgids", $true)
    if ($k) {
        $k.DeleteValue($progId, $false)
        $k.Close()
    }
    Write-Host 'OkularInk: Start menu shortcut and "Open with" entry removed.'
    return
}

if (-not (Test-Path -LiteralPath $Exe)) { throw "okularink.exe not found: $Exe" }
$Exe = (Resolve-Path -LiteralPath $Exe).Path
$command = "`"$Exe`" `"%1`""

# "Open with": only additions, the default value of .pdf and the user's choice stay as they are
Set-RegValue "$classes\$progId" '' 'PDF document (OkularInk)'
Set-RegValue "$classes\$progId\DefaultIcon" '' "$Exe,0"
Set-RegValue "$classes\$progId\shell\open\command" '' $command
Set-RegValue "$classes\$progId\Application" 'ApplicationName' 'OkularInk'
Set-RegValue "$classes\.pdf\OpenWithProgids" $progId ''
Set-RegValue "$classes\Applications\okularink.exe" 'FriendlyAppName' 'OkularInk'
Set-RegValue "$classes\Applications\okularink.exe\shell\open\command" '' $command
Set-RegValue "$classes\Applications\okularink.exe\SupportedTypes" '.pdf' ''

# Start menu shortcut
$link = (New-Object -ComObject WScript.Shell).CreateShortcut($shortcut)
$link.TargetPath = $Exe
$link.WorkingDirectory = Split-Path -Parent $Exe
$link.IconLocation = "$Exe,0"
$link.Description = 'OkularInk'
$link.Save()

# Give the shortcut the AppUserModelID of the program, so that a pinned icon and the window belong together
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;

public static class OkularInkShortcut
{
    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    struct PropertyKey { public Guid fmtid; public uint pid; }

    [StructLayout(LayoutKind.Sequential)]
    struct PropVariant { public ushort vt; public ushort r1, r2, r3; public IntPtr p; public IntPtr p2; }

    [ComImport, Guid("886D8EEB-8CF2-4446-8D02-CDBA1DBDCF99"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IPropertyStore
    {
        void GetCount(out uint count);
        void GetAt(uint index, out PropertyKey key);
        void GetValue(ref PropertyKey key, out PropVariant value);
        void SetValue(ref PropertyKey key, ref PropVariant value);
        void Commit();
    }

    public static void SetAppId(string path, string appId)
    {
        object link = Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("00021401-0000-0000-C000-000000000046")));
        IPersistFile file = (IPersistFile)link;
        file.Load(path, 2); // read and write
        PropertyKey key = new PropertyKey { fmtid = new Guid("9F4C2855-9F79-4B39-A8D0-E1D42DE1D5F3"), pid = 5 };
        PropVariant value = new PropVariant { vt = 31, p = Marshal.StringToCoTaskMemUni(appId) }; // VT_LPWSTR
        try
        {
            IPropertyStore store = (IPropertyStore)link;
            store.SetValue(ref key, ref value);
            store.Commit();
            file.Save(path, true);
        }
        finally
        {
            Marshal.FreeCoTaskMem(value.p);
            Marshal.ReleaseComObject(link);
        }
    }
}
'@
[OkularInkShortcut]::SetAppId($shortcut, $appId)

Write-Host "OkularInk: added to the Start menu and to 'Open with' for PDF files."
