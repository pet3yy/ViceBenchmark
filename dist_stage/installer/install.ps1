param(
    [string]$PackageRoot = ''
)

$ErrorActionPreference = 'Stop'
if (-not $PackageRoot) {
    $PackageRoot = Split-Path -Parent $PSScriptRoot
} else {
    $PackageRoot = $PackageRoot.Trim().Trim('"')
}

function Write-Header {
    Write-Host ""
    Write-Host "======================================================" -ForegroundColor Magenta
    Write-Host "   VICE BENCHMARK v1.2.0  -  1-Click VODKA Installer  " -ForegroundColor Cyan
    Write-Host "======================================================" -ForegroundColor Magenta
    Write-Host ""
}

function Normalize-Dir([string]$p) {
    if (-not $p) { return $null }
    $clean = $p.Trim().Trim('"').TrimEnd('\', '/')
    if (-not $clean) { return $null }
    try {
        return [System.IO.Path]::GetFullPath($clean)
    } catch {
        return $clean
    }
}

function Test-VodkaDir([string]$dir) {
    if (-not $dir -or -not (Test-Path -LiteralPath $dir -PathType Container)) { return $false }
    return (Test-Path -LiteralPath (Join-Path $dir 'vodka.exe') -PathType Leaf) -or
           (Test-Path -LiteralPath (Join-Path $dir 'vodka-launcher.exe') -PathType Leaf)
}

function Find-VodkaInstalls {
    $found = New-Object 'System.Collections.Generic.List[string]'
    $seen  = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::OrdinalIgnoreCase)

    $addIfVodka = {
        param([string]$candidate)
        $norm = Normalize-Dir $candidate
        if ($norm -and (Test-VodkaDir $norm)) {
            if ($seen.Add($norm)) {
                $found.Add($norm)
            }
        }
    }

    # 1. Check running vodka / vodka-launcher processes
    foreach ($procName in @('vodka', 'vodka-launcher')) {
        try {
            $procs = Get-Process -Name $procName -ErrorAction SilentlyContinue
            foreach ($pr in $procs) {
                if ($pr.Path) {
                    & $addIfVodka (Split-Path -Parent $pr.Path)
                }
            }
        } catch {}
    }

    # 2. Check standard LocalAppData and user folders
    $directCandidates = @(
        (Join-Path $env:LOCALAPPDATA 'VODKA'),
        (Join-Path $env:APPDATA 'VODKA'),
        (Join-Path $env:USERPROFILE 'VODKA'),
        (Join-Path $env:USERPROFILE 'Desktop\VODKA'),
        (Join-Path $env:USERPROFILE 'Downloads\VODKA'),
        (Join-Path $env:USERPROFILE 'Documents\VODKA')
    )
    foreach ($c in $directCandidates) { & $addIfVodka $c }

    # 3. Search 1-2 levels inside common user & drive game folders
    $scanRoots = New-Object 'System.Collections.Generic.List[string]'
    foreach ($u in @('Desktop', 'Downloads', 'Documents')) {
        $p = Join-Path $env:USERPROFILE $u
        if (Test-Path -LiteralPath $p) { $scanRoots.Add($p) }
    }

    $drives = Get-PSDrive -PSProvider FileSystem | Where-Object { $_.Root -match '^[A-Z]:\\$' }
    foreach ($d in $drives) {
        $root = $d.Root
        & $addIfVodka (Join-Path $root 'VODKA')
        foreach ($sub in @('Games', 'Game', 'Apps', 'Emulators', 'Program Files', 'Program Files (x86)')) {
            $sp = Join-Path $root $sub
            if (Test-Path -LiteralPath $sp) {
                & $addIfVodka (Join-Path $sp 'VODKA')
                $scanRoots.Add($sp)
            }
        }
    }

    foreach ($sr in $scanRoots) {
        try {
            $dirs = Get-ChildItem -LiteralPath $sr -Directory -ErrorAction SilentlyContinue
            foreach ($dir in $dirs) {
                if ($dir.Name -match 'vodka|larp|gta') {
                    & $addIfVodka $dir.FullName
                    $subDirs = Get-ChildItem -LiteralPath $dir.FullName -Directory -ErrorAction SilentlyContinue
                    foreach ($sd in $subDirs) {
                        & $addIfVodka $sd.FullName
                    }
                }
            }
        } catch {}
    }

    return $found
}

