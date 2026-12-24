$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$csc = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
if (-not (Test-Path -LiteralPath $csc)) { $csc = Join-Path $env:WINDIR 'Microsoft.NET\Framework\v4.0.30319\csc.exe' }
$out = Join-Path $here 'AIQuotaKeyManager.exe'
$icon = Join-Path $here 'app.ico'
$src = Join-Path $here 'Program.cs'
$photo = Join-Path $here 'PhotoManager.cs'
$wifi = Join-Path $here 'WifiManagerForm.cs'
$guard = Join-Path $here 'GuardManagerForm.cs'
& $csc /nologo /target:winexe /optimize+ /platform:anycpu /codepage:65001 /utf8output /out:$out /win32icon:$icon /r:System.dll /r:System.Core.dll /r:System.Drawing.dll /r:System.Windows.Forms.dll /r:System.Web.Extensions.dll $src $photo $wifi $guard
if ($LASTEXITCODE -ne 0) { throw "csc failed ($LASTEXITCODE)" }
Get-Item -LiteralPath $out | Select-Object FullName,Length,LastWriteTime
