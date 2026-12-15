# Builds every app in apps/ into bin/<Name>.hzapp, for both HorizonOS
# (32-bit) and ParadiseOS (64-bit).
#
# Needs Zig (https://ziglang.org), used as the C compiler and linker, and
# NASM (https://nasm.us) for A Box of DOS's demo programs.
#
# Usage:  .\build.ps1 -Zig C:\path\zig.exe -Nasm C:\path\nasm.exe
#         .\build.ps1                       (if zig and nasm are on your PATH)
#         .\build.ps1 -Only Piano           (one app)
param(
    [string]$Zig = "zig",
    [string]$Nasm = "nasm",
    [string]$Only = ""
)

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot
New-Item -ItemType Directory -Force build, bin | Out-Null

function Invoke-Tool([string]$exe, [string[]]$toolArgs, [string]$what) {
    $ErrorActionPreference = "Continue"
    & $exe @toolArgs 2>&1 | ForEach-Object { Write-Host "$_" }
    if ($LASTEXITCODE -ne 0) { throw "$what failed" }
}

# The apps: folder, then the name, version and description stored in the .hzapp.
$apps = @(
    @{ dir = "BoxOfDOS";    name = "A Box of DOS";      version = "1.0"; desc = "A DOS prompt in a window that runs .COM programs on an 8086 emulator." },
    @{ dir = "Checkmate";   name = "Checkmate";         version = "1.0"; desc = "Chess against the computer or a friend." },
    @{ dir = "Piano";       name = "Piano";             version = "1.0"; desc = "Play notes with the keyboard or mouse, and record a tune." },
    @{ dir = "Stopwatch";   name = "Stopwatch & Timer"; version = "1.0"; desc = "A stopwatch with laps and a countdown timer." },
    @{ dir = "StickyNotes"; name = "Sticky Notes";      version = "1.0"; desc = "Coloured notes that are saved in Documents." }
)

Invoke-Tool $Zig @("cc", "-O2", "-o", "build/mkhzapp.exe", "sdk/mkhzapp.c") "mkhzapp"
$cf = @("-ffreestanding", "-fno-pic", "-fno-stack-protector", "-O2", "-fno-builtin", "-Wall", "-Wextra", "-Wno-unused-parameter",
        "-fno-sanitize=all", "-Isdk", "-Ibuild", "-c")
$targets = @(@{ t = "x86-freestanding-none"; x = @("-mcpu=i686"); n = "32"; m = "elf_i386"; arg = "-i386" },
             @{ t = "x86_64-freestanding-none"; x = @("-mcmodel=large", "-mno-red-zone"); n = "64"; m = "elf_x86_64"; arg = "-x86_64" })

foreach ($app in $apps) {
    if ($Only -and $Only -ne $app.dir) { continue }
    $d = $app.dir
    # A Box of DOS: assemble the demo programs for its Z: drive and turn them into a C header
    if ($d -eq "BoxOfDOS") {
        $h = "/* made by build.ps1: the programs on A Box of DOS's Z: drive */`n"
        $list = "static const struct zfile zfiles[] = {`n"
        $k = 0
        foreach ($asm in Get-ChildItem apps/BoxOfDOS/demos/*.asm) {
            $com = "build/" + $asm.BaseName.ToUpper() + ".COM"
            Invoke-Tool $Nasm @("-f", "bin", $asm.FullName, "-o", $com) $asm.Name
            $bytes = [IO.File]::ReadAllBytes((Resolve-Path $com))
            $h += "static const unsigned char z$k[] = { " + (($bytes | ForEach-Object { "0x{0:X2}" -f $_ }) -join ",") + " };`n"
            $list += "    { `"$($asm.BaseName.ToUpper()).COM`", z$k, $($bytes.Length) },`n"
            $k++
        }
        foreach ($txt in Get-ChildItem apps/BoxOfDOS/demos/*.txt) {
            $bytes = [IO.File]::ReadAllBytes($txt.FullName)
            $h += "static const unsigned char z$k[] = { " + (($bytes | ForEach-Object { "0x{0:X2}" -f $_ }) -join ",") + " };`n"
            $list += "    { `"$($txt.Name.ToUpper())`", z$k, $($bytes.Length) },`n"
            $k++
        }
        [IO.File]::WriteAllText("$PSScriptRoot/build/zdrive.h", $h + $list + "};`n")
    }
    $elf = @{}
    foreach ($t in $targets) {
        $objs = @()
        foreach ($src in @(Get-ChildItem "apps/$d/*.c") + @(Get-Item sdk/hzrt.c)) {
            $o = "build/$d-$($src.BaseName)$($t.n).o"
            Invoke-Tool $Zig (@("cc", "-target", $t.t) + $t.x + $cf + @($src.FullName, "-o", $o)) "$($src.Name) ($($t.n)-bit)"
            $objs += $o
        }
        $elf[$t.arg] = "build/$d$($t.n).elf"
        Invoke-Tool $Zig (@("ld.lld", "-m", $t.m, "--emit-relocs", "-static", "-nostdlib", "-T", "sdk/app.ld", "-o", $elf[$t.arg]) + $objs) "link $d ($($t.n)-bit)"
    }
    $out = "bin/$($app.name).hzapp"
    $mk = @("-o", $out, "-name", $app.name, "-author", "HorizonOS Contributors", "-version", $app.version, "-desc", $app.desc,
            "-i386", $elf["-i386"], "-x86_64", $elf["-x86_64"])
    if (Test-Path "apps/$d/icon.bmp") { $mk += @("-icon", "apps/$d/icon.bmp") }
    Invoke-Tool "$PSScriptRoot/build/mkhzapp.exe" $mk "mkhzapp $d"
    Write-Host ("{0,-24} {1,7} bytes" -f "$($app.name).hzapp", (Get-Item $out).Length)
}