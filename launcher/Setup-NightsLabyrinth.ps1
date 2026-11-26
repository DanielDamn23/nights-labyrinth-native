<#
.SYNOPSIS
    Night's Labyrinth setup. Runs automatically from "Start Night's Labyrinth.bat"
    in the mod folder on the first start (or with -Setup).
    Lives in .\system together with the ME3 profile and release-info.json.

.DESCRIPTION
    - checks ME3 (Mod Engine 3) and the game version
    - copies YOUR OWN Seamless Co-op (zip, folder or game folder copy) into .\system\SeamlessCoop
      (Seamless Co-op is not part of this download) and sets its save file
      extension to "nlab" in that copy only
    - optionally creates the mod save NR0000.nlab as a copy of your normal
      save NR0000.sl2 (after a backup). Your normal save is never changed.

    Nothing inside the game installation folder is modified.

.PARAMETER SeamlessPath
    Folder that contains nrsc.dll, or the downloaded Seamless Co-op .zip.
    Without it the script looks in the game folder and then asks.

.PARAMETER Yes
    Answer all questions with yes (no prompts).

.PARAMETER FromStart
    Called by "Start Night's Labyrinth.bat" on every start. After an update (new version in
    release-info.json) it removes old files from .\mod that the new version
    no longer contains. The full setup only runs when Seamless Co-op is
    missing in .\system\SeamlessCoop or with -Setup.

.PARAMETER Setup
    Run the full setup even if Seamless Co-op is already copied.

    Exit code: 0 = ready, 2 = ready with warnings, 1 = cannot start
    (ME3 or Seamless Co-op missing).
#>
param(
    [string]$SeamlessPath,
    [switch]$Yes,
    [switch]$FromStart,
    [switch]$Setup
)

$ErrorActionPreference = 'Stop'
$systemDir = $PSScriptRoot
$root = Split-Path -Parent $systemDir
$info = Get-Content -Raw -LiteralPath (Join-Path $systemDir 'release-info.json') | ConvertFrom-Json
$warnings = New-Object System.Collections.Generic.List[string]

function Step($text) { Write-Host ''; Write-Host "== $text" -ForegroundColor Cyan }
function Ok($text) { Write-Host "   OK    $text" -ForegroundColor Green }
function Warn($text) { Write-Host "   WARN  $text" -ForegroundColor Yellow; $warnings.Add($text) }
function Ask($question) {
    if ($Yes) { return $true }
    $answer = Read-Host "   $question [Y/n]"
    return ($answer -eq '' -or $answer -match '^(y|yes|j|ja)$')
}

# ------------------------------------------------------------------ write access
# The setup, the save backup, the update check and the Labyrinth log write into the
# mod folder. Folders under "C:\Program Files" (e.g. the default Steam library) are
# write-protected for normal users, so stop with a clear message instead of failing later.
$probe = Join-Path $systemDir ('.write-test-' + [guid]::NewGuid().ToString('N'))
try {
    [IO.File]::WriteAllText($probe, 'ok')
    Remove-Item -LiteralPath $probe -Force
} catch {
    Write-Host ''
    Write-Host "   Your chosen mod folder is write-protected:" -ForegroundColor Red
    Write-Host "     $root" -ForegroundColor Red
    Write-Host '   This happens inside "C:\Program Files" (for example the default Steam folder).' -ForegroundColor Red
    Write-Host "   Move the whole Night's Labyrinth folder somewhere else, e.g. C:\Games, and start again." -ForegroundColor Red
    exit 1
}

