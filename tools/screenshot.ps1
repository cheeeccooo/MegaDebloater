# Saves a PNG of the MegaDebloater window only (not the rest of the screen).
# Development aid: lets Claude Code look at the UI.
#
# Usage: powershell -ExecutionPolicy Bypass -File tools\screenshot.ps1 -Out shot.png [-WaitSeconds 60] [-Method print|screen]
#   print  (default) PrintWindow with PW_RENDERFULLCONTENT: works even if other windows cover the app.
#   screen copies the screen area of the window: use it if "print" returns a black image.

param(
    [Parameter(Mandatory = $true)][string]$Out,
    [int]$WaitSeconds = 60,
    [ValidateSet('print', 'screen')][string]$Method = 'print',
    [string]$Class = 'MegaDebloaterWindow'   # window class to capture (other values only to test the script)
)

Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class MdWin {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, IntPtr title);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern IntPtr SetProcessDpiAwarenessContext(IntPtr ctx);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int attr, out RECT r, int size);
}
'@

# Physical pixels, whatever the display scale.
[void][MdWin]::SetProcessDpiAwarenessContext([IntPtr]-4)

$hwnd = [IntPtr]::Zero
$deadline = (Get-Date).AddSeconds($WaitSeconds)
while ($hwnd -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline) {
    $hwnd = [MdWin]::FindWindowW($Class, [IntPtr]::Zero)
    if ($hwnd -eq [IntPtr]::Zero) { Start-Sleep -Milliseconds 300 }
}
if ($hwnd -eq [IntPtr]::Zero) { Write-Error 'Finestra di MegaDebloater non trovata.'; exit 1 }
if ([MdWin]::IsIconic($hwnd)) { Write-Error 'La finestra è ridotta a icona.'; exit 1 }
Start-Sleep -Milliseconds 700   # let the first frames render

$win = New-Object MdWin+RECT
[void][MdWin]::GetWindowRect($hwnd, [ref]$win)
# Visible bounds, without the invisible resize borders of Windows 11.
$vis = New-Object MdWin+RECT
if ([MdWin]::DwmGetWindowAttribute($hwnd, 9, [ref]$vis, 16) -ne 0) { $vis = $win }
$w = $vis.Right - $vis.Left
$h = $vis.Bottom - $vis.Top

$shot = New-Object System.Drawing.Bitmap $w, $h
$g = [System.Drawing.Graphics]::FromImage($shot)
if ($Method -eq 'print') {
    $full = New-Object System.Drawing.Bitmap ($win.Right - $win.Left), ($win.Bottom - $win.Top)
    $fg = [System.Drawing.Graphics]::FromImage($full)
    $hdc = $fg.GetHdc()
    $ok = [MdWin]::PrintWindow($hwnd, $hdc, 2)   # PW_RENDERFULLCONTENT
    $fg.ReleaseHdc($hdc); $fg.Dispose()
    if (-not $ok) { Write-Error 'PrintWindow non riuscita: riprova con -Method screen.'; exit 1 }
    $g.DrawImage($full, (New-Object System.Drawing.Rectangle 0, 0, $w, $h),
        ($vis.Left - $win.Left), ($vis.Top - $win.Top), $w, $h, [System.Drawing.GraphicsUnit]::Pixel)
    $full.Dispose()
} else {
    $g.CopyFromScreen($vis.Left, $vis.Top, 0, 0, (New-Object System.Drawing.Size $w, $h))
}
$g.Dispose()

$dir = Split-Path -Parent $Out
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir | Out-Null }
$shot.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$shot.Dispose()
Write-Host "Salvata $Out (${w}x${h})"
