using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Threading;
using System.Text;
using System.Windows.Forms;

public static class WinUiDesktopInput
{
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int Left, Top, Right, Bottom; }

    [StructLayout(LayoutKind.Sequential)]
    private struct Mouse { public int X, Y; public uint Data, Flags, Time; public UIntPtr Extra; }
    [StructLayout(LayoutKind.Sequential)]
    private struct Keyboard { public ushort Key, Scan; public uint Flags, Time; public UIntPtr Extra; }
    [StructLayout(LayoutKind.Explicit)]
    private struct InputData {
        [FieldOffset(0)] public Mouse Mouse;
        [FieldOffset(0)] public Keyboard Keyboard;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct Input { public uint Type; public InputData Data; }
    [DllImport("user32.dll", SetLastError = true)]
    private static extern uint SendInput(uint count, Input[] data, int size);
    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool GetWindowRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")]
    private static extern int ShowCursor(bool show);
    [DllImport("user32.dll")]
    public static extern bool SetCursorPos(int x, int y);
    [StructLayout(LayoutKind.Sequential)]
    private struct Point { public int X, Y; }
    [DllImport("user32.dll")]
    private static extern IntPtr WindowFromPoint(Point point);
    [DllImport("user32.dll")]
    private static extern IntPtr GetAncestor(IntPtr window, uint flag);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetClassName(IntPtr window, StringBuilder name, int maximum);
    public static string ClassName(IntPtr window) {
        var value = new StringBuilder(128);
        GetClassName(window, value, value.Capacity);
        return value.ToString();
    }

    public static IntPtr RootAt(int x, int y) {
        var hit = WindowFromPoint(new Point { X = x, Y = y });
        return hit == IntPtr.Zero ? hit : GetAncestor(hit, 2);
    }

    [DllImport("user32.dll")]
    public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")]
    private static extern int GetWindowRgn(IntPtr window, IntPtr region);
    [DllImport("gdi32.dll")]
    private static extern IntPtr CreateRectRgn(int l, int t, int r, int b);
    [DllImport("gdi32.dll")]
    private static extern bool PtInRegion(IntPtr region, int x, int y);
    [DllImport("gdi32.dll")]
    private static extern bool DeleteObject(IntPtr handle);
    [DllImport("user32.dll")]
    private static extern bool GetLayeredWindowAttributes(IntPtr window, out uint key, out byte alpha, out uint flags);
    [DllImport("user32.dll")]
    private static extern IntPtr GetDC(IntPtr window);
    [DllImport("user32.dll")]
    private static extern int ReleaseDC(IntPtr window, IntPtr dc);
    [DllImport("gdi32.dll")]
    private static extern uint GetPixel(IntPtr dc, int x, int y);

    public static Rect Bounds(IntPtr window) {
        Rect rect;
        if (!GetWindowRect(window, out rect)) throw new Win32Exception();
        return rect;
    }

    private static Input Key(ushort key, ushort scan, uint flags) {
        return new Input { Type = 1, Data = new InputData {
            Keyboard = new Keyboard { Key = key, Scan = scan, Flags = flags }
        } };
    }

    private static void Send(Input[] data) {
        if (SendInput((uint)data.Length, data, Marshal.SizeOf(typeof(Input))) != data.Length)
            throw new Win32Exception(Marshal.GetLastWin32Error(), "Windows did not deliver all input.");
    }

    public static void Press(ushort key) { Send(new[] { Key(key, 0, 0), Key(key, 0, 2) }); }

    public static void ReplaceAddressAndEnter(string address) {
        var data = new List<Input> { Key(17, 0, 0), Key(65, 0, 0), Key(65, 0, 2), Key(17, 0, 2) };
        foreach (char c in address) {
            data.Add(Key(0, c, 4)); // KEYEVENTF_UNICODE
            data.Add(Key(0, c, 6)); // KEYEVENTF_UNICODE | KEYEVENTF_KEYUP
        }
        data.Add(Key(13, 0, 0));
        data.Add(Key(13, 0, 2));
        Send(data.ToArray());
    }

    public static void Click(int x, int y) {
        if (!SetCursorPos(x, y)) throw new Win32Exception();
        Send(new[] {
            new Input { Data = new InputData { Mouse = new Mouse { Flags = 2 } } },
            new Input { Data = new InputData { Mouse = new Mouse { Flags = 4 } } }
        });
    }

    public static void Drag(int fromX, int fromY, int toX, int toY, bool bypassSnap) {
        if (!SetCursorPos(fromX, fromY)) throw new Win32Exception();
        if (bypassSnap) Send(new[] { Key(17, 0, 0) });
        try {
            Send(new[] { new Input { Data = new InputData { Mouse = new Mouse { Flags = 2 } } } });
            Thread.Sleep(45);
            for (int i = 1; i <= 8; i++) {
                if (!SetCursorPos(fromX + (toX - fromX) * i / 8, fromY + (toY - fromY) * i / 8))
                    throw new Win32Exception();
                Thread.Sleep(35);
            }
        } finally {
            Send(new[] { new Input { Data = new InputData { Mouse = new Mouse { Flags = 4 } } } });
            if (bypassSnap) Send(new[] { Key(17, 0, 2) });
        }
    }

    public static void Wheel(int x, int y, int delta) {
        if (!SetCursorPos(x, y)) throw new Win32Exception();
        Send(new[] { new Input { Data = new InputData {
            Mouse = new Mouse { Flags = 0x800, Data = unchecked((uint)delta) }
        } } });
    }

    public static int RegionPoint(IntPtr window, int clientX, int clientY) {
        IntPtr region = CreateRectRgn(0, 0, 0, 0);
        if (region == IntPtr.Zero) throw new Win32Exception();
        try {
            if (GetWindowRgn(window, region) == 0) return -1; // No explicit region.
            return PtInRegion(region, clientX, clientY) ? 1 : 0;
        } finally { DeleteObject(region); }
    }

    public static int Alpha(IntPtr window) {
        uint key, flags;
        byte alpha;
        return GetLayeredWindowAttributes(window, out key, out alpha, out flags)
            && (flags & 2) != 0 ? alpha : -1;
    }

    public static bool DesktopColorNear(int x, int y, int r, int g, int b) {
        IntPtr dc = GetDC(IntPtr.Zero);
        if (dc == IntPtr.Zero) throw new Win32Exception();
        try {
            uint pixel = GetPixel(dc, x, y);
            return pixel != 0xffffffff && Math.Abs((int)(pixel & 255) - r) <= 8
                && Math.Abs((int)((pixel >> 8) & 255) - g) <= 8
                && Math.Abs((int)((pixel >> 16) & 255) - b) <= 8;
        } finally { ReleaseDC(IntPtr.Zero, dc); }
    }

    // A plain window from a different message queue records delivered mouse
    // events. No hooks, screen recording, or app-specific message injection.
    public sealed class ClickSink : IDisposable {
        private readonly ManualResetEvent shown = new ManualResetEvent(false);
        private readonly Thread thread;
        private Form form;
        private Exception failure;
        private int clicks;

        public ClickSink(int x, int y, int width, int height) {
            thread = new Thread(() => {
                try {
                    using (var panel = new Form()) {
                        form = panel;
                        panel.Text = "XiaoChuang desktop smoke click target";
                        panel.StartPosition = FormStartPosition.Manual;
                        panel.FormBorderStyle = FormBorderStyle.None;
                        panel.TopMost = true;
                        panel.BackColor = Color.Magenta;
                        panel.Bounds = new Rectangle(x, y, width, height);
                        panel.Shown += delegate { Handle = panel.Handle; shown.Set(); };
                        panel.MouseDown += delegate { Interlocked.Increment(ref clicks); };
                        Application.Run(panel);
                    }
                } catch (Exception error) { failure = error; shown.Set(); }
            });
            thread.IsBackground = true;
            thread.SetApartmentState(ApartmentState.STA);
            thread.Start();
            if (!shown.WaitOne(5000)) throw new TimeoutException("Click target did not appear.");
            if (failure != null) throw new InvalidOperationException("Click target failed.", failure);
        }

        public void TryActivate() {
            form.Invoke(new Action(() => { form.Show(); form.BringToFront(); form.Activate(); }));
        }

        public void TryShowCursor() {
            form.Invoke(new Action(() => {
                form.Cursor = Cursors.Arrow;
                Cursor.Current = Cursors.Arrow;
                // This only touches the disposable test window's UI thread.
                int count = 0;
                for (; count < 8; count++) {
                    if (ShowCursor(true) >= 0) { count++; break; }
                }
                form.FormClosed += delegate {
                    for (int i = 0; i < count; i++) ShowCursor(false);
                };
            }));
        }

        public IntPtr Handle { get; private set; }
        public int Clicks { get { return Interlocked.CompareExchange(ref clicks, 0, 0); } }

        public void Dispose() {
            var panel = form;
            if (panel != null && !panel.IsDisposed && panel.IsHandleCreated)
                panel.BeginInvoke(new Action(panel.Close));
            thread.Join(2000);
            shown.Dispose();
        }
    }
}
