# PERF-GT7-931: one timed helper build for the previous D and the new E renderer.
param([Parameter(Mandatory=$true)][ValidateSet('D90','E','F','G','G2','G3','H','I')][string]$Variant)
$ErrorActionPreference = 'Stop'
if ((git rev-parse HEAD) -cne $env:GITHUB_SHA) { throw 'Wrong checkout' }
# FIX-GT7-927: freeze GitHub's verified v2.6.1 x64 asset digest.
$name = 'PresentMon-2.6.1-x64.exe'
$hash = '809c339627136cb618b1c702a330045614d90bed42a9a4c74f0d817d8142845a'
$tool = "GT7-$Variant"
$dir = "dist/$tool"
$defines = 'GT7_CONSTANTS,GT7_NATIVE_INPUTS,GT7_LONG_CAPTURE'
if ($Variant -eq 'E') { $defines += ',GT7_EXTENDED_INPUTS' }
# PERF-GT7-932: same capture duration and pinned PresentMon as D90/E.
if ($Variant -in @('F','G','G2','G3','H','I')) { $defines += ',GT7_TESS_FRAGMENT' }
# DIAG-GT7-933: same pinning, distinct build and QPC columns.
if ($Variant -in @('G','G2','G3')) { $defines += ',GT7_PASS_PROFILE' }
# PERF-GT7-935: Release-only H A/B tool. No Vulkan profiler in this flavor.
if ($Variant -in @('H','I')) { $defines += ',GT7_HOT_COLOUR' }
# DIAG-GT7-941: H plus the separate profiling tool.
if ($Variant -eq 'G3') { $defines += ',GT7_HOT_COLOUR,GT7_CROWD_PROFILE' }
if ($Variant -eq 'I') { $defines += ',GT7_UNIFORM_FLAT' }
New-Item -ItemType Directory -Force $dir | Out-Null
function Get-Verified([string]$url, [string]$file, [string]$expected) {
    Invoke-WebRequest -Uri $url -OutFile "$dir/$file" -MaximumRetryCount 2
    if ((Get-FileHash -Algorithm SHA256 "$dir/$file").Hash -ne $expected) { throw "Invalid digest for $file" }
}
Get-Verified "https://github.com/GameTechDev/PresentMon/releases/download/v2.6.1/$name" $name $hash
$raw = 'https://raw.githubusercontent.com/GameTechDev/PresentMon/95d0312ab564d89f4b98278a3501ba347259f6cb'
Get-Verified "$raw/LICENSE.txt" 'PresentMon-LICENSE.txt' '4c949341b1893c8c6ad82f7fb4eedf622cd1fd9c22a9af8f19b2dac19d1947b6'
Get-Verified "$raw/THIRD_PARTY.txt" 'PresentMon-THIRD_PARTY.txt' 'e039937f1a2fc2eb8f24a25b4229551a5a8056026d2da878507e20269eb56267'
if ($Variant -eq 'D90') {
    # Unmodified Release D, built from 32e4b5b1.
    $rendererHash = 'c42a81bef497047b84fb4fd4f1be002805515c9ac057da650b0485891a04a6b2'
    $readme = '../../docs/gt7-d90.md'
} else {
    $rendererHash = (Get-FileHash -Algorithm SHA256 ../../artifacts/ps4pro/libSceVideoOut.prx).Hash.ToLowerInvariant()
    $readme = '../../artifacts/ps4pro/README.md'
}
('static class Pinned { internal const string PresentMon = "' + $hash + '"; internal const string Renderer = "' + $rendererHash + '"; }') | Set-Content Pinned.cs -Encoding ascii
$csc = "$env:WINDIR/Microsoft.NET/Framework64/v4.0.30319/csc.exe"
$src = @('/nologo',"/define:$defines",'/optimize+','/codepage:65001','/platform:x64','/r:System.Web.Extensions.dll','Pinned.cs','GT7Lows.cs','FrameStats.cs')
# FIX-GT7-927: csc 4 starts a new assembly on /out after a source.
& $csc /out:Checks.exe /main:Checks @src Checks.cs
if ($LASTEXITCODE) { throw 'Failed to compile checks' }
& ./Checks.exe
if ($LASTEXITCODE) { throw 'Checks failed' }
& $csc "/out:$dir/$tool.exe" @src
if ($LASTEXITCODE) { throw 'Failed to compile tool' }
$timer = [Diagnostics.Stopwatch]::StartNew()
& "$dir/PresentMon-2.6.1-x64.exe" --process_id $PID --session_name GT7Checks_$env:GITHUB_RUN_ID --timed 90 --terminate_after_timed --no_track_input --no_console_stats --output_file check.csv
if ($LASTEXITCODE) { throw 'PresentMon timed Windows trace failed' }
$timer.Stop()
Write-Host "90-second trace elapsed $($timer.Elapsed.TotalSeconds) s"
if ($timer.Elapsed.TotalSeconds -lt 89) { throw 'Unexpected early termination' }
Copy-Item $readme "$dir/README.md"
Copy-Item ../../LICENSE $dir
Copy-Item *.cs -Destination (New-Item -ItemType Directory "$dir/src")
$env:GITHUB_SHA | Set-Content "$dir/COMMIT.txt" -Encoding ascii
Get-ChildItem "$dir/*.exe" | ForEach-Object {
    $hash = (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $($_.Name)"
} | Tee-Object -Variable hashes
$hashes | Set-Content "$dir/SHA256SUMS.txt" -Encoding ascii
if ($Variant -ne 'D90') { Copy-Item -Recurse $dir ../../artifacts/ps4pro/$tool }
