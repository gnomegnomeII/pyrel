$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$prefix = if ($args.Count -gt 0) { $args[0] } else { Join-Path $root 'install' }
cmake -S $root -B (Join-Path $root 'build') -G "MinGW Makefiles"
cmake --build (Join-Path $root 'build') --config Release
cmake --install (Join-Path $root 'build') --prefix $prefix
Write-Host "pyrel installed to $prefix\bin"
Write-Host "Add $prefix\bin to PATH and set PYREL_HOME=$prefix to find the installed stdlib."
