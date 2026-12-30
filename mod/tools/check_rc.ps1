# Run from a fresh build. Never point the self-test at a player's log directory.
param([string]$MccRoot)
$ErrorActionPreference = 'Stop'
$mod = Split-Path $PSScriptRoot
$repo = Split-Path $mod
$build = Join-Path $mod 'build'
$dist = Join-Path $mod 'dist'
$src = Get-Content "$mod/src/haloquad.cpp" -Raw -Encoding UTF8
$keys = [regex]::Matches($src,'GetPrivateProfileIntW\(L"haloquad",\s*L"(\w+)",\s*(-?\d+),')
if (!$keys.Count) { throw 'No INI options found' }
$ini = Get-Content "$dist/haloquad.ini" -Encoding UTF8
if ($ini -notcontains '[haloquad]') { throw 'INI section missing' }
foreach ($doc in 'README.md','README.ru.md') {
    $rows = Get-Content "$repo/$doc" -Encoding UTF8
    foreach ($match in $keys) {
        $key = $match.Groups[1].Value
        $value = $match.Groups[2].Value
        $row = '^\| `' + $key + '` \| `' + $value + '` \|'
        if (@($rows -cmatch $row).Count -ne 1 -or $ini -cnotcontains "$key=$value") {
            throw "$doc or haloquad.ini does not match $key=$value"
        }
    }
    if (@($rows -match '^\| `\w+` \|').Count -ne $keys.Count -or
        @($ini -match '^\w+=').Count -ne $keys.Count) { throw "Extra settings in $doc or INI" }
}
[xml]$xml = Get-Content "$dist/careerdb.xml" -Raw -Encoding UTF8
foreach ($game in 'Halo1','Halo2') {
    if ($xml.HaloGameInfo.$game.Campaign.MaxPlayers -ne '4') { throw "$game player cap" }
}
Write-Output "Checked $($keys.Count) defaults in both guides and the INI, both campaign limits are 4."
$previous = $env:LOCALAPPDATA
$testRoot = Join-Path $build ('rc-check-' + [guid]::NewGuid().ToString('N'))
$paths = @("$build/WTSAPI32.dll")
if ($MccRoot) {
    $paths += @("$MccRoot/halo2/halo2.dll","$MccRoot/mcc/binaries/Win64/MCC-Win64-Shipping.exe","$MccRoot/halo1/halo1.dll")
}
try {
    foreach ($mode in 'defaults','sample','overrides') {
        $env:LOCALAPPDATA = "$testRoot/$mode"
        $dir = "$env:LOCALAPPDATA/HaloQuad"
        New-Item -ItemType Directory -Path $dir -Force | Out-Null
        $expected = 'H1 retry_ms=50 resume=1 pass=0 | H2 retry_ms=16 action_ms=8 pass=0'
        $net = 1
        if ($mode -eq 'sample') { Copy-Item "$dist/haloquad.ini" $dir }
        if ($mode -eq 'overrides') {
            @('[haloquad]','h1_net4=0','h1_resume=0','h1_retry_ms=80','h2_retry_ms=20','h2_action_ms=4',
              'h1_no_player_collision=1','h2_no_player_collision=1') | Set-Content "$dir/haloquad.ini" -Encoding ASCII
            $expected = 'H1 retry_ms=80 resume=0 pass=1 | H2 retry_ms=20 action_ms=4 pass=1'
            $net = 0
        }
        & "$build/selftest.exe" @paths *> "$dir/selftest.txt"
        if ($LASTEXITCODE) { throw "Failed $mode test. See $dir/selftest.txt" }
        $log = Get-Content "$dir/haloquad.log" -Raw
        if (!$log.Contains($expected) -or !$log.Contains("h1_net4=$net)") -or !$log.Contains('v1.0-rc1 start')) {
            throw "Unexpected settings in $dir/haloquad.log"
        }
        Write-Output "Passed $mode test"
        $paths = @("$build/WTSAPI32.dll")
    }
} finally {
    $env:LOCALAPPDATA = $previous
}
