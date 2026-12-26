# Plex6 0.2.19 for Vodka Continued (Win64)
# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding(SupportsShouldProcess=$true)]
param([ValidateSet('Check','Install','Restore','Revert')][string]$Action='Check')
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$restore=$Action -in @('Restore','Revert')
if (!$env:LOCALAPPDATA -or $env:LOCALAPPDATA -notmatch '^[A-Za-z]:\\') { throw 'A local Windows user profile is required.' }
$local=[IO.Path]::GetFullPath($env:LOCALAPPDATA)
$runner=Join-Path $local 'vodka-continued'
$mods=Join-Path $runner 'mods'
$plugins=Join-Path $runner 'plugins'
$app=Join-Path $local 'Plex6'
$backups=Join-Path $app 'backups'
$record=Join-Path $backups 'before-Plex6-0.2.19-public'
$receipt=Join-Path $record 'state.txt'
$portable=Join-Path $mods 'viper'
$shared=Join-Path $local 'VIper'
$names=@('Plex6.exe','Plex6Prompt.exe','Plex6TV.asi','viper_in_game_tv.toml','viper_in_game_tv.dll')
$folders=@('player','player','plugins','receiver','receiver')
$digests=@(
    '979F2B0BABC078D1A9D02C1DAAF4A4ADBE33DDE22B4AB1F1B598B27315B13C82',
    '538B64C3B15838B667122193C33CED9D9B9377EE30161F90D0EAC10E1FB33E3C',
    '0615E1FA24570F1D697D373251311370845FC51C1353BEBE935E9A0CE03AD164',
    '4687B6D52EBCA12AA2BA2F238884F201D0B33C7AACEF460CF45FED3BD116EB6C',
    '7D92D9277AFA538F85B5A98B8B8A43E6BF84799D1A13C75033D1453E9F64FB85'
)
# Preserve each previous installer's receipt. A receiver already installed
# by Digamma TV uses the "already there" flag, including on restore.
$prior215=@{
    0='3C9CC4FA3D46F050EF23B195D97D70D3E3639714798844CFEF1725B79E5F4FFF'
    4='1D95C698E21D478E6A20729E9723F4A9D71D59EBE2A261164CB33738C2A5E209'
}
$prior216=@{
    0='2EDE624A6A5B51371AC6874FEC7172840577A4951898377454782EDBF3B1977A'
    4='C392D860D4756FAE6F124E3A81986B7B0623AD1A7DC7B85B891B0FCED3CADED3'
}
$stock='01800DDC24960884C2349269DAEA932F28C5D70944349CB4A0ADD43E1E178CC3'
$viseHash='8E641290AEBF516E4E10D52FA46BA48D5A5FDF8C528E8936376D9A52ED12A1E4'

