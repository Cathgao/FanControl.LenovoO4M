using System;
using System.Runtime.InteropServices;

namespace FanControl.LenovoO4M
{
    internal static class PawnIONative
    {
        private const string DllPath = @"C:\Program Files\PawnIO\PawnIOLib.dll";

        [DllImport(DllPath, CallingConvention = CallingConvention.StdCall)]
        public static extern int pawnio_open(out IntPtr handle);

        [DllImport(DllPath, CallingConvention = CallingConvention.StdCall)]
        public static extern int pawnio_load(IntPtr handle, byte[] blob, UIntPtr size);

        [DllImport(DllPath, CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Ansi)]
        public static extern int pawnio_execute(
            IntPtr handle,
            string name,
            ulong[] inBuf,
            UIntPtr inSize,
            ulong[] outBuf,
            UIntPtr outSize,
            out UIntPtr returnSize);

        [DllImport(DllPath, CallingConvention = CallingConvention.StdCall)]
        public static extern int pawnio_close(IntPtr handle);
    }
}
