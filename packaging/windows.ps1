#requires -Version 7
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Build,
    [Parameter(Mandatory)][string]$Qt,
    [Parameter(Mandatory)][string]$Destination,
    [string]$SevenZip="$env:ProgramFiles\7-Zip",
    [switch]$StageOnly
)
$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$Build=(Resolve-Path -LiteralPath $Build).Path
$Qt=(Resolve-Path -LiteralPath $Qt).Path
$compiler=Split-Path -Parent (Get-Command g++.exe -CommandType Application|Select-Object -First 1).Source
$Destination=[IO.Path]::GetFullPath($Destination)
$stage=Join-Path $Destination 'AstraShot'
$exe=Get-Item -LiteralPath (Join-Path $Build 'AstraShot.exe')
$version=$exe.VersionInfo.ProductVersion
if ($version -notmatch '^\d+\.\d+\.\d+$') {throw 'Missing executable version resource'}
$archive=Join-Path $Destination "AstraShot-$version-win11-x64-portable.zip"
if ((Test-Path -LiteralPath $stage) -or (Test-Path -LiteralPath $archive)) {throw 'Choose an empty output directory.'}
function Copy-ShotFile([string]$file,[string]$relative='') {
    $folder=Join-Path $stage $relative
    [IO.Directory]::CreateDirectory($folder)|Out-Null
    Copy-Item -LiteralPath $file -Destination $folder
}
Copy-ShotFile $exe.FullName
foreach($lib in 'Core','Gui','Widgets','DBus','Svg','PrintSupport','Multimedia','Network'){
    Copy-ShotFile "$Qt\bin\Qt6$lib.dll"
}
Copy-ShotFile "$Qt\plugins\multimedia\ffmpegmediaplugin.dll" 'multimedia'
foreach($lib in 'avcodec','avformat','avutil','swresample','swscale'){
    $binary=Get-ChildItem -LiteralPath "$Qt\bin" -Filter "$lib-*.dll" -File
    if($binary.Count -ne 1){throw "Expected one $lib runtime DLL in $Qt\bin"}
    Copy-ShotFile $binary.FullName
}
foreach($dll in 'libgcc_s_seh-1.dll','libstdc++-6.dll','libwinpthread-1.dll'){
    Copy-ShotFile "$compiler\$dll"
}
Copy-ShotFile "$Qt\plugins\platforms\qwindows.dll" 'platforms'
Copy-ShotFile "$Qt\plugins\styles\qmodernwindowsstyle.dll" 'styles'
Copy-ShotFile "$Qt\plugins\iconengines\qsvgicon.dll" 'iconengines'
foreach($lib in 'qgif','qjpeg','qico','qwebp','qsvg','qtiff'){
    Copy-ShotFile "$Qt\plugins\imageformats\$lib.dll" 'imageformats'
}
Copy-ShotFile "$Qt\translations\qtbase_zh_CN.qm" 'translations'
@('[Paths]','Prefix=.','Plugins=.','Translations=translations')|Set-Content -LiteralPath "$stage\qt.conf" -Encoding ascii
New-Item -Path "$stage\portable.flag" -ItemType File | Out-Null
Copy-ShotFile "$root\LICENSE"
Copy-ShotFile "$PSScriptRoot\WINDOWS-NOTICES.md"
Copy-Item -LiteralPath "$PSScriptRoot\licenses" -Destination "$stage\licenses" -Recurse
if($StageOnly){return}
Push-Location -LiteralPath $Destination
try {
    & "$SevenZip\7z.exe" a -tzip -mx=7 -mtc=off -bd -bso0 $archive AstraShot
    if($LASTEXITCODE){throw 'ZIP packaging failed'}
} finally {Pop-Location}
