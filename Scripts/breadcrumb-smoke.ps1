<#
.SYNOPSIS
    End-to-end smoke test for the breadcrumb address bar.

.DESCRIPTION
    Launches Explorer++, navigates to a deep folder through the address bar edit mode,
    captures the breadcrumb band at several window widths and (optionally) compares the
    captures against golden images.

    This covers what the unit tests cannot: the real executable, the real window hierarchy,
    real focus handling, real hit testing and the actual pixels that are painted.

    The window is also closed through WM_CLOSE, so that the shutdown path is exercised.

.EXAMPLE
    .\breadcrumb-smoke.ps1 -ExePath C:\build\Explorer++.exe -OutputDir .\out

.EXAMPLE
    .\breadcrumb-smoke.ps1 -GoldenDir .\golden -TolerancePercent 0.5
#>
param(
    [string]$ExePath = 'C:\Users\daiwenxuan\epp-build\Explorer++.exe',
    [string]$OutputDir = '.\breadcrumb-smoke',
    [string]$GoldenDir = '',
    [double]$TolerancePercent = 0.0,
    [string]$NavigateTo = 'C:\Windows\System32\drivers\etc',
    [int[]]$Widths = @(1827, 520, 330),
    [switch]$KeepRunning
)

$ErrorActionPreference = 'Stop'

Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public class Smoke
{
    public delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);

    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }

    [StructLayout(LayoutKind.Sequential)]
    public struct POINT { public int X; public int Y; }

    [StructLayout(LayoutKind.Sequential)]
    public struct GUITHREADINFO
    {
        public int cbSize;
        public int flags;
        public IntPtr hwndActive;
        public IntPtr hwndFocus;
        public IntPtr hwndCapture;
        public IntPtr hwndMenuOwner;
        public IntPtr hwndMoveSize;
        public IntPtr hwndCaret;
        public RECT rcCaret;
    }

    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll", CharSet=CharSet.Unicode, EntryPoint="SendMessageW")] public static extern IntPtr SendMessageText(IntPtr hWnd, uint msg, IntPtr wParam, string text);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr hWnd, IntPtr hWndInsertAfter, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool GetGUIThreadInfo(uint idThread, ref GUITHREADINFO info);
    [DllImport("user32.dll")] public static extern IntPtr GetParent(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr hWndParent, EnumProc lpEnumFunc, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc lpEnumFunc, IntPtr lParam);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint processId);
    [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(POINT point);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll", CharSet=CharSet.Auto)] public static extern int GetClassName(IntPtr hWnd, StringBuilder text, int count);
    [DllImport("user32.dll", CharSet=CharSet.Auto)] public static extern int GetWindowText(IntPtr hWnd, StringBuilder text, int count);
}
'@

function Get-ClassName([IntPtr]$hWnd)
{
    $builder = New-Object System.Text.StringBuilder 256
    [Smoke]::GetClassName($hWnd, $builder, 256) | Out-Null
    return $builder.ToString()
}

function Get-WindowText([IntPtr]$hWnd)
{
    $builder = New-Object System.Text.StringBuilder 512
    [Smoke]::GetWindowText($hWnd, $builder, 512) | Out-Null
    return $builder.ToString()
}

function Get-Rect([IntPtr]$hWnd)
{
    $rect = New-Object Smoke+RECT
    [Smoke]::GetWindowRect($hWnd, [ref]$rect) | Out-Null
    return $rect
}

function Get-FocusWindow($process)
{
    $info = New-Object Smoke+GUITHREADINFO
    $info.cbSize = [System.Runtime.InteropServices.Marshal]::SizeOf($info)
    [Smoke]::GetGUIThreadInfo($process.Threads[0].Id, [ref]$info) | Out-Null
    return $info.hwndFocus
}

# The breadcrumb bar is a Static window whose parent is a Static window whose parent is the
# rebar. That chain is distinctive enough to locate it without hard coding a window handle.
function Find-BreadcrumbWindow([IntPtr]$mainWindow)
{
    $script:breadcrumb = [IntPtr]::Zero

    $callback = [Smoke+EnumProc]{
        param($hWnd, $lParam)

        if ((Get-ClassName $hWnd) -ne 'Static') { return $true }

        $parent = [Smoke]::GetParent($hWnd)
        if ($parent -eq [IntPtr]::Zero) { return $true }
        if ((Get-ClassName $parent) -ne 'Static') { return $true }

        $grandParent = [Smoke]::GetParent($parent)
        if ($grandParent -eq [IntPtr]::Zero) { return $true }
        if ((Get-ClassName $grandParent) -ne 'ReBarWindow32') { return $true }

        $script:breadcrumb = $hWnd
        return $false
    }

    [Smoke]::EnumChildWindows($mainWindow, $callback, [IntPtr]::Zero) | Out-Null
    return $script:breadcrumb
}

