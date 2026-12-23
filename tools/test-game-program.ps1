param([string] $CjsonDirectory)
$ErrorActionPreference='Stop'
$project=Split-Path -Parent $PSScriptRoot
if (!$CjsonDirectory) { $CjsonDirectory=Join-Path $project '.local/game-tests' }
if (!(Test-Path -LiteralPath (Join-Path $CjsonDirectory 'cJSON.c'))) {
    throw 'Host tests need the matching cJSON 1.7.17 source. See docs/game-runtime.md. Firmware builds use the installed SDK library.'
}
Push-Location $project
try {
    New-Item -ItemType Directory -Force '.local/game-tests' | Out-Null
    & gcc -std=c99 -DCJSON_HIDE_SYMBOLS -I $CjsonDirectory -c (Join-Path $CjsonDirectory 'cJSON.c') -o .local/game-tests/cJSON.o
    if ($LASTEXITCODE -ne 0) {throw 'cJSON host compilation failed'}
    & g++ -std=c++11 -Wall -Wextra -DCJSON_HIDE_SYMBOLS -I $CjsonDirectory -I firmware/esp32/src tools/game-program-harness.cpp firmware/esp32/src/game_program.cpp .local/game-tests/cJSON.o -o .local/game-tests/game-program-test.exe
    if ($LASTEXITCODE -ne 0) {throw 'Game interpreter host compilation failed'}
    & node --test tools/game-program.test.mjs
    if ($LASTEXITCODE -ne 0) {throw 'Game interpreter tests failed'}
} finally {Pop-Location}
