using System;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Threading;
using FanControl.Plugins;

namespace FanControl.LenovoO4M
{
    /// <summary>
    /// Communicates with the Lenovo O4M (3716) ITE IT8638E Super I/O &amp; EC via PawnIO (LpcIO.bin).
    ///
    /// - Fan RPMs and temperatures are read from HWM1 (LDN 0x04, typically 0x0A25/0x0A26).
    /// - Manual fan takeover uses the native EC mailbox PMC2 (LDN 0x12, typically 0x03F0/0x03F2),
    ///   eliminating EC override fighting without modifying BIOS or EC firmware.
    /// </summary>
    internal sealed class IT8638EHardware : IDisposable
    {
        private const string IsaMutexName = @"Global\Access_ISABUS.HTP.Method";
        private const string LpcIoResourceName = "LpcIO.bin";
        private const string LhmLpcIoResource = "LibreHardwareMonitor.Resources.PawnIo.LpcIO.bin";

        private const ushort ExpectedChipId = 0x8638;
        private const byte LdnHwm = 0x04;
        private const byte LdnPmc2 = 0x12;

        // PMC2 EC RAM offsets (XDATA 0x9500..0x95FF)
        private const byte Pmc2CmdRead = 0x80;
        private const byte Pmc2CmdWrite = 0x81;
        private const byte Pmc2RegFan1Duty = 0x19; // CPU
        private const byte Pmc2RegFan2Duty = 0x1A; // Rear
        private const byte Pmc2RegFan3Duty = 0x1B; // Top + Front
        private const byte Pmc2RegManualMask = 0x30; // bit0=FAN1, bit1=FAN2, bit2=FAN3
        private const byte Pmc2ManagedBits = 0x07;
        // Safe quiet duty used during OS shutdown/reboot so EC's internal auto curve
        // (which can wind up PWM3 to ~190-225/255 while manual mode is active) cannot spike fans to full speed.
        private const byte ShutdownQuietDuty = 10;
        // Max quiet hold duty for FAN3 (Top + Front case fans) on Reset/Close/Refresh so releasing bit 2
        // does not trigger the EC's ~190-225/255 (~2,800 RPM) auto curve spike when TMPIN4 >= ~39 C.
        private const byte CaseHoldMaxDuty = 15;
        private const byte Pmc2BitCaseFan = 0x04;
        private const byte Pmc2CpuRearBits = 0x03;
        private const int SM_SHUTTINGDOWN = 0x2000;

        [DllImport("user32.dll")]
        private static extern int GetSystemMetrics(int nIndex);

        private static bool IsOsShuttingDown()
        {
            if (Environment.HasShutdownStarted) return true;
            try { return GetSystemMetrics(SM_SHUTTINGDOWN) != 0; } catch { return false; }
        }

        private readonly object _sync = new object();
        private readonly IPluginLogger _logger;
        private IntPtr _handle = IntPtr.Zero;
        private ushort _hwmIdxPort;
        private ushort _hwmDatPort;
        private ushort _pmc2DatPort;
        private ushort _pmc2CmdPort;
        private bool _ready;

        // Cached active manual targets so we can re-assert them after sleep/wake
        private readonly int?[] _manualDuty = new int?[3];
        private readonly int[] _lastLoggedHighDuty = new int[3];
        private volatile bool _closing;
        private bool _processExitHooked;

        public bool IsReady { get { return _ready; } }

        public IT8638EHardware(IPluginLogger logger)
        {
            _logger = logger;
        }

        private void OnProcessExit(object sender, EventArgs e)
        {
            try { Dispose(); } catch { }
        }

        private void Log(string msg)
        {
            if (_logger != null)
            {
                try { _logger.Log("[LenovoO4M] " + msg); } catch { }
            }
        }