function Prompt-CustomFolder {
    while ($true) {
        Write-Host ""
        $inputPath = Read-Host "Enter or drag-and-drop your VODKA folder (containing vodka.exe), or Q to quit"
        if ($inputPath -match '^[Qq]$') { return $null }
        $norm = Normalize-Dir $inputPath
        if ($norm -and (Test-Path -LiteralPath $norm -PathType Leaf)) {
            $norm = Split-Path -Parent $norm
        }
        if (Test-VodkaDir $norm) {
            return $norm
        }
        Write-Host "  Could not find vodka.exe or vodka-launcher.exe in: $norm" -ForegroundColor Yellow
        $force = Read-Host "  Use this folder anyway? [y/N]"
        if ($force -match '^[Yy]$' -and $norm -and (Test-Path -LiteralPath $norm -PathType Container)) {
            return $norm
        }
    }
}

function Install-ToTarget([string]$vodkaDir, [string]$asiSrc, [string]$vhSrc) {
    $modsDir = Join-Path $vodkaDir 'mods'
    if (-not (Test-Path -LiteralPath $modsDir)) {
        New-Item -ItemType Directory -Path $modsDir -Force | Out-Null
    }

    Write-Host ""
    Write-Host "Installing into: $modsDir" -ForegroundColor Cyan

    # Copy ViceBenchmark.asi
    $asiDst = Join-Path $modsDir 'ViceBenchmark.asi'
    Copy-Item -LiteralPath $asiSrc -Destination $asiDst -Force
    Write-Host "  [OK] Installed ViceBenchmark.asi" -ForegroundColor Green

    # Check ViceHook.dll
    $vhDst = Join-Path $modsDir 'ViceHook.dll'
    if (Test-Path -LiteralPath $vhSrc -PathType Leaf) {
        if (-not (Test-Path -LiteralPath $vhDst -PathType Leaf)) {
            Write-Host ""
            Write-Host "  ViceHook.dll was NOT found in this VODKA mods folder." -ForegroundColor Yellow
            Write-Host "  ViceBenchmark requires ViceHook.dll to load in-game." -ForegroundColor Yellow
            $ans = Read-Host "  Install the bundled ViceHook.dll now? [Y/n]"
            if ($ans -eq '' -or $ans -match '^[Yy]') {
                Copy-Item -LiteralPath $vhSrc -Destination $vhDst -Force
                Write-Host "  [OK] Installed bundled ViceHook.dll" -ForegroundColor Green
            } else {
                Write-Host "  [SKIP] Skipped ViceHook.dll (remember to install ViceHook before launching)." -ForegroundColor Yellow
            }
        } else {
            Write-Host "  [OK] Existing ViceHook.dll detected." -ForegroundColor Green
            $ans = Read-Host "  Keep your existing ViceHook.dll? [Y/n] (N = overwrite with bundled copy)"
            if ($ans -match '^[Nn]') {
                Copy-Item -LiteralPath $vhSrc -Destination $vhDst -Force
                Write-Host "  [OK] Replaced ViceHook.dll with bundled copy" -ForegroundColor Green
            } else {
                Write-Host "  [OK] Kept your existing ViceHook.dll" -ForegroundColor Green
            }
        }
    }
}

Write-Header

$payloadDir = Join-Path $PackageRoot 'payload'
$asiSrc     = Join-Path $payloadDir 'ViceBenchmark.asi'
$vhSrc      = Join-Path $payloadDir 'ViceHook.dll'

