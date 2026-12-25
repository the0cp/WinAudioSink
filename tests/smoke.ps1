[CmdletBinding(DefaultParameterSetName='Hardware')]
param(
    # Only run the connection checks when a hardware test device is explicitly named.
    [Parameter(ParameterSetName='Hardware')][string] $DeviceName,
    [Parameter(ParameterSetName='Fixture')][switch] $DeviceFixture
)
$ErrorActionPreference = 'Stop'
$target = if ($DeviceFixture) { 'build\ReceiverFixture.exe' } else { 'dist\WinAudioSink.exe' }
$exe = (Resolve-Path -LiteralPath "$PSScriptRoot\..\$target").Path
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public static class ReceiverTest {
    [StructLayout(LayoutKind.Sequential)]
    private struct Rect { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")]
    private static extern bool GetWindowRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")]
    private static extern bool GetLayeredWindowAttributes(IntPtr window, out uint color, out byte opacity, out uint flags);
    [DllImport("user32.dll")]
    private static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr FindWindow(string name, string title);
    [DllImport("user32.dll")]
    public static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")]
    public static extern IntPtr GetDlgItem(IntPtr window, int id);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr SendMessage(IntPtr window, int message, IntPtr w, StringBuilder l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr SendMessage(IntPtr window, int message, IntPtr w, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern bool PostMessage(IntPtr window, int message, IntPtr w, IntPtr l);
    public static bool Visible() { return IsWindowVisible(Window()); }
    public static int Height() {
        Rect bounds;
        if (!GetWindowRect(Window(), out bounds)) throw new Exception("Cannot read panel size");
        return bounds.Bottom - bounds.Top;
    }
    public static bool Opened() {
        uint key, flags;
        byte alpha;
        return Visible() && !GetLayeredWindowAttributes(Window(), out key, out alpha, out flags);
    }
    public static int HitTest(int id) {
        var previous = SetThreadDpiAwarenessContext((IntPtr)(-4));
        try {
            Rect rect;
            if (!GetWindowRect(GetDlgItem(Window(), id), out rect)) throw new Exception("Missing control " + id);
            int point = (((rect.Left + rect.Right) / 2) & 0xffff) | (((rect.Top + rect.Bottom) / 2) << 16);
            return SendMessage(Window(), 0x84, IntPtr.Zero, (IntPtr)point).ToInt32();
        } finally {
            SetThreadDpiAwarenessContext(previous);
        }
    }
    public static void TrayClick() { SendMessage(Window(), 0x8001, IntPtr.Zero, (IntPtr)0x10400); }
    public static void Escape() { PostMessage(Window(), 0x100, (IntPtr)27, IntPtr.Zero); }
    public static IntPtr Window() { return FindWindow("BluetoothReceiver.Flyout", null); }
    public static void Send(int message, int value = 0) {
        SendMessage(Window(), message, (IntPtr)value, null);
    }
    public static string Read(int id) {
        var value = new StringBuilder(512);
        SendMessage(GetDlgItem(Window(), id), 13, (IntPtr)value.Capacity, value);
        return value.ToString();
    }
    public static void Click(int id) {
        var item = GetDlgItem(Window(), id);
        if (item == IntPtr.Zero) throw new Exception("Missing button: " + id);
        SendMessage(item, 0xF5, IntPtr.Zero, null);
    }
}
'@

function Wait-ForPanelState([string] $Description, [scriptblock] $Condition) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    do {
        if (& $Condition) {
            Write-Output "PASS $Description"
            return
        }
        Start-Sleep -Milliseconds 100
    } while ($timer.Elapsed.TotalSeconds -lt 15)
    throw "Timeout: $Description. Device status: $([ReceiverTest]::Read(202))"
}

if ([ReceiverTest]::Window() -ne [IntPtr]::Zero) { throw 'Exit the existing tray app before testing.' }
if (!$DeviceFixture -and (Get-ItemProperty -LiteralPath 'HKCU:\Software\BluetoothReceiver' -ErrorAction SilentlyContinue).AutoConnect) {
    throw 'Disable automatic connection before testing so the hardware test only targets the requested device.'
}
$process = Start-Process -FilePath $exe -ArgumentList '--background' -PassThru -WindowStyle Hidden
try {
    Wait-ForPanelState 'background launch' { [ReceiverTest]::Window() -ne [IntPtr]::Zero }
    $second = Start-Process -FilePath $exe -WindowStyle Hidden -PassThru
    Wait-ForPanelState 'second launch opens the existing tray panel' {
        $second.HasExited -and !$process.HasExited -and [ReceiverTest]::Read(101) -eq 'Settings'
    }
    Wait-ForPanelState 'device list or pairing link' {
        [ReceiverTest]::Read(201) -or [ReceiverTest]::Read(21) -eq 'No audio sources'
    }
    [ReceiverTest]::Send(0x8002)
    Wait-ForPanelState 'visible panel with a close button' {
        [ReceiverTest]::Opened() -and [ReceiverTest]::Read(109) -eq 'Hide to tray'
    }
    # WM_NCHITTEST should report HTCAPTION for the header and HTCLIENT over its actions.
    Wait-ForPanelState 'drag main title without intercepting settings and close' {
        [ReceiverTest]::HitTest(11) -eq 2 -and [ReceiverTest]::HitTest(101) -eq 1 -and [ReceiverTest]::HitTest(109) -eq 1
    }
    [ReceiverTest]::Send(0x06) # WM_ACTIVATE / WA_INACTIVE
    Wait-ForPanelState 'focus loss leaves the panel visible' { [ReceiverTest]::Visible() }
    [ReceiverTest]::Click(101)
    Wait-ForPanelState 'settings' {
        [ReceiverTest]::Read(105) -eq 'Start at sign-in' -and [ReceiverTest]::Read(107) -eq 'Exit'
    }
    Wait-ForPanelState 'drag settings title without intercepting back and close' {
        [ReceiverTest]::HitTest(10) -eq 2 -and [ReceiverTest]::HitTest(102) -eq 1 -and [ReceiverTest]::HitTest(109) -eq 1
    }
    [ReceiverTest]::Send(0x06)
    Wait-ForPanelState 'focus loss leaves settings visible' { [ReceiverTest]::Visible() }
    [ReceiverTest]::Click(109)
    Wait-ForPanelState 'close settings to tray' { ![ReceiverTest]::Visible() }
    [ReceiverTest]::TrayClick()
    Wait-ForPanelState 'tray opens main panel' { [ReceiverTest]::Opened() -and [ReceiverTest]::Read(11) -eq 'WinAudioSink' }
    [ReceiverTest]::TrayClick()
    Wait-ForPanelState 'tray hides visible panel' { ![ReceiverTest]::Visible() }
    [ReceiverTest]::TrayClick()
    [ReceiverTest]::Escape()
    Wait-ForPanelState 'Escape hides panel' { ![ReceiverTest]::Visible() }
    [ReceiverTest]::TrayClick()
    [ReceiverTest]::TrayClick()
    [ReceiverTest]::TrayClick()
    Wait-ForPanelState 'rapid toggles finish fully visible' { [ReceiverTest]::Opened() }
    [ReceiverTest]::Send(0x112, 0xF060)
    Wait-ForPanelState 'system close hides to tray' { !$process.HasExited -and ![ReceiverTest]::Visible() }
    [ReceiverTest]::TrayClick()
    [ReceiverTest]::Click(101)
    [ReceiverTest]::Click(102)
    Wait-ForPanelState 'return to main panel' { [ReceiverTest]::Read(11) -eq 'WinAudioSink' }
    if ($DeviceFixture) {
        Wait-ForPanelState 'three independent source rows' {
            [ReceiverTest]::Read(201) -eq 'Pixel 8' -and [ReceiverTest]::Read(204) -eq 'Galaxy S24' -and
            [ReceiverTest]::Read(207) -eq 'iPhone 15' -and [ReceiverTest]::Read(1002) -eq 'Connect'
        }
        [ReceiverTest]::Click(1001)
        Wait-ForPanelState 'select second device' {
            [ReceiverTest]::Read(205) -eq 'Connected' -and [ReceiverTest]::Read(1001) -eq 'Disconnect' -and
            [ReceiverTest]::Read(1000) -eq 'Switch' -and [ReceiverTest]::Read(1002) -eq 'Switch'
        }
        [ReceiverTest]::Click(1002)
        Wait-ForPanelState 'switch to third device' {
            [ReceiverTest]::Read(205) -eq 'Paired' -and [ReceiverTest]::Read(208) -eq 'Connected'
        }
        [ReceiverTest]::Send(0x8041,5)
        Wait-ForPanelState 'five devices fit on one page' {
            [ReceiverTest]::Read(213) -like 'Work phone*' -and ![ReceiverTest]::Read(112)
        }
        [ReceiverTest]::Send(0x8041,6)
        Wait-ForPanelState 'sixth device adds navigation' { [ReceiverTest]::Read(14) -eq '1–5 of 6' }
        $pagedHeight = [ReceiverTest]::Height()
        [ReceiverTest]::Send(0x8041,24)
        Wait-ForPanelState '24 sources keep the same panel height' {
            [ReceiverTest]::Height() -eq $pagedHeight -and [ReceiverTest]::Read(14) -eq '1–5 of 24'
        }
        [ReceiverTest]::Click(112)
        Wait-ForPanelState 'active source on another page' {
            [ReceiverTest]::Read(201) -eq 'Phone 6' -and [ReceiverTest]::Read(113) -eq 'Show active'
        }
        [ReceiverTest]::Click(113)
        Wait-ForPanelState 'return to active device' {
            [ReceiverTest]::Read(208) -eq 'Connected' -and [ReceiverTest]::Read(104) -eq 'Reconnect'
        }
        [ReceiverTest]::Send(0x20A,(-120 -shl 16))
        Wait-ForPanelState 'wheel advances a page' { [ReceiverTest]::Read(14) -eq '6–10 of 24' }
        [ReceiverTest]::Click(1001)
        [ReceiverTest]::Click(111)
        [ReceiverTest]::Click(113)
        Wait-ForPanelState 'page two selects the correct source' {
            [ReceiverTest]::Read(204) -eq 'Phone 7' -and [ReceiverTest]::Read(205) -eq 'Connected'
        }
        1..3 | ForEach-Object { [ReceiverTest]::Click(112) }
        Wait-ForPanelState 'last page drops the unused fifth row' {
            [ReceiverTest]::Read(14) -eq '21–24 of 24' -and [ReceiverTest]::Read(210) -eq 'Phone 24' -and
            ![ReceiverTest]::Read(1004) -and ![ReceiverTest]::Read(112)
        }
        [ReceiverTest]::Click(1003)
        [ReceiverTest]::Send(0x8041,2)
        Wait-ForPanelState 'removing the active source clamps pagination' {
            [ReceiverTest]::Read(1000) -eq 'Connect' -and [ReceiverTest]::Read(204) -eq 'Galaxy S24' -and
            ![ReceiverTest]::Read(104) -and ![ReceiverTest]::Read(14)
        }
        [ReceiverTest]::Send(0x8041,0)
        Wait-ForPanelState 'last device removed' {
            [ReceiverTest]::Read(103) -eq 'Pair device' -and ![ReceiverTest]::Read(1000)
        }
        [ReceiverTest]::Send(0x8041,1)
        [ReceiverTest]::Click(1000)
        [ReceiverTest]::Click(1000)
        Wait-ForPanelState 'one device reappears and disconnects' {
            [ReceiverTest]::Read(202) -eq 'Paired' -and [ReceiverTest]::Read(1000) -eq 'Connect'
        }
    }
    if ($DeviceName) {
        Wait-ForPanelState "paired source $DeviceName" { [ReceiverTest]::Read(201) -eq $DeviceName }
        [ReceiverTest]::Click(1000)
        Wait-ForPanelState 'real audio connection' { [ReceiverTest]::Read(202) -eq 'Connected' }
    }
    [ReceiverTest]::Click(109)
    Wait-ForPanelState 'hide to tray' {
        !$process.HasExited -and ![ReceiverTest]::IsWindowVisible([ReceiverTest]::Window())
    }
    [ReceiverTest]::Send(0x8002)
    Wait-ForPanelState 'reopen panel' { [ReceiverTest]::Opened() }
    if ($DeviceName) {
        Wait-ForPanelState 'connection retained after hiding' { [ReceiverTest]::Read(202) -eq 'Connected' }
        [ReceiverTest]::Click(104)
        Wait-ForPanelState 'reconnect' { [ReceiverTest]::Read(202) -eq 'Connected' }
        Start-Sleep -Seconds 1
        if ([ReceiverTest]::Read(202) -ne 'Connected') { throw 'Reconnected session did not stay open.' }
        [ReceiverTest]::Click(104)
        [ReceiverTest]::Click(1000)
        Start-Sleep -Seconds 1
        Wait-ForPanelState 'cancel pending reconnect' { [ReceiverTest]::Read(202) -eq 'Paired' }
        [ReceiverTest]::Click(1000)
        Wait-ForPanelState 'connect after cancellation' { [ReceiverTest]::Read(202) -eq 'Connected' }
        [ReceiverTest]::Click(1000)
        Wait-ForPanelState 'disconnect' { [ReceiverTest]::Read(202) -eq 'Paired' }
    }
    [ReceiverTest]::Click(101)
    [ReceiverTest]::Click(107)
    Wait-ForPanelState 'normal exit' { $process.HasExited -and $process.ExitCode -eq 0 }
} finally {
    if (!$process.HasExited) { [ReceiverTest]::Send(0x111,107) }
}