# ------------------------------------------------------------------ update: remove old files
# ME3 loads every file in .\mod. Files that an older version had and the new one
# does not would still be loaded, so after extracting a new version over the old
# folder everything in .\mod that is not listed in mod\BUILD.txt is removed.
# The marker holds version and build checksum, so a new build triggers the check even
# if the version number was not raised.
$marker = Join-Path $systemDir '.installed-version'
$current = "$($info.version) $($info.buildSha256)".Trim()
$installed = if (Test-Path -LiteralPath $marker) { ([IO.File]::ReadAllText($marker)).Trim() } else { '' }
if ($installed -ne $current) {
    $modDir = Join-Path $root 'mod'
    $buildTxt = Join-Path $modDir 'BUILD.txt'
    $listed = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
    if (Test-Path -LiteralPath $buildTxt) {
        foreach ($line in [IO.File]::ReadAllLines($buildTxt)) {
            if ($line -match '^  (\S+)\s') { [void]$listed.Add(($Matches[1] -replace '/', '\')) }
        }
    }
    if ($listed.Count -lt 100) {
        Write-Host "   WARN  mod\BUILD.txt is missing or incomplete - old files were not checked." -ForegroundColor Yellow
    } else {
        [void]$listed.Add('BUILD.txt')
        $stale = @(Get-ChildItem -LiteralPath $modDir -Recurse -File -Force |
            Where-Object { -not $listed.Contains($_.FullName.Substring($modDir.Length + 1)) })
        if ($stale.Count) {
            Write-Host "Update to $($info.version): removing $($stale.Count) old file(s) from .\mod" -ForegroundColor White
            foreach ($file in $stale) {
                Write-Host "   - $($file.FullName.Substring($root.Length + 1))"
                Remove-Item -LiteralPath $file.FullName -Force
            }
            Get-ChildItem -LiteralPath $modDir -Recurse -Directory -Force | Sort-Object { $_.FullName.Length } -Descending |
                Where-Object { -not (Get-ChildItem -LiteralPath $_.FullName -Force) } | Remove-Item -Force
        }
        # Start file of 0.1.0 before the rename to Night's Labyrinth.
        $oldStart = Join-Path $root 'Start Nights-Labyrinth.bat'
        if (Test-Path -LiteralPath $oldStart) { Remove-Item -LiteralPath $oldStart -Force }
        if (Test-Path -LiteralPath $marker) { (Get-Item -LiteralPath $marker -Force).Attributes = 'Normal' }
        [IO.File]::WriteAllText($marker, $current)
        (Get-Item -LiteralPath $marker -Force).Attributes = 'Hidden'
    }
}
if ($FromStart -and -not $Setup -and (Test-Path -LiteralPath (Join-Path $systemDir 'SeamlessCoop\nrsc.dll'))) { exit 0 }

Write-Host "Night's Labyrinth $($info.version) - setup" -ForegroundColor White
Write-Host "Mod folder: $root"

# ------------------------------------------------------------------ ME3
Step 'Mod Engine 3 (ME3)'
$me3 = Get-Command me3 -ErrorAction SilentlyContinue
$me3Path = if ($me3) { $me3.Source } else { Join-Path $env:LOCALAPPDATA 'Programs\garyttierney\me3\bin\me3.exe' }
if (Test-Path -LiteralPath $me3Path) {
    $version = (& $me3Path --version) -join ' '
    Ok "$version (tested with ME3 $($info.testedMe3))"
} else {
    Warn "ME3 not found. Install it from $($info.me3Url) and run this setup again."
    $me3Path = $null
}

# ------------------------------------------------------------------ game folder
Step 'ELDEN RING NIGHTREIGN'
function Get-SteamLibraries {
    $libraries = @()
    try {
        $steam = (Get-ItemProperty -Path 'HKCU:\Software\Valve\Steam' -Name SteamPath -ErrorAction Stop).SteamPath
    } catch { return $libraries }
    $steam = $steam -replace '/', '\'
    $libraries += $steam
    $vdf = Join-Path $steam 'steamapps\libraryfolders.vdf'
    if (Test-Path -LiteralPath $vdf) {
        foreach ($match in [regex]::Matches((Get-Content -Raw -LiteralPath $vdf), '"path"\s+"([^"]+)"')) {
            $libraries += ($match.Groups[1].Value -replace '\\\\', '\')
        }
    }
    return $libraries | Select-Object -Unique
}
$gameDir = $null
foreach ($library in Get-SteamLibraries) {
    $candidate = Join-Path $library 'steamapps\common\ELDEN RING NIGHTREIGN\Game'
    if (Test-Path -LiteralPath (Join-Path $candidate 'nightreign.exe')) { $gameDir = $candidate; break }
}
if ($gameDir) {
    Ok "found: $gameDir"
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $gameDir 'nightreign.exe')).Hash.ToLowerInvariant()
    if ($hash -eq $info.game.exeSha256) {
        Ok "game version $($info.game.app) (matches this mod version)"
    } else {
        Warn ("nightreign.exe is not version $($info.game.app). The mod was built for app $($info.game.app) / " +
              "regulation $($info.game.regulation). The Labyrinth DLL switches itself off on other versions " +
              "(no difficulty vote, no Labyrinth Rating) and the rest of the mod may break. Check Nexus for an update.")
    }
} else {
    Warn 'Game folder not found automatically (Steam). The version check was skipped.'
}

# ------------------------------------------------------------------ Seamless Co-op
Step 'Seamless Co-op'
function Resolve-SeamlessFolder([string]$path) {
    $path = $path.Trim().Trim('"')
    if (-not $path -or -not (Test-Path -LiteralPath $path)) { return $null }
    $item = Get-Item -LiteralPath $path
    if (-not $item.PSIsContainer -and $item.Extension -ieq '.zip') {
        $temp = Join-Path $env:TEMP ('nights-labyrinth-seamless-' + [guid]::NewGuid().ToString('N'))
        Expand-Archive -LiteralPath $item.FullName -DestinationPath $temp
        $script:extracted = $temp
        $path = $temp
    } elseif (-not $item.PSIsContainer) {
        $path = $item.DirectoryName
    }
    $dll = Get-ChildItem -LiteralPath $path -Filter 'nrsc.dll' -Recurse -File -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($dll) { return $dll.DirectoryName }
    return $null
}

$target = Join-Path $systemDir 'SeamlessCoop'
$source = $null
$script:extracted = $null
if ($SeamlessPath) {
    $source = Resolve-SeamlessFolder $SeamlessPath
    if (-not $source) { Warn "No nrsc.dll found in $SeamlessPath" }
}
$haveCopy = Test-Path -LiteralPath (Join-Path $target 'nrsc.dll')
if (-not $source -and $gameDir -and (Test-Path -LiteralPath (Join-Path $gameDir 'SeamlessCoop\nrsc.dll'))) {
    if (-not $haveCopy -or (Ask "Update the copy in .\system\SeamlessCoop from $gameDir\SeamlessCoop ?")) {
        $source = Join-Path $gameDir 'SeamlessCoop'
    }
}
if (-not $source -and -not $haveCopy -and -not $Yes) {
    Write-Host "   Seamless Co-op was not found in the game folder."
    Write-Host "   Download it from $($info.seamlessCoop.nexusUrl) (version $($info.seamlessCoop.version))."
    $answer = Read-Host '   Path to the downloaded .zip or the extracted SeamlessCoop folder (empty = skip)'
    if ($answer) {
        $source = Resolve-SeamlessFolder $answer
        if (-not $source) { Warn "No nrsc.dll found in $answer" }
    }
}
if ($source -and ((Resolve-Path -LiteralPath $source).Path -ne $target)) {
    New-Item -ItemType Directory -Force -Path $target | Out-Null
    Get-ChildItem -LiteralPath $source -Force | Where-Object { $_.Name -notin @('crashdumps') } |
        Copy-Item -Destination $target -Recurse -Force
    Ok "copied from $source"
    $haveCopy = $true
}
if ($script:extracted) { Remove-Item -LiteralPath $script:extracted -Recurse -Force -ErrorAction SilentlyContinue }
if ($haveCopy) {
    $dllVersion = (Get-Item -LiteralPath (Join-Path $target 'nrsc.dll')).VersionInfo.ProductVersion
    if ($dllVersion) { Ok "nrsc.dll version $dllVersion (tested with $($info.seamlessCoop.version))" }

    # Seamless chooses the save file name itself (the ME3 "savefile" line has no effect),
    # so this copy uses the extension nlab: the mod gets its own save NR0000.nlab.
    $ini = Join-Path $target 'nrsc_settings.ini'
    $text = if (Test-Path -LiteralPath $ini) { [IO.File]::ReadAllText($ini) } else { '' }
    if ($text -match '(?m)^\s*save_file_extension\s*=') {
        $text = $text -replace '(?m)^(\s*)save_file_extension\s*=[^\r\n]*', '${1}save_file_extension = nlab'
    } elseif ($text -match '(?m)^\[SAVE\]') {
        $text = $text -replace '(?m)^\[SAVE\][^\r\n]*', "[SAVE]`r`nsave_file_extension = nlab"
    } else {
        $text = $text.TrimEnd() + "`r`n`r`n[SAVE]`r`nsave_file_extension = nlab`r`n"
    }
    [IO.File]::WriteAllText($ini, $text, (New-Object Text.UTF8Encoding $false))
    Ok 'system\SeamlessCoop\nrsc_settings.ini: save_file_extension = nlab (only this copy)'
} else {
    Warn ("Seamless Co-op is missing. Copy the SeamlessCoop folder (with nrsc.dll) into $target " +
          'or run this setup again with -SeamlessPath. The mod does not start without it.')
}

# ------------------------------------------------------------------ save
Step 'Save file'
$saveRoot = Join-Path $env:APPDATA 'Nightreign'
$accounts = @()
if (Test-Path -LiteralPath $saveRoot) {
    $accounts = Get-ChildItem -LiteralPath $saveRoot -Directory |
        Where-Object { (Test-Path -LiteralPath (Join-Path $_.FullName 'NR0000.sl2')) -and
                       -not (Test-Path -LiteralPath (Join-Path $_.FullName 'NR0000.nlab')) }
}
if (-not (Test-Path -LiteralPath $saveRoot)) {
    Ok 'no Nightreign save yet - the mod creates NR0000.nlab on first start'
} elseif (-not $accounts) {
    Ok 'NR0000.nlab already exists (or there is no NR0000.sl2 to copy)'
} else {
    # No question (user, 26.11.2026): a one-time copy sl2 -> nlab after a full backup does
    # no harm, and without it the mod starts with an empty save and the tutorial.
    # Only this direction; NR0000.sl2 itself is never changed.
    $backup = Join-Path $systemDir ('save-backup\' + (Get-Date -Format 'yyyy-MM-dd_HHmmss'))
    Copy-Item -LiteralPath $saveRoot -Destination $backup -Recurse
    Ok "backup of all saves: $backup"
    foreach ($account in $accounts) {
        Copy-Item -LiteralPath (Join-Path $account.FullName 'NR0000.sl2') -Destination (Join-Path $account.FullName 'NR0000.nlab')
        Ok "NR0000.nlab created as a copy of your normal save NR0000.sl2 ($($account.Name)); NR0000.sl2 is unchanged"
    }
}

# ------------------------------------------------------------------ summary
Step 'Summary'
if ($warnings.Count) {
    foreach ($warning in $warnings) { Write-Host "   - $warning" -ForegroundColor Yellow }
} else {
    Ok 'ready'
}
Write-Host ''
Write-Host '   NEVER copy NR0000.nlab or NR0000.co2 back to NR0000.sl2 (ban risk).'
$blocked = (-not $me3Path) -or (-not $haveCopy)
if (-not $FromStart -and -not $blocked) {
    Write-Host "   Start the mod with `"Start Night's Labyrinth.bat`" in the mod folder."
}
if ($blocked) { exit 1 }
if ($warnings.Count) { exit 2 }
exit 0