# Verify every existing path component, even for destinations not created yet.
function Assert-LocalPath([string]$Path) {
    $p=[IO.Path]::GetFullPath($Path)
    while ($p) {
        $item=Get-Item -LiteralPath $p -Force -ErrorAction SilentlyContinue
        if ($null -ne $item -and ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Refusing a redirected file or directory at $p"
        }
        $p=[IO.Path]::GetDirectoryName($p)
    }
}
function New-LocalDirectory([string]$Path) {
    Assert-LocalPath $Path
    [void][IO.Directory]::CreateDirectory($Path)
    Assert-LocalPath $Path
}
function Read-Digest([string]$Path) {
    Assert-LocalPath $Path
    if (!(Test-Path -LiteralPath $Path)) { return '-' }
    if (!(Test-Path -LiteralPath $Path -PathType Leaf)) { throw "Expected a regular file at $Path" }
    return (Get-FileHash -Algorithm SHA256 -LiteralPath $Path).Hash
}
function Assert-Digest([string]$Path,[string]$Hash) {
    if ((Read-Digest $Path) -ne $Hash) { throw "Missing or changed file at $Path" }
}
function Assert-Closed {
    if (Get-Process -Name 'vodka-continued','game_scarlett_master','Plex6','Plex6Prompt','DigammaTV' -ErrorAction SilentlyContinue) {
        throw 'Close the game, Plex6 and Digamma TV before installing or restoring. The separate launcher can stay open.'
    }
}
function Require-File([string]$Path,[string]$Help) {
    Assert-LocalPath $Path
    if (!(Test-Path -LiteralPath $Path -PathType Leaf) -or (Get-Item -LiteralPath $Path -Force).Length -eq 0) {
        throw "$Help Expected $Path"
    }
}
function Get-VIperLayout {
    # Match VIper's native loader precedence. Never guess about custom locations.
    Require-File (Join-Path $runner 'vodka-continued.exe') 'Install Vodka Continued 1.1.1 in its standard per-user location.'
    Require-File (Join-Path $mods 'viper_asi.dll') 'Install the VIper ABI 2 native loader first.'
    if ($env:VIPER_HOME -or $env:VIPER_CORE -or $env:VIPER_MODS_DIR) {
        throw 'Custom VIper environment paths are not supported. Use a standard portable or shared VIper installation.'
    }
    if (Test-Path -LiteralPath (Join-Path $portable 'core\viper_core.dll')) { return 'portable' }
    if ((Test-Path -LiteralPath (Join-Path $mods 'core\viper_core.dll')) -or
        (Test-Path -LiteralPath (Join-Path $mods 'viper_core.dll'))) {
        throw 'The native loader selects a custom VIper location. Setup supports the standard portable and shared layouts.'
    }
    return 'shared'
}
function Assert-Runtime([string]$Layout) {
    if ((Get-VIperLayout) -ne $Layout) { throw 'The active VIper folder has changed. Restore the earlier Plex6 install before switching VIper folders.' }
    $loader=Join-Path $mods 'viper_asi.dll'
    $core=Join-Path $viper 'core\viper_core.dll'
    Require-File $core 'Install VIper ABI 2 first.'
    if ((Read-Digest $loader) -ne 'E82FB6EC11B483F0CCD9EFED6F2A5BB692D04D05E2185307A306D1A202E8855E' -or
        (Read-Digest $core) -ne '8224FE9B1A8526DAFA12C6A1C00CBF7128CFE8B08EFFD55ED42C93B4CC10CE4C') {
        Write-Warning 'This VIper build differs from the tested build. Check that it supports ABI 2 before playing.'
    }
    if ((Read-Digest (Join-Path $runner 'vise_core.dll')) -ne $viseHash) {
        throw 'Plex6 requires the tested VISE 0.9.8 vise_core.dll beside vodka-continued.exe. Install VISE separately.'
    }
    $vlc=Join-Path $env:ProgramFiles 'VideoLAN\VLC'
    $need='Install 64-bit VLC 3 in its default Program Files folder.'
    Require-File (Join-Path $vlc 'libvlc.dll') $need
    Require-File (Join-Path $vlc 'libvlccore.dll') $need
    if (!(Test-Path -LiteralPath (Join-Path $vlc 'plugins') -PathType Container)) { throw $need }
    $major=[Diagnostics.FileVersionInfo]::GetVersionInfo((Join-Path $vlc 'libvlc.dll')).FileMajorPart
    if ($major -gt 0 -and $major -ne 3) { throw $need }
}
function Get-SavedDigest([int]$Index,[string]$Flag) {
    if ($Flag -eq '2') { return $stock }
    if ($Flag -eq '3') { return $prior215[$Index] }
    if ($Flag -eq '4') { return $prior216[$Index] }
    return '-'
}
function Assert-Receipt([string]$Expected) {
    Assert-LocalPath $receipt
    if ([IO.File]::ReadAllText($receipt) -cne $Expected) { throw "The Plex6 restore record changed at $record" }
    $saved=$Expected.Split('|')[2]
    foreach ($index in 0,4) {
        $digest=Get-SavedDigest $index $saved[$index]
        if ($digest -ne '-') { Assert-Digest (Join-Path $record $names[$index]) $digest }
    }
}