        private static bool AcquireMutex(out Mutex mutex)
        {
            mutex = null;
            try
            {
                mutex = new Mutex(false, IsaMutexName);
                try
                {
                    if (mutex.WaitOne(2000)) return true;
                }
                catch (AbandonedMutexException)
                {
                    return true;
                }
            }
            catch
            {
                if (mutex != null) { mutex.Dispose(); mutex = null; }
            }
            return false;
        }

        private static void ReleaseMutexSafe(Mutex mutex)
        {
            if (mutex == null) return;
            try { mutex.ReleaseMutex(); } catch { }
            try { mutex.Dispose(); } catch { }
        }

        private void Exec(string name, ulong[] input, out ulong[] output, int outCount)
        {
            output = outCount > 0 ? new ulong[outCount] : null;
            UIntPtr ret;
            int hr = PawnIONative.pawnio_execute(
                _handle,
                name,
                input,
                new UIntPtr((uint)(input != null ? input.Length : 0)),
                output,
                new UIntPtr((uint)outCount),
                out ret);
            if (hr < 0)
            {
                throw new InvalidOperationException(
                    string.Format("pawnio_execute({0}) failed: 0x{1:X8}", name, (uint)hr));
            }
        }

        private byte SuperIoInb(byte reg)
        {
            ulong[] o;
            Exec("ioctl_superio_inb", new ulong[] { reg }, out o, 1);
            return (byte)(o[0] & 0xFF);
        }

        private ushort SuperIoInw(byte reg)
        {
            ulong[] o;
            Exec("ioctl_superio_inw", new ulong[] { reg }, out o, 1);
            return (ushort)(o[0] & 0xFFFF);
        }

        private void SuperIoOutb(byte reg, byte val)
        {
            ulong[] o;
            Exec("ioctl_superio_outb", new ulong[] { reg, val }, out o, 0);
        }

        private byte PioInb(ushort port)
        {
            ulong[] o;
            Exec("ioctl_pio_inb", new ulong[] { port }, out o, 1);
            return (byte)(o[0] & 0xFF);
        }

        private void PioOutb(ushort port, byte val)
        {
            ulong[] o;
            Exec("ioctl_pio_outb", new ulong[] { port, val }, out o, 0);
        }

        private static byte[] ReadAllBytes(Stream stream)
        {
            using (MemoryStream ms = new MemoryStream())
            {
                byte[] buffer = new byte[4096];
                int n;
                while ((n = stream.Read(buffer, 0, buffer.Length)) > 0)
                {
                    ms.Write(buffer, 0, n);
                }
                return ms.ToArray();
            }
        }

        /// <summary>
        /// Loads the signed PawnIO LpcIO.bin module from:
        /// 1. Embedded resource in this plugin DLL (if built with LpcIO.bin embedded)
        /// 2. Sidecar LpcIO.bin placed next to this plugin DLL
        /// 3. FanControl's bundled LibreHardwareMonitorLib.dll manifest resource
        /// </summary>
        private static byte[] LoadLpcIoBlob()
        {
            Assembly self = Assembly.GetExecutingAssembly();
            using (Stream s = self.GetManifestResourceStream(LpcIoResourceName))
            {
                if (s != null) return ReadAllBytes(s);
            }

            string pluginDir = Path.GetDirectoryName(self.Location);
            if (!string.IsNullOrEmpty(pluginDir))
            {
                string sidecar = Path.Combine(pluginDir, LpcIoResourceName);
                if (File.Exists(sidecar)) return File.ReadAllBytes(sidecar);

                string fcDir = Directory.GetParent(pluginDir) != null
                    ? Directory.GetParent(pluginDir).FullName
                    : null;
                if (!string.IsNullOrEmpty(fcDir))
                {
                    string lhmPath = Path.Combine(fcDir, "LibreHardwareMonitorLib.dll");
                    if (File.Exists(lhmPath))
                    {
                        Assembly lhm = Assembly.LoadFrom(lhmPath);
                        using (Stream s = lhm.GetManifestResourceStream(LhmLpcIoResource))
                        {
                            if (s != null) return ReadAllBytes(s);
                        }
                    }
                }
            }

            throw new FileNotFoundException(
                "Could not locate signed LpcIO.bin (checked embedded resource, plugin directory, and LibreHardwareMonitorLib.dll).");
        }

