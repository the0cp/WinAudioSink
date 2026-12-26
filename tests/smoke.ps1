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
    private static extern bool GetClientRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")]
    private static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int width, int height, int flags);
    [DllImport("user32.dll")]
    private static extern int GetDpiForWindow(IntPtr window);
    [DllImport("user32.dll")]
    private static extern int GetWindowLong(IntPtr window, int index);
    [DllImport("user32.dll")]
    private static extern bool IsIconic(IntPtr window);
    [DllImport("user32.dll")]
    private static extern bool IsZoomed(IntPtr window);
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
    public static bool Minimized() { return Visible() && IsIconic(Window()); }
    public static bool Maximized() { return Visible() && IsZoomed(Window()); }
    public static bool Opened() { return Visible() && !IsIconic(Window()); }
    public static bool AlignedDeviceRow() {
        var window = Window();
        Rect icon, name, status, action, output;
        return GetWindowRect(GetDlgItem(window, 200), out icon) &&
               GetWindowRect(GetDlgItem(window, 201), out name) &&
               GetWindowRect(GetDlgItem(window, 202), out status) &&
               GetWindowRect(GetDlgItem(window, 1000), out action) &&
               GetWindowRect(GetDlgItem(window, 13), out output) &&
               name.Left == status.Left && name.Left == output.Left && name.Right < action.Left &&
               Math.Abs(icon.Top + icon.Bottom - action.Top - action.Bottom) <= 2;
    }
    public static bool NativeFrame() {
        int style = GetWindowLong(Window(), -16), ex = GetWindowLong(Window(), -20);
        const int overlapped = 0x00CF0000, appWindow = 0x40000, toolWindow = 0x80, topmost = 8;
        return (style & overlapped) == overlapped && (style & 0x80000000) == 0 &&
               (ex & (appWindow | toolWindow | topmost)) == appWindow;
    }
    public static void ResizeClient(int width, int height) {
        var previous = SetThreadDpiAwarenessContext((IntPtr)(-4));
        try {
            Rect outer, inner;
            var window = Window();
            int dpi = GetDpiForWindow(window);
            if (!GetWindowRect(window, out outer) || !GetClientRect(window, out inner) ||
                !SetWindowPos(window, IntPtr.Zero, 0, 0, width * dpi / 96 + outer.Right - outer.Left - inner.Right,
                    height * dpi / 96 + outer.Bottom - outer.Top - inner.Bottom, 0x16))
                throw new Exception("Cannot resize window");
        } finally {
            SetThreadDpiAwarenessContext(previous);
        }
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
$settingsKey = 'HKCU:\Software\BluetoothReceiver'
$settings = Get-ItemProperty -LiteralPath $settingsKey -ErrorAction SilentlyContinue
if (!$DeviceFixture -and $settings.AutoConnect) {
    throw 'Disable automatic connection before testing so the hardware test only targets the requested device.'
}
$process = Start-Process -FilePath $exe -ArgumentList '--background' -PassThru -WindowStyle Hidden
try {
    Wait-ForPanelState 'background launch' { [ReceiverTest]::Window() -ne [IntPtr]::Zero -and ![ReceiverTest]::Visible() }
    $second = Start-Process -FilePath $exe -WindowStyle Hidden -PassThru
    Wait-ForPanelState 'second launch opens the existing window' {
        $second.HasExited -and !$process.HasExited -and [ReceiverTest]::Opened() -and [ReceiverTest]::Read(101) -eq 'Settings'
    }
    Wait-ForPanelState 'device list or pairing link' {
        [ReceiverTest]::Read(201) -or [ReceiverTest]::Read(21) -eq 'No audio sources'
    }
    Wait-ForPanelState 'native taskbar window without a duplicate hide button' {
        [ReceiverTest]::Opened() -and [ReceiverTest]::NativeFrame() -and ![ReceiverTest]::Read(109)
    }
    Wait-ForPanelState 'client area uses normal Windows hit testing' {
        [ReceiverTest]::HitTest(11) -eq 1 -and [ReceiverTest]::HitTest(101) -eq 1
    }
    [ReceiverTest]::Send(0x06) # WM_ACTIVATE / WA_INACTIVE
    Wait-ForPanelState 'focus loss leaves window open' { [ReceiverTest]::Opened() }
    [ReceiverTest]::Send(0x112, 0xF020) # SC_MINIMIZE
    Wait-ForPanelState 'minimize keeps a visible taskbar window' { [ReceiverTest]::Minimized() }
    [ReceiverTest]::Send(0x112, 0xF120) # SC_RESTORE
    Wait-ForPanelState 'taskbar restore' { [ReceiverTest]::Opened() }
    [ReceiverTest]::Send(0x112, 0xF030) # SC_MAXIMIZE
    Wait-ForPanelState 'maximize' { [ReceiverTest]::Maximized() }
    [ReceiverTest]::Send(0x112, 0xF120)
    Wait-ForPanelState 'restore from maximized' { [ReceiverTest]::Opened() -and ![ReceiverTest]::Maximized() }
    [ReceiverTest]::Click(101)
    Wait-ForPanelState 'settings' {
        [ReceiverTest]::Read(105) -eq 'Start at sign-in' -and [ReceiverTest]::Read(107) -eq 'Exit' -and
        [ReceiverTest]::Read(110) -eq 'Close to tray' -and ![ReceiverTest]::Read(109)
    }
    if ($settings.CloseToTray -eq 0) { [ReceiverTest]::Click(110) }
    [ReceiverTest]::Send(0x10) # WM_CLOSE
    Wait-ForPanelState 'hide settings to tray' { ![ReceiverTest]::Visible() }
    [ReceiverTest]::TrayClick()
    Wait-ForPanelState 'tray click returns to the same view' {
        [ReceiverTest]::Opened() -and [ReceiverTest]::Read(10) -eq 'Settings'
    }
    [ReceiverTest]::Escape()
    Wait-ForPanelState 'Escape returns from settings' { [ReceiverTest]::Read(11) -eq 'Bluetooth devices' }
    [ReceiverTest]::Escape()
    Start-Sleep -Milliseconds 150
    Wait-ForPanelState 'Escape leaves the main window open' { [ReceiverTest]::Opened() }
    [ReceiverTest]::Send(0x112, 0xF020)
    [ReceiverTest]::TrayClick()
    Wait-ForPanelState 'tray restores a minimized window' { [ReceiverTest]::Opened() }
    [ReceiverTest]::TrayClick()
    Wait-ForPanelState 'tray click keeps visible window open' { [ReceiverTest]::Opened() }
    [ReceiverTest]::Send(0x112, 0xF020)
    $again = Start-Process -FilePath $exe -WindowStyle Hidden -PassThru
    Wait-ForPanelState 'second launch restores minimized instance' {
        $again.HasExited -and !$process.HasExited -and [ReceiverTest]::Opened()
    }
    [ReceiverTest]::Send(0x112, 0xF060) # SC_CLOSE
    Wait-ForPanelState 'system close hides to tray' { !$process.HasExited -and ![ReceiverTest]::Visible() }
    [ReceiverTest]::TrayClick()
    [ReceiverTest]::Click(101)
    [ReceiverTest]::Click(102)
    Wait-ForPanelState 'return to main window' { [ReceiverTest]::Read(11) -eq 'Bluetooth devices' }
    if ($DeviceFixture) {
        Wait-ForPanelState 'three independent source rows' {
            [ReceiverTest]::Read(201) -eq 'Pixel 8' -and [ReceiverTest]::Read(204) -eq 'Galaxy S24' -and
            [ReceiverTest]::Read(207) -eq 'iPhone 15' -and [ReceiverTest]::Read(1002) -eq 'Connect'
        }
        $threeRows = [ReceiverTest]::Height()
        [ReceiverTest]::Send(0x8041,1)
        $oneRow = [ReceiverTest]::Height()
        Wait-ForPanelState 'one source uses a compact window' {
            $oneRow -lt $threeRows -and [ReceiverTest]::Read(201) -eq 'Pixel 8' -and ![ReceiverTest]::Read(1001)
        }
        Wait-ForPanelState 'device text aligns with output and the button centers on the row' {
            [ReceiverTest]::AlignedDeviceRow() -and [ReceiverTest]::Read(13) -eq 'Speakers (Realtek Audio)'
        }
        [ReceiverTest]::Click(101)
        Wait-ForPanelState 'settings expands for all three switches' {
            [ReceiverTest]::Height() -gt $oneRow -and [ReceiverTest]::Read(110) -eq 'Close to tray'
        }
        [ReceiverTest]::Click(102)
        Wait-ForPanelState 'returning from settings restores the compact height' { [ReceiverTest]::Height() -eq $oneRow }
        [ReceiverTest]::Send(0x8041,0)
        Wait-ForPanelState 'empty state also fits in one row' {
            [ReceiverTest]::Height() -eq $oneRow -and [ReceiverTest]::Read(103) -eq 'Pair device'
        }
        [ReceiverTest]::Send(0x8041,2)
        Wait-ForPanelState 'two rows fit without pagination' {
            [ReceiverTest]::Height() -gt $oneRow -and [ReceiverTest]::Height() -lt $threeRows -and
            [ReceiverTest]::Read(204) -eq 'Galaxy S24' -and ![ReceiverTest]::Read(14)
        }
        [ReceiverTest]::Send(0x8041,4)
        Wait-ForPanelState 'additional devices get a separate navigation row' {
            [ReceiverTest]::Read(14) -eq '1–3 of 4' -and [ReceiverTest]::Height() -gt $threeRows
        }
        [ReceiverTest]::Send(0x8041,3)
        Wait-ForPanelState 'removing the fourth device removes navigation space' {
            [ReceiverTest]::Height() -eq $threeRows -and ![ReceiverTest]::Read(14)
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
        [ReceiverTest]::Send(0x112, 0xF020)
        [ReceiverTest]::Send(0x112, 0xF060)
        Wait-ForPanelState 'close from the taskbar hides a minimized window' { ![ReceiverTest]::Visible() }
        [ReceiverTest]::TrayClick()
        Wait-ForPanelState 'tray restores the same connected device after closing' {
            [ReceiverTest]::Opened() -and [ReceiverTest]::Read(208) -eq 'Connected'
        }
        [ReceiverTest]::ResizeClient(450, 240)
        Wait-ForPanelState 'shrinking the window paginates the device list' {
            [ReceiverTest]::Read(14) -eq '1–1 of 3' -and [ReceiverTest]::Read(113) -eq 'Show active'
        }
        [ReceiverTest]::Click(113)
        Wait-ForPanelState 'active device is reachable in a small window' {
            [ReceiverTest]::Read(201) -eq 'iPhone 15' -and [ReceiverTest]::Read(202) -eq 'Connected'
        }
        [ReceiverTest]::ResizeClient(560, 470)
        Wait-ForPanelState 'growing the window shows more devices without losing the connection' {
            [ReceiverTest]::Read(208) -eq 'Connected' -and ![ReceiverTest]::Read(14)
        }
        [ReceiverTest]::Send(0x8041,5)
        Wait-ForPanelState 'five devices fit on one page' {
            [ReceiverTest]::Read(213) -like 'Work phone*' -and ![ReceiverTest]::Read(112)
        }
        [ReceiverTest]::Send(0x8041,6)
        Wait-ForPanelState 'sixth device adds navigation' { [ReceiverTest]::Read(14) -eq '1–5 of 6' }
        $pagedHeight = [ReceiverTest]::Height()
        [ReceiverTest]::Send(0x8041,24)
        Wait-ForPanelState '24 sources keep the same window height' {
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
        [ReceiverTest]::Send(0x112, 0xF020)
        Wait-ForPanelState 'minimize while connected' { [ReceiverTest]::Minimized() }
        [ReceiverTest]::TrayClick()
        Wait-ForPanelState 'connection retained after minimize' {
            [ReceiverTest]::Opened() -and [ReceiverTest]::Read(202) -eq 'Connected'
        }
    }
    [ReceiverTest]::Send(0x10)
    Wait-ForPanelState 'hide to tray' {
        !$process.HasExited -and ![ReceiverTest]::IsWindowVisible([ReceiverTest]::Window())
    }
    [ReceiverTest]::Send(0x8002)
    Wait-ForPanelState 'reopen window' { [ReceiverTest]::Opened() }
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
    if ($DeviceFixture) {
        [ReceiverTest]::Click(110)
        [ReceiverTest]::Send(0x112, 0xF060)
        Wait-ForPanelState 'close exits when Close to tray is off' { $process.HasExited -and $process.ExitCode -eq 0 }
        $process = Start-Process -FilePath $exe -WindowStyle Hidden -PassThru
        Wait-ForPanelState 'reopen after changing close behavior' { [ReceiverTest]::Opened() }
        [ReceiverTest]::Send(0x10)
        Wait-ForPanelState 'close preference survives restart' { $process.HasExited -and $process.ExitCode -eq 0 }
        $process = Start-Process -FilePath $exe -WindowStyle Hidden -PassThru
        Wait-ForPanelState 'open to re-enable Close to tray' { [ReceiverTest]::Opened() }
        [ReceiverTest]::Click(101)
        [ReceiverTest]::Click(110)
        [ReceiverTest]::Send(0x10)
        Wait-ForPanelState 're-enabled close hides again' { !$process.HasExited -and ![ReceiverTest]::Visible() }
        [ReceiverTest]::TrayClick()
    }
    [ReceiverTest]::Click(107)
    Wait-ForPanelState 'normal exit' { $process.HasExited -and $process.ExitCode -eq 0 }
} finally {
    if (!$process.HasExited) { [ReceiverTest]::Send(0x111,107) }
    if ($DeviceFixture -or $settings.CloseToTray -eq 0) {
        if ($null -eq $settings.CloseToTray) {
            Remove-ItemProperty -LiteralPath $settingsKey -Name CloseToTray -ErrorAction SilentlyContinue
        } else {
            Set-ItemProperty -LiteralPath $settingsKey -Name CloseToTray -Value $settings.CloseToTray
        }
    }
}
