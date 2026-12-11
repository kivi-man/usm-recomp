# usm-recomp: incremental build in the VS dev shell (no configure); output in logs/build_last.txt
& 'C:\Program Files\Microsoft Visual Studio\2022\Professional\Common7\Tools\Launch-VsDevShell.ps1' -Arch amd64 -SkipAutomaticLocation 2>$null | Out-Null
$env:PATH = 'C:\Program Files\LLVM\bin;' + $env:PATH
Set-Location (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
cmake --build build 2>&1 | Out-File -Encoding utf8 logs\build_last.txt
$code = $LASTEXITCODE
Select-String -Path logs\build_last.txt -Pattern " error:|FAILED" | Select-Object -First 15 | ForEach-Object { $_.Line }
"build exit $code"
exit $code