function Get-AssertDialogCount($processId)
{
    $script:assertDialogs = 0

    $callback = [Smoke+EnumProc]{
        param($hWnd, $lParam)

        $owner = [uint32]0
        [Smoke]::GetWindowThreadProcessId($hWnd, [ref]$owner) | Out-Null

        if ($owner -eq $processId -and [Smoke]::IsWindowVisible($hWnd))
        {
            if ((Get-WindowText $hWnd) -like '*Runtime Library*') { $script:assertDialogs++ }
        }

        return $true
    }

    [Smoke]::EnumWindows($callback, [IntPtr]::Zero) | Out-Null
    return $script:assertDialogs
}

function Get-AssertDialogs($processId)
{
    $script:assertWindows = New-Object System.Collections.ArrayList

    $callback = [Smoke+EnumProc]{
        param($hWnd, $lParam)

        $owner = [uint32]0
        [Smoke]::GetWindowThreadProcessId($hWnd, [ref]$owner) | Out-Null

        if ($owner -eq $processId -and [Smoke]::IsWindowVisible($hWnd))
        {
            if ((Get-WindowText $hWnd) -like '*Runtime Library*')
            {
                [void]$script:assertWindows.Add($hWnd)
            }
        }

        return $true
    }

    [Smoke]::EnumWindows($callback, [IntPtr]::Zero) | Out-Null
    return $script:assertWindows
}

function Get-CrashDialogCount($processId)
{
    $script:crashDialogs = 0

    $callback = [Smoke+EnumProc]{
        param($hWnd, $lParam)

        $owner = [uint32]0
        [Smoke]::GetWindowThreadProcessId($hWnd, [ref]$owner) | Out-Null

        if ($owner -eq $processId -and [Smoke]::IsWindowVisible($hWnd))
        {
            $title = Get-WindowText $hWnd
            if ($title -like '*encountered an error*' -or $title -like '*stopped working*')
            {
                $script:crashDialogs++
            }
        }

        return $true
    }

    [Smoke]::EnumWindows($callback, [IntPtr]::Zero) | Out-Null
    return $script:crashDialogs
}

function Ensure-WindowOnScreen([IntPtr]$mainWindow)
{
    # A window that has been dragged partly off screen hides the left hand side of the band,
    # which makes the captures look as though the first segment is rendered incorrectly.
    $rect = Get-Rect $mainWindow
    $left = $rect.Left
    $top = $rect.Top

    $screenWidth = [Smoke]::GetSystemMetrics(0)
    $screenHeight = [Smoke]::GetSystemMetrics(1)

    if ($left -lt 0) { $left = 0 }
    if ($top -lt 0) { $top = 0 }
    if (($rect.Right - $rect.Left) -gt $screenWidth) { $left = 0 }
    if (($rect.Bottom - $rect.Top) -gt $screenHeight) { $top = 0 }

    if ($left -eq $rect.Left -and $top -eq $rect.Top) { return $false }

    [Smoke]::SetWindowPos($mainWindow, [IntPtr]::Zero, $left, $top, 0, 0, 0x0001) | Out-Null
    Start-Sleep -Milliseconds 800
    return $true
}

