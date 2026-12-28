using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Microsoft.Win32;
using PhoneCam.Desktop.Services;
using Forms = System.Windows.Forms;
using Brushes = System.Windows.Media.Brushes;
using MessageBox = System.Windows.MessageBox;

namespace PhoneCam.Desktop;

public partial class MainWindow : Window
{
    [DllImport("PhoneCamMFVirtualCam.dll", CallingConvention = CallingConvention.StdCall)]
    private static extern int PhoneCam_StartMFVirtualCam();

    [DllImport("PhoneCamMFVirtualCam.dll", CallingConvention = CallingConvention.StdCall)]
    private static extern void PhoneCam_StopMFVirtualCam();

    private readonly PhoneCamClient _client = new();
    private readonly DispatcherTimer _autoConnectTimer;
    private Forms.NotifyIcon? _trayIcon;
    private WriteableBitmap? _bitmap;
    private bool _torchOn;
    private bool _micMuted;
    private bool _isConnecting;
    private bool _isExiting;
    private int _isRenderingFrame;
    private List<AudioRouter.AudioDeviceInfo> _audioDevices = [];

    public MainWindow()
    {
        InitializeComponent();

        _client.StatusChanged += msg => Dispatcher.Invoke(() => StatusText.Text = msg);
        _client.DeviceInfoReceived += dev => Dispatcher.Invoke(() => DeviceLabel.Text = $"Phone: {dev}");
        _client.ConnectionChanged += connected => Dispatcher.Invoke(() =>
        {
            BtnConnect.Content = connected ? "Disconnect" : "Connect Now";
            PreviewPlaceholder.Visibility = connected ? Visibility.Collapsed : Visibility.Visible;
            if (!connected) DeviceLabel.Text = "Auto-connect enabled";
        });
        _client.FrameDecoded += OnFrameDecoded;

        LoadAudioDevices();
        CheckVirtualCamRegistration();
        SetupTrayIcon();

        _autoConnectTimer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(2) };
        _autoConnectTimer.Tick += async (_, _) => await TryAutoConnectAsync();
        _autoConnectTimer.Start();
    }

    private void SetupTrayIcon()
    {
        _trayIcon = new Forms.NotifyIcon
        {
            Icon = System.Drawing.SystemIcons.Application,
            Text = "PhoneCam",
            Visible = true
        };
        _trayIcon.DoubleClick += (_, _) => Dispatcher.Invoke(RestoreFromTray);

        var menu = new Forms.ContextMenuStrip();
        menu.Items.Add("Open PhoneCam", null, (_, _) => Dispatcher.Invoke(RestoreFromTray));
        menu.Items.Add("Exit", null, (_, _) => Dispatcher.Invoke(() =>
        {
            _isExiting = true;
            Close();
        }));
        _trayIcon.ContextMenuStrip = menu;
    }

    private void RestoreFromTray()
    {
        Show();
        WindowState = WindowState.Normal;
        Activate();
    }

    private async Task TryAutoConnectAsync()
    {
        if (_isConnecting || _client.IsConnected || AutoConnectCheck.IsChecked != true || TransportCombo.SelectedIndex != 0) return;
        _isConnecting = true;
        try
        {
            await _client.ConnectAsync();
        }
        finally
        {
            _isConnecting = false;
        }
    }

    private void LoadAudioDevices()
    {
        _audioDevices = AudioRouter.GetOutputDevices();
        AudioDeviceCombo.ItemsSource = _audioDevices.Select(d => d.Name).ToList();

        int cableIdx = _audioDevices.FindIndex(d => d.IsVirtualCable);
        if (cableIdx >= 0)
        {
            AudioDeviceCombo.SelectedIndex = cableIdx;
            VirtualMicStatus.Text = "Virtual Mic: VB-Cable Ready";
            VirtualMicStatus.Foreground = Brushes.LightGreen;
        }
        else
        {
            VirtualMicStatus.Text = "Virtual Mic: Install VB-Cable";
            VirtualMicStatus.Foreground = Brushes.Orange;
        }
    }

    private void CheckVirtualCamRegistration()
    {
        using var dsKey = Registry.ClassesRoot.OpenSubKey(@"CLSID\{7E4B5A91-2D3F-4E8A-9C1B-6A7D8E9F0123}");
        using var mfKey = Registry.ClassesRoot.OpenSubKey(@"CLSID\{7E4B5A92-2D3F-4E8A-9C1B-6A7D8E9F0124}");
        if (dsKey is not null && mfKey is not null)
        {
            int hr = 0;
            try { hr = PhoneCam_StartMFVirtualCam(); } catch { hr = -1; }
            VirtualCamStatus.Text = hr >= 0 ? "Virtual Camera: Ready" : $"Virtual Camera: MF Err 0x{hr:X8}";
            VirtualCamStatus.Foreground = hr >= 0 ? Brushes.LightGreen : Brushes.Orange;
            BtnRegisterVcam.Visibility = Visibility.Collapsed;
        }
        else
        {
            VirtualCamStatus.Text = "Virtual Camera: Not enabled";
            VirtualCamStatus.Foreground = Brushes.Orange;
            BtnRegisterVcam.Visibility = Visibility.Visible;
        }
    }

    private void BtnRegisterVcam_Click(object sender, RoutedEventArgs e)
    {
        string dsDll = Path.Combine(AppContext.BaseDirectory, "PhoneCamVirtualCam.dll");
        string mfDll = Path.Combine(AppContext.BaseDirectory, "PhoneCamMFVirtualCam.dll");
        if (!File.Exists(dsDll) || !File.Exists(mfDll))
        {
            MessageBox.Show(
                "Virtual camera DLLs were not found next to PhoneCam.Desktop.exe.\nRun scripts\\build-windows.ps1 first.",
                "PhoneCam",
                MessageBoxButton.OK,
                MessageBoxImage.Warning);
            return;
        }

        try
        {
            var proc = Process.Start(new ProcessStartInfo
            {
                FileName = "cmd.exe",
                Arguments = $"/c regsvr32.exe /s \"{dsDll}\" && regsvr32.exe /s \"{mfDll}\"",
                UseShellExecute = true,
                Verb = "runas",
                WindowStyle = ProcessWindowStyle.Hidden
            });
            proc?.WaitForExit();
            CheckVirtualCamRegistration();
        }
        catch (Exception ex)
        {
            MessageBox.Show($"Could not register Virtual Camera: {ex.Message}", "PhoneCam");
        }
    }

    private unsafe void OnFrameDecoded(byte[] bgr24BottomUp, int width, int height)
    {
        if (Interlocked.CompareExchange(ref _isRenderingFrame, 1, 0) != 0) return;

        Dispatcher.BeginInvoke(() =>
        {
            try
            {
                if (_bitmap is null || _bitmap.PixelWidth != width || _bitmap.PixelHeight != height)
                {
                    _bitmap = new WriteableBitmap(width, height, 96, 96, PixelFormats.Bgr24, null);
                    PreviewImage.Source = _bitmap;
                }

                _bitmap.Lock();
                try
                {
                    int stride = width * 3;
                    byte* dstBase = (byte*)_bitmap.BackBuffer;
                    fixed (byte* srcBase = bgr24BottomUp)
                    {
                        for (int y = 0; y < height; y++)
                        {
                            byte* srcRow = srcBase + (height - 1 - y) * stride;
                            byte* dstRow = dstBase + y * _bitmap.BackBufferStride;
                            Buffer.MemoryCopy(srcRow, dstRow, _bitmap.BackBufferStride, stride);
                        }
                    }
                    _bitmap.AddDirtyRect(new Int32Rect(0, 0, width, height));
                }
                finally
                {
                    _bitmap.Unlock();
                }
            }
            finally
            {
                Interlocked.Exchange(ref _isRenderingFrame, 0);
            }
        });
    }

    private async void BtnConnect_Click(object sender, RoutedEventArgs e)
    {
        if (_client.IsConnected)
        {
            AutoConnectCheck.IsChecked = false;
            _client.Disconnect();
        }
        else if (TransportCombo.SelectedIndex == 1)
        {
            await _client.ConnectAsync(WifiIpBox.Text);
        }
        else
        {
            await TryAutoConnectAsync();
        }
    }

    private void TransportCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (WifiIpBox is null || AutoConnectCheck is null) return;
        bool isWifi = TransportCombo.SelectedIndex == 1;
        WifiIpBox.IsEnabled = isWifi;
        AutoConnectCheck.IsChecked = !isWifi;
    }

    private void BtnRotate_Click(object sender, RoutedEventArgs e)
    {
        _client.RotationDegrees = (_client.RotationDegrees + 90) % 360;
        BtnRotate.Content = $"Rotate: {_client.RotationDegrees}°";
    }

    private void BtnMirror_Click(object sender, RoutedEventArgs e)
    {
        _client.MirrorHorizontal = !_client.MirrorHorizontal;
        BtnMirror.Content = _client.MirrorHorizontal ? "Mirror: ON" : "Mirror: OFF";
    }

    private async void BtnFlip_Click(object sender, RoutedEventArgs e) => await _client.SwitchCameraAsync();

    private async void BtnTorch_Click(object sender, RoutedEventArgs e)
    {
        _torchOn = !_torchOn;
        BtnTorch.Content = _torchOn ? "Flash: ON" : "Flash: OFF";
        await _client.SetTorchAsync(_torchOn);
    }

    private async void BtnMute_Click(object sender, RoutedEventArgs e)
    {
        _micMuted = !_micMuted;
        _client.Audio.SetMuted(_micMuted);
        BtnMute.Content = _micMuted ? "Unmute Mic" : "Mute Mic";
        await _client.SetMicMuteAsync(_micMuted);
    }

    private async void ResolutionCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!_client.IsConnected) return;
        if (ResolutionCombo.SelectedItem is ComboBoxItem item && item.Tag is string tag)
        {
            string[] parts = tag.Split('x');
            if (parts.Length == 3 &&
                int.TryParse(parts[0], out int w) &&
                int.TryParse(parts[1], out int h) &&
                int.TryParse(parts[2], out int fps))
            {
                await _client.SetConfigAsync(w, h, fps);
            }
        }
    }

    private void AudioDeviceCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        int idx = AudioDeviceCombo.SelectedIndex;
        if (idx >= 0 && idx < _audioDevices.Count)
        {
            _client.Audio.Start(_audioDevices[idx].DeviceIndex);
        }
    }

    private void Window_StateChanged(object sender, EventArgs e)
    {
        if (WindowState == WindowState.Minimized)
        {
            Hide();
        }
    }

    private void Window_Closing(object sender, System.ComponentModel.CancelEventArgs e)
    {
        if (!_isExiting)
        {
            e.Cancel = true;
            Hide();
            return;
        }
        _autoConnectTimer.Stop();
        try { PhoneCam_StopMFVirtualCam(); } catch { }
        if (_trayIcon is not null)
        {
            _trayIcon.Visible = false;
            _trayIcon.Dispose();
        }
        _client.Dispose();
    }
}
