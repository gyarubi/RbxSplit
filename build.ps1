# Builds test.exe and RbxSplit.exe into gui\dist (compiling in parallel), and runs the tests.
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$env:PATH = "$root\toolchain\w64devkit\bin;$env:PATH"
$im = "$root\third_party\imgui"
$obj = "$root\obj"
New-Item -ItemType Directory -Force $obj, "$root\dist" | Out-Null
$common = "`"-ffile-prefix-map=$root=.`" -std=c++20 -O2 -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DNOMINMAX `"-I$im`" `"-I$im\backends`""
$limit = [Math]::Max(1, [Math]::Min(6, [Environment]::ProcessorCount - 2))

$work = @(
    @{ Name = 'main'; Args = "$common -Wall -Wextra -c `"$root\main.cpp`" -o `"$obj\main.o`"" }
    @{ Name = 'test'; Args = "$common -Wall -Wextra `"$root\test.cpp`" -o `"$obj\test.exe`" -static -lws2_32" }
)
$objs = @("$obj\main.o")
foreach ($f in 'imgui', 'imgui_draw', 'imgui_tables', 'imgui_widgets', 'backends\imgui_impl_win32', 'backends\imgui_impl_dx11') {
    $n = Split-Path $f -Leaf
    $objs += "$obj\$n.o"
    if (-not (Test-Path "$obj\$n.o")) { $work += @{ Name = $n; Args = "$common -w -c `"$im\$f.cpp`" -o `"$obj\$n.o`"" } }
}
$running = @()
foreach ($w in $work) {
    while (@($running | Where-Object { -not $_.P.HasExited }).Count -ge $limit) { Start-Sleep -Milliseconds 100 }
    $p = Start-Process g++.exe -ArgumentList $w.Args -PassThru -NoNewWindow -RedirectStandardError "$obj\$($w.Name).log"
    $null = $p.Handle
    $running += @{ Name = $w.Name; P = $p }
}
foreach ($r in $running) {
    $r.P.WaitForExit()
    Get-Content "$obj\$($r.Name).log"
    if ($r.P.ExitCode) { throw "$($r.Name) failed to compile" }
}
& "$obj\test.exe"
if ($LASTEXITCODE) { throw 'tests failed' }
& g++.exe @objs -o "$root\dist\RbxSplit.exe" -static -s -municode -mwindows -ld3d11 -ldxgi -ld3dcompiler -ldwmapi -lgdi32 -lcomdlg32 -lshell32 -lws2_32 -lwinhttp -liphlpapi
if ($LASTEXITCODE) { throw 'link failed' }
Get-Item "$root\dist\RbxSplit.exe" | Select-Object Name, Length