        public bool Initialize()
        {
            lock (_sync)
            {
                CloseInternal(false);

                Mutex mtx;
                if (!AcquireMutex(out mtx))
                {
                    Log("Failed to acquire Access_ISABUS.HTP.Method mutex.");
                    return false;
                }

                try
                {
                    int hr = PawnIONative.pawnio_open(out _handle);
                    if (hr < 0 || _handle == IntPtr.Zero)
                    {
                        Log(string.Format(
                            "pawnio_open failed: 0x{0:X8}. Ensure PawnIO is installed and FanControl runs as Administrator.",
                            (uint)hr));
                        _handle = IntPtr.Zero;
                        return false;
                    }

                    byte[] blob = LoadLpcIoBlob();
                    hr = PawnIONative.pawnio_load(_handle, blob, new UIntPtr((uint)blob.Length));
                    if (hr < 0)
                    {
                        Log(string.Format("pawnio_load(LpcIO.bin) failed: 0x{0:X8}", (uint)hr));
                        CloseInternal(false);
                        return false;
                    }

                    ulong[] dummy;
                    Exec("ioctl_select_slot", new ulong[] { 0 }, out dummy, 0); // 0x2E / 0x2F

                    bool inPnp = false;
                    try
                    {
                        // Enter ITE MB PnP mode: outb(0x2E, 0x87, 0x01, 0x55, 0x55)
                        // Using superio_inb writes to 0x2E and only reads 0x2F.
                        SuperIoInb(0x87);
                        SuperIoInb(0x01);
                        SuperIoInb(0x55);
                        SuperIoInb(0x55);
                        inPnp = true;

                        ushort chipId = (ushort)((SuperIoInb(0x20) << 8) | SuperIoInb(0x21));
                        if (chipId != ExpectedChipId)
                        {
                            Log(string.Format(
                                "Unsupported Super I/O chip ID: 0x{0:X4} (expected 0x{1:X4}).",
                                chipId, ExpectedChipId));
                            return false;
                        }

                        byte origLdn = SuperIoInb(0x07);
                        try
                        {
                            SuperIoOutb(0x07, LdnHwm);
                            byte hwmEn = SuperIoInb(0x30);
                            ushort hwmBar = SuperIoInw(0x60);

                            SuperIoOutb(0x07, LdnPmc2);
                            byte pmc2En = SuperIoInb(0x30);
                            ushort pmc2Dat = SuperIoInw(0x60);
                            ushort pmc2Cmd = SuperIoInw(0x62);

                            if ((hwmEn & 1) == 0 || hwmBar < 0x100 || hwmBar == 0xFFFF)
                            {
                                Log(string.Format(
                                    "HWM1 (LDN 0x04) disabled or invalid BAR: en=0x{0:X2}, BAR=0x{1:X4}",
                                    hwmEn, hwmBar));
                                return false;
                            }
                            if ((pmc2En & 1) == 0 || pmc2Dat < 0x100 || pmc2Cmd < 0x100 ||
                                pmc2Dat == 0xFFFF || pmc2Cmd == 0xFFFF)
                            {
                                Log(string.Format(
                                    "PMC2 (LDN 0x12) disabled or invalid BAR: en=0x{0:X2}, DAT=0x{1:X4}, CMD=0x{2:X4}",
                                    pmc2En, pmc2Dat, pmc2Cmd));
                                return false;
                            }

                            _hwmIdxPort = (ushort)((hwmBar & 0xFFF8) + 5);
                            _hwmDatPort = (ushort)((hwmBar & 0xFFF8) + 6);
                            _pmc2DatPort = pmc2Dat;
                            _pmc2CmdPort = pmc2Cmd;
                        }
                        finally
                        {
                            SuperIoOutb(0x07, origLdn);
                        }

                        // Whitelist discovered Super I/O BARs in LpcIO.bin
                        Exec("ioctl_find_bars", new ulong[0], out dummy, 0);
                    }
                    finally
                    {
                        if (inPnp)
                        {
                            try { SuperIoOutb(0x02, 0x02); } catch { }
                        }
                    }

                    byte curMask;
                    if (!TryPmc2ReadUnlocked(Pmc2RegManualMask, out curMask))
                    {
                        Log("PMC2 EC mailbox probe failed (timeout).");
                        CloseInternal(false);
                        return false;
                    }

                    _ready = true;
                    _closing = false;
                    if (!_processExitHooked)
                    {
                        AppDomain.CurrentDomain.ProcessExit += OnProcessExit;
                        _processExitHooked = true;
                    }
                    Log(string.Format(
                        "Initialized IT8638E: HWM1=0x{0:X4}/0x{1:X4}, PMC2=0x{2:X4}/0x{3:X4}, initial mask=0x{4:X2}",
                        _hwmIdxPort, _hwmDatPort, _pmc2DatPort, _pmc2CmdPort, curMask));
                    return true;
                }
                catch (Exception ex)
                {
                    Log("Initialize error: " + ex.Message);
                    CloseInternal(false);
                    return false;
                }
                finally
                {
                    ReleaseMutexSafe(mtx);
                }
            }
        }