if (-not (Test-Path -LiteralPath $asiSrc -PathType Leaf)) {
    Write-Host "ERROR: payload\ViceBenchmark.asi is missing! Extract the entire ZIP before running." -ForegroundColor Red
    exit 1
}

Write-Host "Searching for VODKA installations (vodka.exe)..." -ForegroundColor Gray
$installs = Find-VodkaInstalls
$targets  = New-Object 'System.Collections.Generic.List[string]'

if ($installs.Count -eq 0) {
    Write-Host "No VODKA installation was automatically detected." -ForegroundColor Yellow
    $custom = Prompt-CustomFolder
    if ($custom) { $targets.Add($custom) }
} elseif ($installs.Count -eq 1) {
    $only = $installs[0]
    $hasVh = Test-Path -LiteralPath (Join-Path $only 'mods\ViceHook.dll') -PathType Leaf
    $vhTag = if ($hasVh) { "ViceHook: Found" } else { "ViceHook: Not found" }
    Write-Host "Found VODKA installation:" -ForegroundColor Green
    Write-Host "  $only  ($vhTag)" -ForegroundColor White
    Write-Host ""
    $ans = Read-Host "Install ViceBenchmark here? [Y/n] (N = choose another folder)"
    if ($ans -eq '' -or $ans -match '^[Yy]') {
        $targets.Add($only)
    } else {
        $custom = Prompt-CustomFolder
        if ($custom) { $targets.Add($custom) }
    }
} else {
    Write-Host "Multiple VODKA installations detected ($($installs.Count)):" -ForegroundColor Green
    Write-Host ""
    for ($i = 0; $i -lt $installs.Count; $i++) {
        $dir = $installs[$i]
        $hasVh = Test-Path -LiteralPath (Join-Path $dir 'mods\ViceHook.dll') -PathType Leaf
        $vhTag = if ($hasVh) { "ViceHook: Found" } else { "ViceHook: Not found" }
        Write-Host ("  [{0}] {1}   ({2})" -f ($i + 1), $dir, $vhTag) -ForegroundColor White
    }
    Write-Host "  [A] Install to ALL detected VODKA folders" -ForegroundColor Cyan
    Write-Host "  [M] Enter a custom folder path" -ForegroundColor Gray
    Write-Host "  [Q] Cancel" -ForegroundColor Gray
    Write-Host ""

    while ($targets.Count -eq 0) {
        $choice = (Read-Host "Select an option").Trim()
        if ($choice -match '^[Qq]$') { break }
        if ($choice -match '^[Aa]$') {
            foreach ($d in $installs) { $targets.Add($d) }
            break
        }
        if ($choice -match '^[Mm]$') {
            $custom = Prompt-CustomFolder
            if ($custom) { $targets.Add($custom) }
            break
        }
        $num = 0
        if ([int]::TryParse($choice, [ref]$num) -and $num -ge 1 -and $num -le $installs.Count) {
            $targets.Add($installs[$num - 1])
            break
        }
        Write-Host "  Invalid choice. Enter 1..$($installs.Count), A, M, or Q." -ForegroundColor Yellow
    }
}

if ($targets.Count -eq 0) {
    Write-Host "Installation cancelled." -ForegroundColor Yellow
    exit 0
}

foreach ($t in $targets) {
    Install-ToTarget -vodkaDir $t -asiSrc $asiSrc -vhSrc $vhSrc
}

Write-Host ""
Write-Host "======================================================" -ForegroundColor Green
Write-Host "  Installation Complete!" -ForegroundColor Green
Write-Host "======================================================" -ForegroundColor Green
Write-Host "  1. Launch VODKA and load into the world."
Write-Host "  2. Press F11 to open the ViceBenchmark menu."
Write-Host "  3. Results are shown on-screen (with delta vs previous run)"
Write-Host "     and saved to mods\ViceBenchmark\results\ (JSON + CSV)."
Write-Host "  4. Edit mods\ViceBenchmark.ini to customize scenes or enable auto_run."
Write-Host ""
