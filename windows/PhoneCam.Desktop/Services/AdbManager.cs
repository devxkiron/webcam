using System.Diagnostics;
using System.IO;

namespace PhoneCam.Desktop.Services;

public sealed class AdbManager
{
    public string? FindAdbPath()
    {
        string localSdk = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "Android", "Sdk", "platform-tools", "adb.exe");
        if (File.Exists(localSdk)) return localSdk;

        string bundled = Path.Combine(AppContext.BaseDirectory, "adb", "adb.exe");
        if (File.Exists(bundled)) return bundled;

        return "adb";
    }

    public async Task<(bool Ok, string DeviceId, int LocalPort, string Message)> SetupUsbForwardAsync(int remotePort = PacketProtocol.Port)
    {
        string? adb = FindAdbPath();
        if (adb is null) return (false, "", 0, "adb.exe not found");

        var (code, stdout, stderr) = await RunAdbAsync(adb, "devices");
        if (code != 0)
        {
            return (false, "", 0, string.IsNullOrWhiteSpace(stderr) ? "Failed to run adb.exe. Install Android Platform Tools." : stderr.Trim());
        }

        string? deviceId = null;
        foreach (string rawLine in stdout.Split('\n', StringSplitOptions.RemoveEmptyEntries))
        {
            string line = rawLine.Trim();
            if (line.StartsWith("List of devices")) continue;
            string[] parts = line.Split('\t', StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length >= 2)
            {
                if (parts[1] == "unauthorized")
                {
                    return (false, parts[0], 0, "Phone connected, but USB Debugging is unauthorized. Accept the prompt on your phone.");
                }
                if (parts[1] == "device")
                {
                    deviceId = parts[0];
                    break;
                }
            }
        }

        if (deviceId is null)
        {
            return (false, "", 0, "No Android device detected over USB. Enable USB Debugging and connect cable.");
        }

        await RunAdbAsync(adb, $"-s {deviceId} forward --remove tcp:{remotePort}");
        var (fwdCode, fwdOut, fwdErr) = await RunAdbAsync(adb, $"-s {deviceId} forward tcp:{remotePort} tcp:{remotePort}");
        if (fwdCode == 0)
        {
            return (true, deviceId, remotePort, $"USB tunnel ready ({deviceId})");
        }

        // Fallback: ask ADB to pick any free local port dynamically
        var (dynCode, dynOut, dynErr) = await RunAdbAsync(adb, $"-s {deviceId} forward tcp:0 tcp:{remotePort}");
        if (dynCode == 0 && int.TryParse(dynOut.Trim(), out int dynamicPort) && dynamicPort > 0)
        {
            return (true, deviceId, dynamicPort, $"USB tunnel ready ({deviceId} :{dynamicPort})");
        }

        return (false, deviceId, 0, $"adb forward failed: {(string.IsNullOrWhiteSpace(dynErr) ? fwdErr : dynErr).Trim()}");
    }

    private static async Task<(int ExitCode, string StdOut, string StdErr)> RunAdbAsync(string adbPath, string args)
    {
        try
        {
            using var proc = new Process
            {
                StartInfo = new ProcessStartInfo
                {
                    FileName = adbPath,
                    Arguments = args,
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    CreateNoWindow = true
                }
            };
            proc.Start();
            string stdout = await proc.StandardOutput.ReadToEndAsync();
            string stderr = await proc.StandardError.ReadToEndAsync();
            await proc.WaitForExitAsync();
            return (proc.ExitCode, stdout, stderr);
        }
        catch (Exception ex)
        {
            return (-1, "", ex.Message);
        }
    }
}
