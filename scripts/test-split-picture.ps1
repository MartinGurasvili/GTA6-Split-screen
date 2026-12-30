$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'split-picture.ps1')
$dir = Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString())
$path = Join-Path $dir 'settings.ini'
[void][IO.Directory]::CreateDirectory($dir)
$sample = "[picture]`nframe_warp = on`nframe_generation = 4x`nupscaler = dlss`n[untested]`nfoo = 1"
[IO.File]::WriteAllText($path, $sample)
$before = (Get-FileHash -LiteralPath $path).Hash
if (!(New-SplitPictureText $sample -KeepUpscaler).Contains('upscaler = dlss')) { throw 'Lost upscaler preference' }
foreach ($fail in $false, $true) {
    try {
        $result = Invoke-SplitPicture $path {
            $active = [IO.File]::ReadAllText($path)
            foreach ($key in 'motion_blur', 'frame_warp', 'full_reflections', 'frame_generation') {
                if ($active -notmatch "(?m)^$key = off" -or [regex]::Matches($active, "(?m)^$key =").Count -ne 1) {
                    throw "Incorrect override for $key"
                }
            }
            if (!$active.Contains('upscaler = off') -or !$active.Contains('taa = 0') -or
                !$active.Contains('foo = 1')) { throw 'Wrong temporal settings' }
            if ($fail) { throw 'Simulated launch failure' }
            42
        }
        if ($fail -or $result -ne 42) { throw 'Incorrect child result' }
    } catch {
        if (!$fail -or $_.Exception.Message -ne 'Simulated launch failure') { throw }
    }
    if ((Get-FileHash -LiteralPath $path).Hash -ne $before) { throw 'Original settings not restored' }
}
Invoke-SplitPicture (Join-Path $dir 'fresh.ini') { }
Invoke-SplitPicture (Join-Path $dir 'fresh.ini') { }
if (Test-Path -LiteralPath (Join-Path $dir 'fresh.ini')) { throw 'Leaked settings on first run' }
Get-ChildItem -LiteralPath $dir -File | Remove-Item
Remove-Item -LiteralPath $dir
Write-Host 'Split picture tests passed'