        private bool WaitIbfClearUnlocked()
        {
            for (int i = 0; i < 4000; i++)
            {
                if ((PioInb(_pmc2CmdPort) & 0x02) == 0) return true;
            }
            return false;
        }

        private bool WaitObfSetUnlocked()
        {
            for (int i = 0; i < 4000; i++)
            {
                if ((PioInb(_pmc2CmdPort) & 0x01) != 0) return true;
            }
            return false;
        }

        private bool TryPmc2ReadUnlocked(byte offset, out byte value)
        {
            value = 0;
            if ((PioInb(_pmc2CmdPort) & 0x01) != 0)
            {
                PioInb(_pmc2DatPort);
            }
            if (!WaitIbfClearUnlocked()) return false;
            PioOutb(_pmc2CmdPort, Pmc2CmdRead);
            if (!WaitIbfClearUnlocked()) return false;
            PioOutb(_pmc2DatPort, offset);
            if (!WaitObfSetUnlocked()) return false;
            value = PioInb(_pmc2DatPort);
            return true;
        }

        private bool TryPmc2WriteUnlocked(byte offset, byte value)
        {
            if (!WaitIbfClearUnlocked()) return false;
            PioOutb(_pmc2CmdPort, Pmc2CmdWrite);
            if (!WaitIbfClearUnlocked()) return false;
            PioOutb(_pmc2DatPort, offset);
            if (!WaitIbfClearUnlocked()) return false;
            PioOutb(_pmc2DatPort, value);
            return WaitIbfClearUnlocked();
        }

        private byte HwmReadUnlocked(byte reg)
        {
            PioOutb(_hwmIdxPort, reg);
            return PioInb(_hwmDatPort);
        }

        private static float CalcRpm(byte lo, byte hi)
        {
            int cnt = lo | (hi << 8);
            if (cnt <= 0 || cnt >= 0xFFFF) return 0f;
            return (float)Math.Round(1350000.0 / (cnt * 2.0));
        }