# The receipt contains only a layout choice and five fixed flags. It never
# supplies filenames or paths. 0 = absent, 1 = already there, 2 = stock TV,
# 3 = 0.2.15, 4 = 0.2.16 player or receiver, verified against fixed hashes.
Assert-LocalPath $record
$hasRecord=Test-Path -LiteralPath $record
if ($hasRecord) {
    Assert-LocalPath $receipt
    if (!(Test-Path -LiteralPath $receipt -PathType Leaf) -or (Get-Item -LiteralPath $receipt -Force).Length -gt 80) {
        throw "Missing or invalid restore record at $record. Do not overwrite this backup."
    }
    $line=[IO.File]::ReadAllText($receipt)
    if ($line -cnotmatch '\APlex6-0\.2\.19\|(portable|shared)\|([0134][01]{3}[01234])\z') {
        throw "Invalid restore record at $record. Do not overwrite this backup."
    }
    $layout=$Matches[1]
    $flags=$Matches[2]
    Assert-Receipt $line
} elseif ($restore) {
    'Nothing to restore. This installer has no active backup. Existing installations are left in place.'
    return
} else {
    $layout=Get-VIperLayout
    $flags=''
}
$viper=if ($layout -eq 'portable') { $portable } else { $shared }
$active=Join-Path $viper 'mods'
"VIper mod folder: $active"
if (!$restore) { Assert-Runtime $layout }
$directories=@($app,$app,$plugins,$active,$active)
$digamma=(Test-Path -LiteralPath (Join-Path $plugins 'DigammaTV.asi')) -or
    (Test-Path -LiteralPath (Join-Path $local 'DigammaTV\backups\before-DigammaTV'))
$plan=@()
$order=if ($restore) { 4..0 } else { 0..4 }
foreach ($i in $order) {
    $name=$names[$i]
    $target=Join-Path $directories[$i] $name
    $hash=$digests[$i]
    $source=Join-Path (Join-Path $PSScriptRoot $folders[$i]) $name
    if (!$restore) { Assert-Digest $source $hash }
    $current=Read-Digest $target
    if (!$restore -and $i -eq 4 -and $current -ne $hash -and
        ($digamma -or $current -eq 'CA501227CB0B62DBE81157AF31002985D829DF749CC50CC4086167AE35711081')) {
        throw 'Upgrade Digamma TV to 0.1.6 first, then install Plex6 0.2.19. Both apps use the same TV receiver.'
    }
    if (!$hasRecord) {
        if ($current -eq '-') { $flags+='0' }
        elseif ($current -eq $hash -or $i -eq 3) { $flags+='1' }
        elseif ($i -eq 4 -and $current -eq $stock) { $flags+='2' }
        elseif ($prior215.ContainsKey($i) -and $current -eq $prior215[$i]) { $flags+='3' }
        elseif ($prior216.ContainsKey($i) -and $current -eq $prior216[$i]) { $flags+='4' }
        else { throw "Existing $name is a different version. Keep a backup and resolve the conflict manually. Setup will not overwrite it." }
    }
    $flag=[string]$flags[$i]
    if ($flag -eq '1') {
        if ($i -ne 3 -and !$restore) { Assert-Digest $target $hash }
        "Keep existing $name"
        continue
    }
    $before=Get-SavedDigest $i $flag
    if ($current -ne $hash -and $current -ne $before) {
        if ($i -eq 3) { "Keep customized $name"; continue }
        throw "$name has changed since installation. Keep a backup and inspect $target before continuing."
    }
    if ($restore) { $wanted=$before; $source=Join-Path $record $name } else { $wanted=$hash }
    if ($current -eq $wanted) { "Already in place: $name"; continue }
    if ($i -eq 4 -and $digamma) {
        throw 'Digamma TV is using this receiver. Restore Digamma TV first before changing the receiver.'
    }
    if ($wanted -eq '-') { "Move $name into the restore archive" }
    elseif ($flag -in '3','4') {
        $version=if ($flag -eq '3') { '0.2.15' } else { '0.2.16' }
        if ($restore) { "Restore Plex6 $version file $name" }
        else { "Back up and upgrade Plex6 $version file $name" }
    }
    elseif ($restore) { "Restore the original VIper TV receiver" }
    elseif ($current -eq '-') { "Add $name" }
    else { 'Back up and replace the stock VIper In-Game TV 0.1.17 receiver' }
    $plan+=[pscustomobject]@{Name=$name;Target=$target;Current=$current;Wanted=$wanted;Source=$source}
}
if (!$hasRecord) { $line="Plex6-0.2.19|$layout|$flags" }
if ($Action -eq 'Check') {
    Assert-Closed
    'Check complete. No files were changed. Enable native mods in Vodka Continued before playing.'
    return
}
if (!$restore -and !$plan.Count) {
    'Plex6 0.2.19 is already installed. No files were changed.'
    return
}
Assert-Closed
if (!$PSCmdlet.ShouldProcess('Plex6 0.2.19',"$Action using a verified backup")) { return }

