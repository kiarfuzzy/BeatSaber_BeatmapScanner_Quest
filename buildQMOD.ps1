Param(
    [Parameter(Mandatory=$false)]
    [String] $qmodName="BeatmapScanner",

    [Parameter(Mandatory=$false)]
    [Switch] $help
)

if ($help -eq $true) {
    Write-Output "'qmod' - Creates a .qmod file with your compiled libraries and mod.json."
    exit
}

$mod = "./mod.json"

qpm qmod manifest
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$modJson = Get-Content $mod -Raw | ConvertFrom-Json

if ($qmodName -eq "") {
    $qmodName = $modJson.name
}

$filelist = @($mod)

$cover = "./" + $modJson.coverImage
if ((-not ($cover -eq "./")) -and (Test-Path $cover)) {
    $filelist += ,$cover
}

foreach ($mod in $modJson.lateModFiles) {
    $path = "./build/" + $mod
    if (-not (Test-Path $path)) {
        $path = "./extern/libs/" + $mod
    }
    if (-not (Test-Path $path)) {
        Write-Output "Error: could not find dependency: $path"
        exit 1
    }
    $filelist += $path
}

foreach ($lib in $modJson.libraryFiles) {
    $path = "./build/" + $lib
    if (-not (Test-Path $path)) {
        $path = "./extern/libs/" + $lib
    }
    if (-not (Test-Path $path)) {
        Write-Output "Error: could not find dependency: $path"
        exit 1
    }
    $filelist += $path
}

$zip = $qmodName + ".zip"
$qmod = $qmodName + ".qmod"

if (Test-Path $zip) { Remove-Item $zip -Force }
if (Test-Path $qmod) { Remove-Item $qmod -Force }

Compress-Archive -Path $filelist -DestinationPath $zip
Move-Item $zip $qmod -Force
Write-Output "Created $qmod"