        public void SetChannelDuty(int channelIndex, int dutyPercent)
        {
            if (channelIndex < 0 || channelIndex > 2) return;
            if (dutyPercent < 0) dutyPercent = 0;
            if (dutyPercent > 100) dutyPercent = 100;

            lock (_sync)
            {
                if (_closing) return;
                if (IsOsShuttingDown())
                {
                    _closing = true;
                    ApplyShutdownQuietUnlocked(Pmc2ManagedBits);
                    return;
                }
                _manualDuty[channelIndex] = dutyPercent;
                if (!_ready) return;

                if (dutyPercent >= 90 && _lastLoggedHighDuty[channelIndex] < 90)
                {
                    Log(string.Format("High duty requested: ch={0} duty={1}%", channelIndex, dutyPercent));
                }
                _lastLoggedHighDuty[channelIndex] = dutyPercent;

                Mutex mtx;
                if (!AcquireMutex(out mtx)) return;
                try
                {
                    byte reg = (byte)(Pmc2RegFan1Duty + channelIndex);
                    byte bit = (byte)(1 << channelIndex);

                    // Always write duty BEFORE enabling the manual bit
                    if (!TryPmc2WriteUnlocked(reg, (byte)dutyPercent)) return;

                    byte mask;
                    if (!TryPmc2ReadUnlocked(Pmc2RegManualMask, out mask)) return;
                    if ((mask & bit) == 0)
                    {
                        TryPmc2WriteUnlocked(Pmc2RegManualMask, (byte)(mask | bit));
                    }
                }
                catch (Exception ex)
                {
                    Log("SetChannelDuty error: " + ex.Message);
                }
                finally
                {
                    ReleaseMutexSafe(mtx);
                }
            }
        }

        public void ResetChannel(int channelIndex)
        {
            if (channelIndex < 0 || channelIndex > 2) return;

            lock (_sync)
            {
                if (IsOsShuttingDown())
                {
                    _closing = true;
                    ApplyShutdownQuietUnlocked(1 << channelIndex);
                    return;
                }

                int? prevDuty = _manualDuty[channelIndex];
                _manualDuty[channelIndex] = null;
                if (!_ready) return;

                Mutex mtx;
                if (!AcquireMutex(out mtx)) return;
                try
                {
                    if (channelIndex == 2)
                    {
                        // Hold FAN3 (Top + Front case fans) at a quiet manual duty instead of
                        // clearing bit 2, which triggers EC PWM3 spike (~190-225/255).
                        byte hold = CalcCaseHoldDuty(prevDuty);
                        if (TryPmc2WriteUnlocked(Pmc2RegFan3Duty, hold))
                        {
                            byte mask;
                            if (TryPmc2ReadUnlocked(Pmc2RegManualMask, out mask) && (mask & Pmc2BitCaseFan) == 0)
                            {
                                TryPmc2WriteUnlocked(Pmc2RegManualMask, (byte)(mask | Pmc2BitCaseFan));
                            }
                        }
                        return;
                    }

                    byte reg = (byte)(Pmc2RegFan1Duty + channelIndex);
                    byte bit = (byte)(1 << channelIndex);

                    byte curMask;
                    if (TryPmc2ReadUnlocked(Pmc2RegManualMask, out curMask))
                    {
                        TryPmc2WriteUnlocked(Pmc2RegManualMask, (byte)(curMask & ~bit));
                    }
                    TryPmc2WriteUnlocked(reg, 0);
                }
                catch (Exception ex)
                {
                    Log("ResetChannel error: " + ex.Message);
                }
                finally
                {
                    ReleaseMutexSafe(mtx);
                }
            }
        }

        private static byte CalcCaseHoldDuty(int? lastDuty)
        {
            if (!lastDuty.HasValue) return CaseHoldMaxDuty;
            int v = lastDuty.Value;
            if (v < ShutdownQuietDuty) return ShutdownQuietDuty;
            if (v > CaseHoldMaxDuty) return CaseHoldMaxDuty;
            return (byte)v;
        }