# Stage verified copies on the same volume as both application directories.
# The restore record is published before the first change. A later run can
# finish or reverse an interrupted install with no package binaries needed
# for a restore.
New-LocalDirectory $backups
$stamp=[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss')
$tx=Join-Path $backups ("Plex6-0.2.19-$Action-$stamp-"+[guid]::NewGuid().ToString('N'))
New-LocalDirectory $tx
foreach ($step in $plan) {
    if ($step.Wanted -eq '-') { continue }
    New-LocalDirectory ([IO.Path]::GetDirectoryName($step.Target))
    $stage=Join-Path $tx ($step.Name+'.new')
    Assert-Digest $step.Source $step.Wanted
    [IO.File]::Copy($step.Source,$stage,$false)
    Assert-Digest $stage $step.Wanted
}
if (!$hasRecord) {
    $temp=Join-Path $tx 'snapshot'
    New-LocalDirectory $temp
    foreach ($index in 0,4) {
        $savedDigest=Get-SavedDigest $index $flags[$index]
        if ($savedDigest -eq '-') { continue }
        $existing=Join-Path $directories[$index] $names[$index]
        $copy=Join-Path $temp $names[$index]
        Assert-Digest $existing $savedDigest
        [IO.File]::Copy($existing,$copy,$false)
        Assert-Digest $copy $savedDigest
    }
    [IO.File]::WriteAllText((Join-Path $temp 'state.txt'),$line)
    [IO.Directory]::Move($temp,$record)
}
$done=0
try {
    Assert-Receipt $line
    foreach ($step in $plan) {
        $stage=Join-Path $tx ($step.Name+'.new')
        $parked=Join-Path $tx ($step.Name+'.old')
        Assert-Digest $step.Target $step.Current
        if ($step.Wanted -ne '-') { Assert-Digest $stage $step.Wanted }
        Assert-LocalPath $tx
        Assert-Closed
        if ($step.Wanted -eq '-') { [IO.File]::Move($step.Target,$parked) }
        elseif ($step.Current -eq '-') { [IO.File]::Move($stage,$step.Target) }
        else { [IO.File]::Replace($stage,$step.Target,$parked) }
        $done++
        Assert-Digest $step.Target $step.Wanted
        if ($step.Current -ne '-') { Assert-Digest $parked $step.Current }
    }
    Assert-Receipt $line
    if ($restore) {
        [IO.Directory]::Move($record,(Join-Path $tx 'previous'))
    } else {
        foreach ($i in 0,1,2,4) { Assert-Digest (Join-Path $directories[$i] $names[$i]) $digests[$i] }
    }
} catch {
    $reason=$_.Exception.Message
    $issues=@()
    for ($n=$done-1; $n -ge 0; $n--) {
        $step=$plan[$n]
        $parked=Join-Path $tx ($step.Name+'.old')
        $failed=Join-Path $tx ($step.Name+'.failed')
        try {
            Assert-LocalPath $tx
            Assert-Digest $step.Target $step.Wanted
            if ($step.Current -ne '-') { Assert-Digest $parked $step.Current }
            if ($step.Wanted -eq '-') { [IO.File]::Move($parked,$step.Target) }
            elseif ($step.Current -eq '-') { [IO.File]::Move($step.Target,$failed) }
            else { [IO.File]::Replace($parked,$step.Target,$failed) }
            Assert-Digest $step.Target $step.Current
        } catch { $issues+=$_.Exception.Message }
    }
    if ($issues.Count) { throw "Rollback incomplete. Keep $tx and $record for recovery. $reason $($issues -join ' ')" }
    if (!$hasRecord) { [IO.Directory]::Move($record,(Join-Path $tx 'rolled-back')) }
    throw "$Action failed. Reversed $done changes. $reason"
}
if ($restore) {
    'Restored the previous setup. Personal settings and existing mods were kept.'
    "Restore archive: $tx"
} else {
    'Plex6 0.2.19 installed. Enable native mods, start the game and choose Watch Plex6 at the TV.'
    "Restore record: $record"
}
