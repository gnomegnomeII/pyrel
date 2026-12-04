param(
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]] $Args
)

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Resolve-Path (Join-Path $here "..")
$env:K_PATH = (Resolve-Path (Join-Path $root "src\main")).Path
$pyrel = Join-Path $root "build\pyrel.exe"
if (-not (Test-Path $pyrel)) {
    $pyrel = Join-Path $root "..\build\pyrel.exe"
}
& $pyrel run (Join-Path $root "src\main\R.pyl") @Args --backend=interp
exit $LASTEXITCODE