        private void ApplyShutdownQuietUnlocked(int channelMask)
        {
            if (!_ready || _handle == IntPtr.Zero) return;

            Mutex mtx;
            if (!AcquireMutex(out mtx))
            {
                Log("Shutdown quiet FAILED: could not acquire ISA mutex.");
                return;
            }
            try
            {
                byte mask = 0;
                TryPmc2ReadUnlocked(Pmc2RegManualMask, out mask);
                for (int ch = 0; ch < 3; ch++)
                {
                    if ((channelMask & (1 << ch)) != 0)
                    {
                        _manualDuty[ch] = ShutdownQuietDuty;
                        TryPmc2WriteUnlocked((byte)(Pmc2RegFan1Duty + ch), ShutdownQuietDuty);
                    }
                }
                byte newMask = (byte)(mask | (channelMask & Pmc2ManagedBits));
                TryPmc2WriteUnlocked(Pmc2RegManualMask, newMask);
                Log(string.Format(
                    "OS shutdown detected: held quiet manual duty ({0}%) mask=0x{1:X2}",
                    ShutdownQuietDuty, newMask));
            }
            catch (Exception ex)
            {
                Log("Shutdown quiet error: " + ex.Message);
            }
            finally
            {
                ReleaseMutexSafe(mtx);
            }
        }

        public int? GetChannelDuty(int channelIndex)
        {
            lock (_sync)
            {
                return _manualDuty[channelIndex];
            }
        }

        public void UpdateAll(float?[] rpms, float?[] temps)
        {
            lock (_sync)
            {
                if (!_ready) return;

                Mutex mtx;
                if (!AcquireMutex(out mtx)) return;
                try
                {
                    // All 6 real tachometer channels exposed via HWM1 (0x0A25/0x0A26)
                    rpms[0] = CalcRpm(HwmReadUnlocked(0x0D), HwmReadUnlocked(0x18)); // CPU
                    rpms[1] = CalcRpm(HwmReadUnlocked(0x0E), HwmReadUnlocked(0x19)); // Rear
                    rpms[2] = CalcRpm(HwmReadUnlocked(0x82), HwmReadUnlocked(0x83)); // Top 1 (TP1)
                    rpms[3] = CalcRpm(HwmReadUnlocked(0xA9), HwmReadUnlocked(0xAA)); // Top 2 (TP2)
                    rpms[4] = CalcRpm(HwmReadUnlocked(0xAD), HwmReadUnlocked(0xAE)); // Front 1 (FRN)
                    rpms[5] = CalcRpm(HwmReadUnlocked(0xB1), HwmReadUnlocked(0xB2)); // Front 2

                    // IT8638E temperatures 1..4 (0x29..0x2C; 0x2D/0x2E are floating/disconnected)
                    for (int i = 0; i < 4; i++)
                    {
                        sbyte sval = unchecked((sbyte)HwmReadUnlocked((byte)(0x29 + i)));
                        temps[i] = (sval > -10 && sval < 120) ? (float?)sval : null;
                    }

                    // Re-apply manual override if EC cleared PMC2[0x30] (e.g. after sleep/wake)
                    byte wantMask = 0;
                    for (int ch = 0; ch < 3; ch++)
                    {
                        if (_manualDuty[ch].HasValue) wantMask |= (byte)(1 << ch);
                    }
                    if (wantMask != 0)
                    {
                        byte curMask;
                        if (TryPmc2ReadUnlocked(Pmc2RegManualMask, out curMask) &&
                            (curMask & wantMask) != wantMask)
                        {
                            for (int ch = 0; ch < 3; ch++)
                            {
                                if (_manualDuty[ch].HasValue)
                                {
                                    TryPmc2WriteUnlocked(
                                        (byte)(Pmc2RegFan1Duty + ch),
                                        (byte)_manualDuty[ch].Value);
                                }
                            }
                            TryPmc2WriteUnlocked(Pmc2RegManualMask, (byte)(curMask | wantMask));
                            Log("Re-applied EC manual mask after reset (sleep/wake).");
                        }
                    }
                }
                catch (Exception ex)
                {
                    Log("UpdateAll error: " + ex.Message);
                }
                finally
                {
                    ReleaseMutexSafe(mtx);
                }
            }
        }

