# K against Java 21 on the same source-level workloads.
#
# Every entry self-times its own payload with the platform's monotonic clock
# and runs it five times, reporting the best. The harness runs each binary
# three times and keeps the best report, so process noise never lands in the
# number. Startup is separate: it can only be measured from outside.

param([int]$Reps = 3)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$pyrel = Join-Path $root "build\pyrel.exe"
if (-not (Test-Path $pyrel)) { throw "build the compiler first: cmake --build build" }

$javaCandidates = @()
if ($env:JAVA_HOME) { $javaCandidates += (Join-Path $env:JAVA_HOME "bin\java.exe") }
$javaCandidates += "C:\Users\1234.DESKTOP-KICPMJN\AppData\Local\Android\jdk21\bin\java.exe"
$javaCandidates += "C:\Program Files\Java\jdk-21\bin\java.exe"
$java = $javaCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $java) { throw "no JDK 21 found; set JAVA_HOME" }
$javac = Join-Path (Split-Path -Parent $java) "javac.exe"

$outDir = Join-Path $root "build\bench"
$javaOut = Join-Path $root "build\bench\java"
New-Item -ItemType Directory -Force -Path $outDir, $javaOut | Out-Null

& $javac -d $javaOut (Get-ChildItem (Join-Path $root "bench\java") -Filter *.java | ForEach-Object { $_.FullName })
if ($LASTEXITCODE -ne 0) { throw "javac failed" }

$benchNames = @("fib", "loop", "str", "sort", "tail")
foreach ($b in $benchNames + "startup") {
  & $pyrel build (Join-Path $root "bench\rt\$b.pyl") -o (Join-Path $outDir "$b.exe") | Out-Null
  if ($LASTEXITCODE -ne 0) { throw "pyrel build failed for $b" }
}

function Get-Number {
  param([string[]]$Lines, [string]$Key)
  foreach ($line in $Lines) {
    if ($line -match "^\s*$Key\s+(\S+)\s*$") { return [double]$Matches[1] }
  }
  return [double]::NaN
}

function Invoke-Best {
  param([scriptblock]$Run, [string]$Key, [int]$Reps)
  $best = [double]::NaN
  for ($i = 0; $i -lt $Reps; $i++) {
    $lines = & $Run 2>&1 | ForEach-Object { "$_" }
    $v = Get-Number -Lines $lines -Key $Key
    if (-not [double]::IsNaN($v) -and ([double]::IsNaN($best) -or $v -lt $best)) { $best = $v }
  }
  return $best
}

function Format-Us {
  param([double]$v)
  if ([double]::IsNaN($v)) { return "n/a" }
  if ($v -ge 10000) { return "{0:N0}" -f $v }
  if ($v -ge 100) { return "{0:N1}" -f $v }
  return "{0:N2}" -f $v
}

$rows = @()

foreach ($b in $benchNames) {
  $file = Join-Path $root "bench\rt\$b.pyl"
  $exe = Join-Path $outDir "$b.exe"
  $class = (Get-Culture).TextInfo.ToTitleCase($b)

  if ($b -eq "tail") {
    $kvm = @{}; $knat = @{}; $jv = @{}
    for ($i = 0; $i -lt $Reps; $i++) {
      $l = & $pyrel run $file --backend=vm 2>&1 | ForEach-Object { "$_" }
      foreach ($key in @("mean_us", "p50_us", "p99_us", "p999_us", "max_us")) {
        $v = Get-Number -Lines $l -Key $key
        if (-not $kvm.ContainsKey($key) -or $v -lt $kvm[$key]) { $kvm[$key] = $v }
      }
      $l = & $exe 2>&1 | ForEach-Object { "$_" }
      foreach ($key in @("mean_us", "p50_us", "p99_us", "p999_us", "max_us")) {
        $v = Get-Number -Lines $l -Key $key
        if (-not $knat.ContainsKey($key) -or $v -lt $knat[$key]) { $knat[$key] = $v }
      }
      $l = & $java -cp $javaOut $class 2>&1 | ForEach-Object { "$_" }
      foreach ($key in @("mean_us", "p50_us", "p99_us", "p999_us", "max_us")) {
        $v = Get-Number -Lines $l -Key $key
        if (-not $jv.ContainsKey($key) -or $v -lt $jv[$key]) { $jv[$key] = $v }
      }
    }
    foreach ($key in @("mean_us", "p50_us", "p99_us", "p999_us", "max_us")) {
      $metric = $key -replace "_us$", ""
      $rows += [pscustomobject]@{
        Workload = "tail $metric (us)"
        Pyrel_interp = ""
        Pyrel_vm = Format-Us $kvm[$key]
        Pyrel_native = Format-Us $knat[$key]
        Java21   = Format-Us $jv[$key]
      }
    }
    continue
  }

  $key = "us"
  $ki = Invoke-Best { & $pyrel run $file --backend=interp } $key $Reps
  $kv = Invoke-Best { & $pyrel run $file --backend=vm } $key $Reps
  $kn = Invoke-Best { & $exe } $key $Reps
  $j  = Invoke-Best { & $java -cp $javaOut $class } $key $Reps
  $rows += [pscustomobject]@{
    Workload = "$b (us)"
    Pyrel_interp = Format-Us $ki
    Pyrel_vm = Format-Us $kv
    Pyrel_native = Format-Us $kn
    Java21   = Format-Us $j
  }
}

# Startup: wall clock, whole process, best of seven.
function Measure-Startup {
  param([scriptblock]$Run, [int]$N = 7)
  $best = [double]::MaxValue
  for ($i = 0; $i -lt $N; $i++) {
    $t = (Measure-Command { & $Run | Out-Null }).TotalMilliseconds
    if ($t -lt $best) { $best = $t }
  }
  return $best
}

$startK   = Measure-Startup { & (Join-Path $outDir "startup.exe") }
$startJ   = Measure-Startup { & $java -cp $javaOut Hello }
$rows += [pscustomobject]@{
  Workload = "startup (ms wall)"
  Pyrel_interp = ""
  Pyrel_vm = ""
  Pyrel_native = "{0:N1}" -f $startK
  Java21   = "{0:N1}" -f $startJ
}

$rows | Format-Table -AutoSize | Out-String -Width 120
