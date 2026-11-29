param(
    [string]$Exe = "C:\1\corehostbinary\corehostw.exe",
    [string]$Arguments = "powershell.exe",
    [int]$TimeoutSeconds = 10,
    [int]$MinBrightPixels = 200
)

Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class CorehostWindowProbe
{
    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr hwnd, out RECT rect);
    [DllImport("user32.dll")]
    public static extern bool PrintWindow(IntPtr hwnd, IntPtr hdc, uint flags);
}
public struct RECT { public int Left, Top, Right, Bottom; }
'@

$process = Start-Process -FilePath $Exe -ArgumentList $Arguments -PassThru
try
{
    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    $handle = [IntPtr]::Zero
    while ([DateTime]::UtcNow -lt $deadline)
    {
        Start-Sleep -Milliseconds 250
        $process.Refresh()
        if ($process.HasExited)
        {
            throw "process exited before a window appeared"
        }
        if ($process.MainWindowHandle -ne [IntPtr]::Zero)
        {
            $handle = $process.MainWindowHandle
            break
        }
    }
    if ($handle -eq [IntPtr]::Zero)
    {
        throw "window did not appear"
    }

    Start-Sleep -Seconds 3
    $rect = New-Object RECT
    if (-not [CorehostWindowProbe]::GetWindowRect($handle, [ref]$rect))
    {
        throw "GetWindowRect failed"
    }
    $width = $rect.Right - $rect.Left
    $height = $rect.Bottom - $rect.Top
    if ($width -le 0 -or $height -le 0)
    {
        throw "invalid window rectangle"
    }

    $bitmap = New-Object System.Drawing.Bitmap $width, $height
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $hdc = $graphics.GetHdc()
    try
    {
        if (-not [CorehostWindowProbe]::PrintWindow($handle, $hdc, 2))
        {
            throw "PrintWindow failed"
        }
    }
    finally
    {
        $graphics.ReleaseHdc($hdc)
        $graphics.Dispose()
    }

    $bright = 0
    for ($y = 0; $y -lt $height; $y += 2)
    {
        for ($x = 0; $x -lt $width; $x += 2)
        {
            $pixel = $bitmap.GetPixel($x, $y)
            if ($pixel.R -ge 180 -and $pixel.G -ge 180 -and $pixel.B -ge 180)
            {
                $bright++
            }
        }
    }
    $bitmap.Dispose()

    $path = Join-Path $PSScriptRoot "verify_window.png"
    if ($bright -lt $MinBrightPixels)
    {
        throw "window looks blank: bright_pixels=$bright min=$MinBrightPixels"
    }
    Write-Host "window content ok: bright_pixels=$bright"
}
finally
{
    if (-not $process.HasExited)
    {
        $process.Kill()
        $process.WaitForExit()
    }
}