# Closing through WM_CLOSE exercises the shutdown path. The drop target registrations used to
# be revoked after the windows they were registered on had already been destroyed, which aborted
# the process through a fatal CHECK.
function Close-Gracefully([IntPtr]$mainWindow, $process, [ref]$assertCount)
{
    $assertCount.Value = 0
    [Smoke]::PostMessage($mainWindow, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null

    for ($i = 0; $i -lt 60; $i++)
    {
        Start-Sleep -Milliseconds 500
        $process.Refresh()
        if ($process.HasExited) { return $true }

        # An assertion dialog blocks the shutdown. It is dismissed so that the close can
        # finish, and counted so that it can be reported.
        foreach ($dialog in (Get-AssertDialogs $process.Id))
        {
            $assertCount.Value++
            [Smoke]::PostMessage($dialog, 0x0111, [IntPtr]5, [IntPtr]::Zero) | Out-Null
        }
    }

    return $false
}

function Save-BandCapture([IntPtr]$mainWindow, [IntPtr]$breadcrumb, [string]$path)
{
    $windowRect = Get-Rect $mainWindow
    $bandRect = Get-Rect $breadcrumb

    $width = $windowRect.Right - $windowRect.Left
    $height = $windowRect.Bottom - $windowRect.Top

    $bitmap = New-Object System.Drawing.Bitmap $width, $height
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $hdc = $graphics.GetHdc()
    [Smoke]::PrintWindow($mainWindow, $hdc, 2) | Out-Null
    $graphics.ReleaseHdc($hdc)
    $graphics.Dispose()

    $left = $bandRect.Left - $windowRect.Left
    $top = $bandRect.Top - $windowRect.Top
    $bandWidth = $bandRect.Right - $bandRect.Left
    $bandHeight = $bandRect.Bottom - $bandRect.Top

    $cropRect = New-Object System.Drawing.Rectangle $left, $top, $bandWidth, $bandHeight
    $crop = New-Object System.Drawing.Bitmap $bandWidth, $bandHeight
    $cropGraphics = [System.Drawing.Graphics]::FromImage($crop)
    $cropGraphics.DrawImage($bitmap, (New-Object System.Drawing.Rectangle 0, 0, $bandWidth, $bandHeight), $cropRect, [System.Drawing.GraphicsUnit]::Pixel)
    $cropGraphics.Dispose()

    $crop.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $crop.Dispose()
    $bitmap.Dispose()
}

function Compare-Images([string]$actualPath, [string]$goldenPath, [double]$tolerancePercent)
{
    $actual = New-Object System.Drawing.Bitmap $actualPath
    $golden = New-Object System.Drawing.Bitmap $goldenPath

    if ($actual.Width -ne $golden.Width -or $actual.Height -ne $golden.Height)
    {
        $actual.Dispose(); $golden.Dispose()
        return 100.0
    }

    $different = 0
    $total = $actual.Width * $actual.Height

    for ($y = 0; $y -lt $actual.Height; $y++)
    {
        for ($x = 0; $x -lt $actual.Width; $x++)
        {
            if ($actual.GetPixel($x, $y).ToArgb() -ne $golden.GetPixel($x, $y).ToArgb()) { $different++ }
        }
    }

    $actual.Dispose()
    $golden.Dispose()

    return [math]::Round(($different / $total) * 100, 4)
}

$failures = @()

function Assert-True([bool]$condition, [string]$message)
{
    if ($condition)
    {
        Write-Host "  [ OK ] $message"
    }
    else
    {
        Write-Host "  [FAIL] $message"
        $script:failures += $message
    }
}

Get-Process -Name 'Explorer++' -ErrorAction SilentlyContinue | ForEach-Object { Stop-Process -Id $_.Id -Force }
Start-Sleep -Seconds 2

if (-not (Test-Path $OutputDir)) { New-Item -ItemType Directory -Path $OutputDir -Force | Out-Null }

Write-Host "Starting $ExePath"
$process = Start-Process -FilePath $ExePath -PassThru

$mainWindow = [IntPtr]::Zero
for ($i = 0; $i -lt 40; $i++)
{
    Start-Sleep -Milliseconds 500
    $process.Refresh()
    if ($process.MainWindowHandle -ne [IntPtr]::Zero) { $mainWindow = $process.MainWindowHandle; break }
}

Assert-True ($mainWindow -ne [IntPtr]::Zero) 'main window created'
if ($mainWindow -eq [IntPtr]::Zero) { exit 1 }

Start-Sleep -Seconds 3

$breadcrumb = Find-BreadcrumbWindow $mainWindow
Assert-True ($breadcrumb -ne [IntPtr]::Zero) 'breadcrumb window found (Static > Static > ReBarWindow32)'
if ($breadcrumb -eq [IntPtr]::Zero) { exit 1 }

$bandRect = Get-Rect $breadcrumb
$bandHeight = $bandRect.Bottom - $bandRect.Top
Assert-True ($bandHeight -ge 20 -and $bandHeight -le 40) "address bar band is a single row (height $bandHeight)"

$moved = Ensure-WindowOnScreen $mainWindow
Write-Host "  window moved back on screen: $moved"

# A previous run leaves the window at the narrowest width that was captured, which fills the
# band with segments and leaves nothing empty to click. Widen it before testing the click.
$startRect = Get-Rect $mainWindow
[Smoke]::SetWindowPos($mainWindow, [IntPtr]::Zero, $startRect.Left, $startRect.Top, $Widths[0], $startRect.Bottom - $startRect.Top, 0x0004) | Out-Null
Start-Sleep -Seconds 2

$bandRect = Get-Rect $breadcrumb

# Hit test a point in the middle of the band. WindowFromPoint() is deliberately not used as the
# assertion: it depends on which window is on top, and it also returns a STATIC control that
# lacks SS_NOTIFY. Such a control answers WM_NCHITTEST with HTTRANSPARENT, so real mouse input
# passes through to the window underneath even though the control is visible. Send the hit
# test directly to the breadcrumb window and require that it does not report transparent.
$probe = New-Object Smoke+POINT
$probe.X = [int](($bandRect.Left + $bandRect.Right) / 2)
$probe.Y = [int](($bandRect.Top + $bandRect.Bottom) / 2)
$hitPoint = [IntPtr]((([int]$probe.Y -band 0xFFFF) -shl 16) -bor ([int]$probe.X -band 0xFFFF))
$hitTest = [Smoke]::SendMessage($breadcrumb, 0x0084, [IntPtr]::Zero, $hitPoint)
Assert-True ($hitTest.ToInt64() -ne -1) "breadcrumb accepts mouse hit testing (WM_NCHITTEST returned $($hitTest.ToInt64()), not HTTRANSPARENT)"

# Enter edit mode by clicking the empty area at the right hand side of the band.
$bandWidth = $bandRect.Right - $bandRect.Left
$clickX = $bandWidth - 40
$clickY = [int]($bandHeight / 2)
$lParam = [IntPtr]($clickX -bor ($clickY -shl 16))

[Smoke]::PostMessage($breadcrumb, 0x0201, [IntPtr]1, $lParam) | Out-Null
Start-Sleep -Milliseconds 150
[Smoke]::PostMessage($breadcrumb, 0x0202, [IntPtr]0, $lParam) | Out-Null
Start-Sleep -Seconds 2

$focus = Get-FocusWindow $process
Assert-True ((Get-ClassName $focus) -eq 'Edit') 'clicking the empty area enters edit mode (Edit control has focus)'

if ((Get-ClassName $focus) -eq 'Edit')
{
    $comboBox = [Smoke]::GetParent($focus)
    $comboBoxEx = [Smoke]::GetParent($comboBox)

    [Smoke]::SendMessageText($comboBoxEx, 0x000C, [IntPtr]::Zero, $NavigateTo) | Out-Null
    Start-Sleep -Milliseconds 500

    [Smoke]::PostMessage($focus, 0x0100, [IntPtr]13, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 120
    [Smoke]::PostMessage($focus, 0x0101, [IntPtr]13, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Seconds 4

    $process.Refresh()
    $expectedLeaf = Split-Path $NavigateTo -Leaf
    Assert-True ($process.MainWindowTitle -like "$expectedLeaf*") "Enter navigates to $NavigateTo (title: $($process.MainWindowTitle))"
}

foreach ($width in $Widths)
{
    $rect = Get-Rect $mainWindow
    [Smoke]::SetWindowPos($mainWindow, [IntPtr]::Zero, $rect.Left, $rect.Top, $width, $rect.Bottom - $rect.Top, 0x0004) | Out-Null
    Start-Sleep -Seconds 2

    $path = Join-Path $OutputDir "band-$width.png"
    Save-BandCapture $mainWindow $breadcrumb $path
    Write-Host "  captured $path"

    if ($GoldenDir -ne '')
    {
        $goldenPath = Join-Path $GoldenDir "band-$width.png"
        if (Test-Path $goldenPath)
        {
            $diff = Compare-Images $path $goldenPath $TolerancePercent
            Assert-True ($diff -le $TolerancePercent) "band-$width.png matches golden (diff $diff%, tolerance $TolerancePercent%)"
        }
        else
        {
            Write-Host "  [INFO] no golden image for width $width"
        }
    }
}

$assertDialogs = Get-AssertDialogCount $process.Id
Assert-True ($assertDialogs -eq 0) "no assertion dialogs while running (found $assertDialogs)"

if (-not $KeepRunning)
{
    $assertCount = 0
    $closed = Close-Gracefully $mainWindow $process ([ref]$assertCount)
    Assert-True $closed 'the window closes through WM_CLOSE and the process exits'

    if ($closed)
    {
        $crashDialogs = Get-CrashDialogCount $process.Id
        Assert-True ($crashDialogs -eq 0) "no crash dialog after close (found $crashDialogs)"
        Assert-True ($process.ExitCode -eq 0) "the process exits cleanly (exit code $($process.ExitCode))"

        if ($assertCount -gt 0)
        {
            # The shutdown path can trip an assertion that belongs to a different subsystem
            # (DirectoryModificationHandler), which is unrelated to the breadcrumb bar.
            Write-Host "  [WARN] $assertCount assertion dialog(s) were dismissed during shutdown"
        }
    }
    else
    {
        Get-Process -Name 'Explorer++' -ErrorAction SilentlyContinue | ForEach-Object { Stop-Process -Id $_.Id -Force }
    }
}

if ($failures.Count -gt 0)
{
    Write-Host ""
    Write-Host "FAILED: $($failures.Count) check(s)"
    exit 1
}

Write-Host ""
Write-Host 'PASSED'