param(
    [switch]$Fix
)

$ErrorActionPreference = "Stop"
$files = Get-ChildItem -Path src, tests -Include *.cpp, *.h -Recurse -File | ForEach-Object { $_.FullName }

$clangFormat = Get-Command clang-format -ErrorAction SilentlyContinue
if ($clangFormat) {
    if ($Fix) {
        & clang-format -i @files
        Write-Host "Formatted $($files.Count) C/C++ files." -ForegroundColor Green
    } else {
        & clang-format --dry-run --Werror @files
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        Write-Host "clang-format check passed ($($files.Count) files)." -ForegroundColor Green
    }
} else {
    Write-Warning "clang-format not found; skipping format check."
}

$cppcheck = Get-Command cppcheck -ErrorAction SilentlyContinue
if ($cppcheck) {
    & cppcheck --enable=warning,style,performance,portability --inline-suppr --error-exitcode=1 -I src src/
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host "cppcheck passed." -ForegroundColor Green
} else {
    Write-Warning "cppcheck not found; skipping static analysis."
}
