$mingwBin = 'C:\Environment\msys64\mingw64\bin'
if (-not (Test-Path -LiteralPath (Join-Path $mingwBin 'g++.exe'))) {
    $mingwBin = Split-Path -Parent (Get-Command g++.exe -ErrorAction Stop).Source
}
$compiler = Join-Path $mingwBin 'g++.exe'
$compileFlags = '-std=c++20', '-Os', '-static', '-fno-exceptions', '-fno-rtti'
$hostLibraries = '-lcomctl32', '-lshell32', '-luser32', '-lgdi32', '-lpsapi', '-luxtheme', '-lpng16', '-lz', '-lwtsapi32', '-ladvapi32', '-lole32', '-luuid', '-lsetupapi', '-lcomdlg32', '-lmpr', '-lyaml'
