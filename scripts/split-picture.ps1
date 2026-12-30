# Vodka 1.1.3 exposes motion blur and Frame Warp only through settings.ini.
# Preserve the original bytes, including unrecognised options and comments.
function New-SplitPictureText([string]$Text, [switch]$KeepUpscaler) {
    $options = [ordered]@{
        motion_blur = 'off'
        frame_warp = 'off'
        frame_generation = 'off'
        full_reflections = 'off'
    }
    if (!$KeepUpscaler) {
        # This host runs one temporal history across every camera cut.
        $options['upscaler'] = 'off'
        $options['taa'] = '0'
    }
    $lines = [System.Collections.Generic.List[string]]::new()
    $picture = -1
    foreach ($line in ($Text -split '\r?\n')) {
        if ($line -match '^\s*\[picture\]') { $picture = $lines.Count }
        if ($line -match '^\s*(\w+)\s*=' -and $options.Contains($Matches[1])) { continue }
        $lines.Add($line)
    }
    if ($picture -lt 0) {
        $picture = $lines.Count
        $lines.Add('[picture]')
    }
    foreach ($key in $options.Keys) {
        $picture++
        $lines.Insert($picture, "$key = $($options[$key])")
    }
    return $lines -join "`r`n"
}

function Invoke-SplitPicture([string]$SettingsPath, [scriptblock]$Run, [switch]$KeepUpscaler) {
    $original = "$SettingsPath.before-split"
    $temporary = "$SettingsPath.split-$([guid]::NewGuid())"
    $last = "$SettingsPath.last-split"
    if ([IO.File]::Exists($original)) {
        throw "A prior split session was interrupted. With Vodka closed, save a copy of $SettingsPath and restore $original to $SettingsPath before retrying."
    }
    $existing = [IO.File]::Exists($SettingsPath)
    $text = if ($existing) { [IO.File]::ReadAllText($SettingsPath) } else { '' }
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($SettingsPath))
    [IO.File]::WriteAllText($temporary, (New-SplitPictureText $text -KeepUpscaler:$KeepUpscaler))
    if ($existing) {
        [IO.File]::Replace($temporary, $SettingsPath, $original)
    } else {
        [IO.File]::Move($temporary, $SettingsPath)
    }
    try {
        & $Run
    } finally {
        # Retain any F10 edits for reference, separate from normal gameplay.
        if ($existing) {
            if ([IO.File]::Exists($SettingsPath)) {
                [IO.File]::Replace($original, $SettingsPath, $last)
            } else {
                [IO.File]::Move($original, $SettingsPath)
            }
        } elseif ([IO.File]::Exists($SettingsPath)) {
            if ([IO.File]::Exists($last)) {
                [IO.File]::Replace($SettingsPath, $last, [System.Management.Automation.Language.NullString]::Value)
            } else {
                [IO.File]::Move($SettingsPath, $last)
            }
        }
    }
}
