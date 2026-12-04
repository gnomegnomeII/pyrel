$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
cmake --build "$root/build" | Out-Null
$exe = Join-Path $root 'build/pyrel.exe'
if (-not (Test-Path $exe)) { $exe = Join-Path $root 'build/pyrel' }
$files = Get-ChildItem (Join-Path $root 'tests/*.pyl') | ForEach-Object { $_.FullName }
& $exe test @files
exit $LASTEXITCODE
