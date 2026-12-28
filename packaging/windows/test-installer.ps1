# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Installs, opens a PDF, installs again, uninstalls. Meant for a fresh machine (GitHub Actions):
# it replaces the Start menu entry of an OkularInk that is already there.
param(
    [Parameter(Mandatory)][string]$Setup,
    [Parameter(Mandatory)][string]$Pdf,
    [Parameter(Mandatory)][string]$Screenshot
)
$ErrorActionPreference = 'Stop'
if (-not $env:CI) { throw 'Only for a test machine: this removes the OkularInk entries of the current user.' }
$folder = "$env:LOCALAPPDATA\Programs\OkularInk"
$exe = "$folder\bin\okularink.exe"
$link = Join-Path ([Environment]::GetFolderPath('Programs')) 'OkularInk.lnk'
$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\OkularInk'
$Pdf = (Resolve-Path $Pdf).Path

function Assert([bool]$Ok, [string]$What) { if ($Ok) { "ok: $What" } else { throw "FAILED: $What" } }
function Install-Setup { (Start-Process $Setup '/S' -Wait -PassThru).ExitCode }

$code = Install-Setup
if ($code -ne 0) {
    "exit code of the installer: $code (meaning: installer.nsi, SetErrorLevel)"
    "files: $(@(Get-ChildItem $folder -Recurse -File -ErrorAction SilentlyContinue).Count)"
    Get-ChildItem $folder -ErrorAction SilentlyContinue | Format-Table Name, Length | Out-String
    if (Test-Path "$folder\register.ps1") {
        foreach ($bits in 'SysWOW64', 'System32') {
            "register.ps1 in $bits"
            & "$env:windir\$bits\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "$folder\register.ps1" 2>&1 | Out-String
            "exit code: $LASTEXITCODE"
        }
    }
}
Assert ($code -eq 0) 'installs'
Assert (Test-Path $exe) 'program is there'
Assert (Test-Path $link) 'Start menu entry'
Assert (Test-Path $key) 'entry in the list of installed apps'
Assert ((Get-ItemProperty 'HKCU:\Software\Classes\.pdf\OpenWithProgids').PSObject.Properties.Name -contains 'OkularInk.pdf') 'Open with'

$app = Start-Process $exe "`"$Pdf`"" -PassThru
Start-Sleep 25
$app.Refresh()
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
$area = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$image = [System.Drawing.Bitmap]::new($area.Width, $area.Height)
[System.Drawing.Graphics]::FromImage($image).CopyFromScreen(0, 0, 0, 0, $image.Size)
$image.Save((Join-Path (Get-Location) $Screenshot))
Assert (-not $app.HasExited) 'still running after 25 s'
"window: $($app.MainWindowTitle)"
Assert ($app.MainWindowTitle -like '*file1*') 'the window shows the PDF'
Assert ($app.Modules.ModuleName -contains 'okularGenerator_poppler.dll') 'PDF plugin loaded'

Assert ((Install-Setup) -ne 0) 'refuses to install while the program is open'
Assert (Test-Path $exe) 'and leaves it alone'
$app.Kill()
$app.WaitForExit()
Start-Sleep 2
Set-Content "$folder\mine.txt" 'a file of the user'
Assert ((Install-Setup) -eq 0) 'installs over the old version'

Start-Process "$folder\Uninstall.exe" '/S' -Wait
for ($i = 0; $i -lt 60 -and (Test-Path $key); $i++) { Start-Sleep 1 } # the uninstaller goes on in a copy of itself
Assert (-not (Test-Path $exe)) 'program is gone'
Assert (-not (Test-Path $link)) 'Start menu entry is gone'
Assert (-not (Test-Path $key)) 'entry in the list of installed apps is gone'
Assert (Test-Path "$folder\mine.txt") 'a file of the user is kept'
