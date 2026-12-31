# info(p).is_link is true for a symbolic link or a junction only. A reparse point of another kind (OneDrive placeholder, deduplicated file)
# is an ordinary file or folder. The test puts a third-party reparse tag on its own file and folder, which needs no admin rights.
$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root
$t = Join-Path $root "build\reparse_win"
foreach ($l in "$t\junction", "$t\symdir") { if (Test-Path -LiteralPath $l) { & cmd /c rmdir $l } }   # removes the link only, never what it points at
if (Test-Path -LiteralPath "$t\tagged_folder") { & cmd /c rmdir "$t\tagged_folder" }   # PowerShell cannot remove these two
& cmd /c "del /f /q `"$t\tagged_file`" >nul 2>nul"
Remove-Item -Recurse -Force $t -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$t\folder", "$t\tagged_folder" | Out-Null
Set-Content -LiteralPath "$t\file.txt" -Value "x" -NoNewline
Set-Content -LiteralPath "$t\tagged_file" -Value "x" -NoNewline
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class HuaReparse {
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr CreateFileW(string p, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool DeviceIoControl(IntPtr h, uint code, byte[] inb, int inl, IntPtr outb, int outl, out int got, IntPtr ov);
    [DllImport("kernel32.dll")]
    static extern bool CloseHandle(IntPtr h);
    // REPARSE_GUID_DATA_BUFFER: tag (a non-Microsoft one), data length, reserved, GUID, data. Returns 0 or the Windows error.
    public static int Tag(string path, uint tag) {
        IntPtr h = CreateFileW(path, 0x40000000u, 7u, IntPtr.Zero, 3u, 0x02200000u, IntPtr.Zero);
        if (h == new IntPtr(-1)) return Marshal.GetLastWin32Error();
        byte[] b = new byte[28];
        BitConverter.GetBytes(tag).CopyTo(b, 0);
        b[4] = 4;
        new Guid("6f0c2f0e-54a3-4b0e-9a55-1d2f3a4b5c6d").ToByteArray().CopyTo(b, 8);
        int got;
        bool ok = DeviceIoControl(h, 0x000900A4u, b, b.Length, IntPtr.Zero, 0, out got, IntPtr.Zero);
        int e = ok ? 0 : Marshal.GetLastWin32Error();
        CloseHandle(h);
        return e;
    }
}
'@
foreach ($p in "$t\tagged_file", "$t\tagged_folder") {
    $e = [HuaReparse]::Tag($p, 0x00000123)
    if ($e -ne 0) { Write-Output "FAIL reparse_win: could not tag $p (error $e)"; exit 1 }
}
& cmd /c mklink /J "$t\junction" "$t\folder" | Out-Null
$want = @("file.txt link=false folder=false", "folder link=false folder=true", "tagged_file link=false folder=false", "tagged_folder link=false folder=true", "junction link=true folder=true")
$paths = @("$t\file.txt", "$t\folder", "$t\tagged_file", "$t\tagged_folder", "$t\junction")
# symbolic links need developer mode or admin rights: checked only where they can be made
& cmd /c "mklink /D `"$t\symdir`" `"$t\folder`" >nul 2>nul"
& cmd /c "mklink `"$t\symfile`" `"$t\file.txt`" >nul 2>nul"
& cmd /c "mklink `"$t\dangling`" `"$t\none`" >nul 2>nul"
if ($LASTEXITCODE -eq 0) {
    $want += "symdir link=true folder=true", "symfile link=true folder=false", "dangling link=true folder=false"
    $paths += "$t\symdir", "$t\symfile", "$t\dangling"
} else { Write-Output "note: symbolic links cannot be made here; junction checked only" }
$out = @(& .\hua.cmd run compiler\tests\reparse_win\probe.hua -- @paths 2>&1 | ForEach-Object { "$_" })
foreach ($l in "$t\junction", "$t\symdir") { if (Test-Path -LiteralPath $l) { & cmd /c rmdir $l } }
if (Test-Path -LiteralPath "$t\tagged_folder") { & cmd /c rmdir "$t\tagged_folder" }
& cmd /c "del /f /q `"$t\tagged_file`" >nul 2>nul"
$bad = @($want | Where-Object { $out -notcontains $_ })
if ((Test-Path -LiteralPath "$t\tagged_file") -or (Test-Path -LiteralPath "$t\tagged_folder")) { $bad += "the tagged file and folder removed again" }
if ($bad.Count -gt 0) {
    Write-Output "FAIL reparse_win: missing [$($bad -join '; ')]"
    $out | ForEach-Object { Write-Output $_ }
    exit 1
}
Write-Output "PASS reparse_win ($($want.Count) checks)"
