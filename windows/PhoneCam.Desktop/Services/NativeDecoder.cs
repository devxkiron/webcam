using System.Runtime.InteropServices;

namespace PhoneCam.Desktop.Services;

public sealed class NativeDecoder : IDisposable
{
    private const string DllName = "PhoneCamDecoder.dll";

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    private static extern IntPtr PhoneCam_CreateDecoder();

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    private static extern void PhoneCam_DestroyDecoder(IntPtr handle);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    private static extern int PhoneCam_DecodeFrame(
        IntPtr handle,
        byte[] h264Data,
        int h264Size,
        byte[] outBgr24,
        int outCapacity,
        out int outWidth,
        out int outHeight);

    private IntPtr _handle;

    public NativeDecoder()
    {
        _handle = PhoneCam_CreateDecoder();
        if (_handle == IntPtr.Zero)
        {
            throw new InvalidOperationException("Failed to initialize Media Foundation H.264 decoder.");
        }
    }

    public bool DecodeFrame(byte[] h264Data, byte[] outBgr24, out int width, out int height)
    {
        width = 0;
        height = 0;
        if (_handle == IntPtr.Zero) return false;
        int res = PhoneCam_DecodeFrame(_handle, h264Data, h264Data.Length, outBgr24, outBgr24.Length, out width, out height);
        return res == 1;
    }

    public void Dispose()
    {
        if (_handle != IntPtr.Zero)
        {
            PhoneCam_DestroyDecoder(_handle);
            _handle = IntPtr.Zero;
        }
    }
}
