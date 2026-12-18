# Installs the newest vkmEngine release, or the one $env:VKM_VERSION names, for this user, without an administrator, into %LOCALAPPDATA%\Programs\vkmEngine, and puts `vkm` on the user's PATH. Its entry in Apps & features removes it. Games build with GCC, or with Clang when $env:VKM_COMPILER = 'clang' is set.
#
#   irm https://github.com/V-KMilev/vkmEngine/releases/latest/download/install.ps1 | iex

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'   # Invoke-WebRequest's progress bar slows a download down.

$repo     = 'V-KMilev/vkmEngine'
$dest     = Join-Path $env:LOCALAPPDATA 'Programs\vkmEngine'
$shortcut = Join-Path ([Environment]::GetFolderPath('Programs')) 'vkmEngine.lnk'
$entry    = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\vkmEngine'

function Say($text) { Write-Host "vkmEngine: $text" }

# A path as a PowerShell literal: in single quotes, a quote in it doubled.
function Literal($text) { "'" + $text.Replace("'", "''") + "'" }

if (-not [Environment]::Is64BitOperatingSystem) {
    throw 'vkmEngine ships for 64-bit Windows only'
}

$compiler = if ($env:VKM_COMPILER) { $env:VKM_COMPILER } else { 'gcc' }
if ($compiler -notin @('gcc', 'clang')) { throw "VKM_COMPILER is gcc or clang, not '$compiler'" }

# $env:VKM_DOWNLOADS takes a release's files from another place, which cannot say which release is the newest.
$version = $env:VKM_VERSION
if (-not $version -and $env:VKM_DOWNLOADS) {
    throw 'VKM_DOWNLOADS needs VKM_VERSION: there is no newest release to ask it for'
}
if (-not $version) {
    $version = (Invoke-RestMethod "https://api.github.com/repos/$repo/releases/latest").tag_name.TrimStart('v')
}
$name    = "vkmEngine-$version-windows-x64-$compiler"
# Beside the engine that it replaces, because the swap below needs both on one drive. It is this run's alone, so a second install while one runs is refused.
$work    = "$dest.new"
$archive = Join-Path $work "$name.zip"
if (Test-Path $work) { throw "$work is there: another install is running, or a stopped one left it; delete it and run this again" }
New-Item -ItemType Directory -Path $work | Out-Null

try {
    Say "downloading $version, for $compiler"
    $release = if ($env:VKM_DOWNLOADS) { $env:VKM_DOWNLOADS } else { "https://github.com/$repo/releases/download/v$version" }
    try { Invoke-WebRequest -UseBasicParsing "$release/$name.zip" -OutFile $archive }
    catch { throw "$name.zip of release v$version did not download ($_); run this again" }

    # Checked before it is unpacked, so a damaged archive is not installed.
    $sums = Join-Path $work 'SHA256SUMS'
    try { Invoke-WebRequest -UseBasicParsing "$release/SHA256SUMS" -OutFile $sums }
    catch { throw "release v$version carries no SHA256SUMS to check $name.zip against" }
    # A '*' before the name means the sum was made in binary mode, as Windows builds of sha256sum write it.
    $expected = Get-Content $sums | ForEach-Object {
        $fields = $_ -split '\s+', 2
        if ($fields.Count -eq 2 -and $fields[1].TrimStart('*') -eq "$name.zip") { $fields[0] }
    } | Select-Object -First 1
    if (-not $expected) { throw "the release's SHA256SUMS does not name $name.zip" }
    if ((Get-FileHash -Algorithm SHA256 $archive).Hash -ne $expected) {
        throw "$name.zip does not match the release's SHA256SUMS; nothing was installed"
    }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($archive, $work)

    # The old engine is kept until the new one is in its place, and is put back when that fails. One that is in use cannot be moved, and stays.
    $old = "$dest.old"
    if (Test-Path $dest) {
        if (Test-Path $old) { Remove-Item -Recurse -Force $old }
        Move-Item $dest $old
    }
    try { Move-Item (Join-Path $work $name) $dest }
    catch {
        if (Test-Path $old) { Move-Item $old $dest }
        throw
    }
    Remove-Item -Recurse -Force $old -ErrorAction SilentlyContinue
} finally {
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}

# The .ico holds the PNG that is beside it.
$icon = Join-Path $dest 'assets\logo\vkm_engine_icon.ico'

# vkm.cmd is in the engine's root folder.
$path = [Environment]::GetEnvironmentVariable('Path', 'User')
$dirs = @($path -split ';' | Where-Object { $_ -and $_ -ne $dest })
[Environment]::SetEnvironmentVariable('Path', (@($dest) + $dirs) -join ';', 'User')

$shell = New-Object -ComObject WScript.Shell
$link  = $shell.CreateShortcut($shortcut)
$link.TargetPath       = Join-Path $dest 'bin\vkm_editor.exe'
$link.WorkingDirectory = $env:USERPROFILE
$link.IconLocation     = $icon
$link.Description      = 'Make games with vkmEngine'
$link.Save()

# The uninstaller removes everything installed above, what a stopped install left beside it, and the tools vkm fetched.
$uninstall = Join-Path $dest 'uninstall.ps1'
@"
`$ErrorActionPreference = 'Continue'
Remove-Item -Force $(Literal $shortcut) -ErrorAction SilentlyContinue
Remove-Item -Recurse -Force $(Literal $entry) -ErrorAction SilentlyContinue
`$path = [Environment]::GetEnvironmentVariable('Path', 'User')
`$dirs = @(`$path -split ';' | Where-Object { `$_ -and `$_ -ne $(Literal $dest) })
[Environment]::SetEnvironmentVariable('Path', `$dirs -join ';', 'User')
Remove-Item -Recurse -Force (Join-Path `$env:LOCALAPPDATA 'vkm') -ErrorAction SilentlyContinue
Set-Location `$env:USERPROFILE
Remove-Item -Recurse -Force $(Literal $work), $(Literal "$dest.old") -ErrorAction SilentlyContinue
Remove-Item -Recurse -Force $(Literal $dest)
Write-Host 'vkmEngine: removed. Your projects are where you left them.'
"@ | Set-Content -Encoding UTF8 $uninstall

New-Item -Force -Path $entry | Out-Null
$values = @{
    DisplayName     = 'vkmEngine'
    DisplayVersion  = $version
    Publisher       = 'vkm'
    InstallLocation = $dest
    DisplayIcon     = $icon
    UninstallString = "powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$uninstall`""
}
foreach ($key in $values.Keys) { New-ItemProperty -Force -Path $entry -Name $key -Value $values[$key] | Out-Null }
New-ItemProperty -Force -Path $entry -Name NoModify -Value 1 -PropertyType DWord | Out-Null
New-ItemProperty -Force -Path $entry -Name NoRepair -Value 1 -PropertyType DWord | Out-Null

Say "installed $version in $dest; ``vkm doctor`` checks what else this machine needs"
Say 'open a new terminal and run `vkm new mygame`, or open vkmEngine from the Start Menu'