        private void CloseInternal(bool restoreAuto)
        {
            _closing = true;
            bool shuttingDown = IsOsShuttingDown();

            if (restoreAuto && _handle != IntPtr.Zero && _ready)
            {
                if (shuttingDown)
                {
                    // Keep EC in manual quiet mode until motherboard powers off / resets
                    ApplyShutdownQuietUnlocked(Pmc2ManagedBits);
                }
                else
                {
                    Mutex mtx;
                    if (AcquireMutex(out mtx))
                    {
                        try
                        {
                            byte beforeMask = 0xFF, afterMask = 0xFF;
                            byte b1 = 0, b2 = 0, b3 = 0;
                            bool readBeforeOk = TryPmc2ReadUnlocked(Pmc2RegManualMask, out beforeMask);
                            TryPmc2ReadUnlocked(Pmc2RegFan1Duty, out b1);
                            TryPmc2ReadUnlocked(Pmc2RegFan2Duty, out b2);
                            TryPmc2ReadUnlocked(Pmc2RegFan3Duty, out b3);

                            bool restored = false;
                            byte caseHold = CalcCaseHoldDuty(_manualDuty[2]);
                            for (int attempt = 0; attempt < 3; attempt++)
                            {
                                // Return CPU & Rear (bits 0-1) to factory EC AUTO for thermal safety;
                                // keep FAN3 (bit 2, Top+Front case fans) at a quiet manual duty so
                                // refresh / service handoff / exit does not trigger EC's PWM3 spike.
                                TryPmc2WriteUnlocked(Pmc2RegFan1Duty, 0);
                                TryPmc2WriteUnlocked(Pmc2RegFan2Duty, 0);
                                TryPmc2WriteUnlocked(Pmc2RegFan3Duty, caseHold);

                                byte curMask;
                                byte targetMask;
                                if (TryPmc2ReadUnlocked(Pmc2RegManualMask, out curMask))
                                {
                                    targetMask = (byte)((curMask & ~Pmc2CpuRearBits) | Pmc2BitCaseFan);
                                }
                                else
                                {
                                    targetMask = Pmc2BitCaseFan;
                                }
                                TryPmc2WriteUnlocked(Pmc2RegManualMask, targetMask);

                                Thread.Sleep(10);
                                if (TryPmc2ReadUnlocked(Pmc2RegManualMask, out afterMask) &&
                                    (afterMask & Pmc2CpuRearBits) == 0 &&
                                    (afterMask & Pmc2BitCaseFan) != 0)
                                {
                                    restored = true;
                                    break;
                                }
                            }

                            byte p1 = HwmReadUnlocked(0x63);
                            byte p2 = HwmReadUnlocked(0x6B);
                            byte p3 = HwmReadUnlocked(0x73);
                            Log(string.Format(
                                "Restore (CPU/Rear AUTO, Case hold {0}%) {1}: mask {2}->0x{3:X2}, duty=({4},{5},{6}), PWM=({7},{8},{9})",
                                caseHold,
                                restored ? "OK" : "FAILED",
                                readBeforeOk ? string.Format("0x{0:X2}", beforeMask) : "?",
                                afterMask, b1, b2, b3, p1, p2, p3));
                        }
                        catch (Exception ex)
                        {
                            Log("Restore AUTO error: " + ex.Message);
                        }
                        finally
                        {
                            ReleaseMutexSafe(mtx);
                        }
                    }
                    else
                    {
                        Log("Restore AUTO FAILED: could not acquire ISA mutex.");
                    }
                }
            }

            if (_processExitHooked)
            {
                try { AppDomain.CurrentDomain.ProcessExit -= OnProcessExit; } catch { }
                _processExitHooked = false;
            }

            _ready = false;
            _manualDuty[0] = null;
            _manualDuty[1] = null;
            _manualDuty[2] = null;
            _lastLoggedHighDuty[0] = 0;
            _lastLoggedHighDuty[1] = 0;
            _lastLoggedHighDuty[2] = 0;

            if (_handle != IntPtr.Zero)
            {
                try { PawnIONative.pawnio_close(_handle); } catch { }
                _handle = IntPtr.Zero;
            }
        }

        public void Dispose()
        {
            lock (_sync)
            {
                CloseInternal(true);
            }
        }
    }
}
