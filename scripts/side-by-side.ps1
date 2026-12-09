# Puts video clips side by side in one video, each with a label above it, so versions of one
# moment can be compared as they play. The clips should be the same size and length.
#
#   scripts\side-by-side.ps1 -Clips a.mp4, b.mp4 -Labels "A  now", "B  slower" -Out compare.mp4
param(
    [Parameter(Mandatory)] [string[]] $Clips,
    [Parameter(Mandatory)] [string[]] $Labels,
    [Parameter(Mandatory)] [string] $Out,
    [string] $Font = "C:/Windows/Fonts/segoeui.ttf"
)
$ErrorActionPreference = 'Stop'
if ($Clips.Count -ne $Labels.Count) { throw "Give one label for each clip." }

# ffmpeg's filter syntax treats : and ' specially, in the font's path and in the labels.
$fontArg = $Font -replace '\\', '/' -replace ':', '\:'
$inputs = @()
$filters = @()
for ($i = 0; $i -lt $Clips.Count; $i++) {
    $inputs += '-i', $Clips[$i]
    $label = $Labels[$i] -replace "'", "\u2019" -replace ':', '\:'
    $gap = if ($i -lt $Clips.Count - 1) { 8 } else { 0 }
    $filters += "[$i]pad=iw+${gap}:ih+44:0:44:0x18181c,drawtext=fontfile='$fontArg':text='$label':x=10:y=9:fontsize=24:fontcolor=0xebebeb[v$i]"
}
$stack = ($(0..($Clips.Count - 1) | ForEach-Object { "[v$_]" }) -join '') + "hstack=inputs=$($Clips.Count),format=yuv420p"
$graph = ($filters + $stack) -join ';'
& ffmpeg -loglevel error -y @inputs -filter_complex $graph -c:v libx264 -crf 18 -movflags +faststart $Out
if ($LASTEXITCODE -ne 0) { throw "ffmpeg couldn't put the clips together." }
Write-Host "Wrote $Out"
