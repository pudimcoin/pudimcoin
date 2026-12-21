param(
    [ValidateSet("windows", "linux", "linux-arm64", "linux-armhf", "all", "all-arch", "")]
    [string]$Target = "",
    [int]$Jobs = 0,
    [switch]$NoQt,
    [switch]$RebuildImage,
    [switch]$Clean
)

$ErrorActionPreference = "Stop"

$RootDir = $PSScriptRoot
$DockerDir = Join-Path $RootDir "docker"
$SourceDir = $RootDir
$OutputDir = Join-Path $RootDir "build-output"
$ImageName = "pudimcoin-builder:ubuntu18.04"
$CacheVolume = "pudimcoin-build-cache"

if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
    Write-Error "Docker nao encontrado no PATH. Instale o Docker Desktop antes de continuar."
}

docker info *> $null
if ($LASTEXITCODE -ne 0) {
    Write-Error "Docker daemon nao esta rodando. Abra o Docker Desktop e tente novamente."
}

if (-not (Test-Path $SourceDir)) {
    Write-Error "Pasta do codigo-fonte nao encontrada em: $SourceDir"
}

if ([string]::IsNullOrWhiteSpace($Target)) {
    Write-Host "Escolha o alvo de compilacao:" -ForegroundColor Cyan
    Write-Host "  1 - Windows (x64)"
    Write-Host "  2 - Linux (x64)"
    Write-Host "  3 - Linux ARM64 (aarch64)"
    Write-Host "  4 - Linux ARM32 (armhf)"
    Write-Host "  5 - Windows + Linux (x64)"
    Write-Host "  6 - Todos (Windows + Linux x64 + ARM64 + ARM32)"
    $choice = Read-Host "Opcao [1-6]"
    switch ($choice) {
        "1" { $Target = "windows" }
        "2" { $Target = "linux" }
        "3" { $Target = "linux-arm64" }
        "4" { $Target = "linux-armhf" }
        "5" { $Target = "all" }
        "6" { $Target = "all-arch" }
        default { Write-Error "Opcao invalida." }
    }
}

$imageExists = docker images -q $ImageName
if ($RebuildImage -or [string]::IsNullOrWhiteSpace($imageExists)) {
    Write-Host "==> Construindo imagem Docker '$ImageName'..." -ForegroundColor Cyan
    docker build -t $ImageName $DockerDir
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

if (-not (Test-Path $OutputDir)) {
    New-Item -ItemType Directory -Path $OutputDir | Out-Null
}

$dockerArgs = @(
    "run", "--rm",
    "-v", "${SourceDir}:/src:ro",
    "-v", "${OutputDir}:/out",
    "-v", "${CacheVolume}:/cache"
)

if ($Jobs -gt 0) {
    $dockerArgs += @("-e", "JOBS=$Jobs")
}
if ($NoQt) {
    $dockerArgs += @("-e", "NO_QT=1")
}
if ($Clean) {
    $dockerArgs += @("-e", "CLEAN=1")
}

$dockerArgs += @($ImageName, $Target)

Write-Host "==> Iniciando build Docker (alvo: $Target)..." -ForegroundColor Green
docker @dockerArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host ""
Write-Host "Build finalizado! Binarios disponiveis em: $OutputDir" -ForegroundColor Green
