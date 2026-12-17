using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Net.NetworkInformation;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace KDEClipboardLiveSync
{
    static class Program
    {
        private const string MutexName = @"Local\KDEClipboardLiveSync_BishMikh";

        [STAThread]
        static void Main(string[] args)
        {
            bool createdNew;
            using (var mutex = new Mutex(true, MutexName, out createdNew))
            {
                if (!createdNew)
                {
                    return;
                }
                Application.EnableVisualStyles();
                Application.SetCompatibleTextRenderingDefault(false);
                Application.Run(new ClipboardWatcherForm());
            }
        }
    }

    sealed class ClipboardWatcherForm : Form
    {
        private const int WM_CLIPBOARDUPDATE = 0x031D;
        private const long MaxImageBytes = 25L * 1024L * 1024L;

        private readonly string _baseDir;
        private readonly string _cliPath;
        private readonly string _dbusAddrPath;
        private readonly string _xdgDataDir;
        private readonly string _tmpDir;
        private readonly string _logPath;

        private readonly System.Windows.Forms.Timer _debounceTimer;
        private readonly object _logLock = new object();
        private string _lastHash = null;
        private int _isSyncing = 0;

        [DllImport("user32.dll", SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        private static extern bool AddClipboardFormatListener(IntPtr hwnd);

        [DllImport("user32.dll", SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        private static extern bool RemoveClipboardFormatListener(IntPtr hwnd);

        public ClipboardWatcherForm()
        {
            _baseDir = AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\');
            _cliPath = Path.Combine(_baseDir, "kdeconnect-cli.exe");
            _dbusAddrPath = Path.Combine(_baseDir, "dbus.addr");
            _xdgDataDir = Path.Combine(_baseDir, "bin", "data");
            _tmpDir = Path.Combine(_baseDir, "_tmp_send");
            _logPath = Path.Combine(_baseDir, "live_sync.log");

            try { Directory.CreateDirectory(_tmpDir); } catch { }

            ShowInTaskbar = false;
            WindowState = FormWindowState.Minimized;
            FormBorderStyle = FormBorderStyle.None;
            Opacity = 0;
            Width = 1;
            Height = 1;

            _debounceTimer = new System.Windows.Forms.Timer { Interval = 120 };
            _debounceTimer.Tick += (s, e) =>
            {
                _debounceTimer.Stop();
                ProcessClipboardOnSta();
            };

            Load += (s, e) =>
            {
                Visible = false;
                // Record initial clipboard hash so we don't blast stale clipboard on startup
                CaptureInitialHash();
                AddClipboardFormatListener(Handle);
                Log("Started KDEClipboardLiveSync (event-driven, Apollo-aware)");
            };

            FormClosing += (s, e) =>
            {
                try { RemoveClipboardFormatListener(Handle); } catch { }
                Log("Stopped KDEClipboardLiveSync");
            };
        }

        protected override CreateParams CreateParams
        {
            get
            {
                var cp = base.CreateParams;
                cp.ExStyle |= 0x80; // WS_EX_TOOLWINDOW
                return cp;
            }
        }

        protected override void WndProc(ref Message m)
        {
            if (m.Msg == WM_CLIPBOARDUPDATE)
            {
                _debounceTimer.Stop();
                _debounceTimer.Start();
            }
            base.WndProc(ref m);
        }

        private void CaptureInitialHash()
        {
            try
            {
                if (Clipboard.ContainsText(TextDataFormat.UnicodeText))
                {
                    string t = Clipboard.GetText(TextDataFormat.UnicodeText);
                    if (!string.IsNullOrEmpty(t))
                        _lastHash = "T:" + Sha256Hex(Encoding.UTF8.GetBytes(t));
                }
                else if (Clipboard.ContainsImage())
                {
                    using (Image img = Clipboard.GetImage())
                    {
                        if (img != null)
                        {
                            byte[] png = ImageToPngBytes(img);
                            if (png != null)
                                _lastHash = "I:" + Sha256Hex(png);
                        }
                    }
                }
            }
            catch { }
        }

        private static bool IsApolloSessionActive()
        {
            try
            {
                var props = IPGlobalProperties.GetIPGlobalProperties();
                foreach (var ep in props.GetActiveUdpListeners())
                {
                    if (ep.Port == 47998 || ep.Port == 47999 || ep.Port == 48000)
                        return true;
                }
                foreach (var tc in props.GetActiveTcpConnections())
                {
                    if (tc.State == TcpState.Established && tc.LocalEndPoint.Port == 48015)
                        return true;
                }
            }
            catch { }
            return false;
        }

        private static bool HasSensitiveFormat()
        {
            try
            {
                var data = Clipboard.GetDataObject();
                if (data == null) return false;
                if (data.GetDataPresent("ExcludeClipboardContentFromMonitorProcessing")) return true;
                if (data.GetDataPresent("Clipboard Viewer Ignore")) return true;
            }
            catch { }
            return false;
        }

        private void ProcessClipboardOnSta()
        {
            if (IsApolloSessionActive())
            {
                Log("Skipped: Apollo/Super-Artemis session is active");
                return;
            }

            if (HasSensitiveFormat())
            {
                Log("Skipped: sensitive/concealed clipboard format");
                return;
            }

            string textToSend = null;
            byte[] imagePngToSend = null;
            string hash = null;

            try
            {
                if (Clipboard.ContainsText(TextDataFormat.UnicodeText))
                {
                    string t = Clipboard.GetText(TextDataFormat.UnicodeText);
                    if (!string.IsNullOrEmpty(t))
                    {
                        hash = "T:" + Sha256Hex(Encoding.UTF8.GetBytes(t));
                        textToSend = t;
                    }
                }
                else if (Clipboard.ContainsImage())
                {
                    using (Image img = Clipboard.GetImage())
                    {
                        if (img != null)
                        {
                            byte[] png = ImageToPngBytes(img);
                            if (png != null && png.Length > 0 && png.Length <= MaxImageBytes)
                            {
                                hash = "I:" + Sha256Hex(png);
                                imagePngToSend = png;
                            }
                            else if (png != null && png.Length > MaxImageBytes)
                            {
                                Log("Skipped image: exceeds 25MB (" + png.Length + " bytes)");
                                return;
                            }
                        }
                    }
                }
            }
            catch (Exception ex)
            {
                Log("Clipboard read retryable error: " + ex.Message);
                return;
            }

            if (hash == null || hash == _lastHash)
                return;

            _lastHash = hash;

            if (Interlocked.Exchange(ref _isSyncing, 1) == 1)
            {
                // Run queued dispatch on thread pool anyway so latest copy is never dropped
            }

            ThreadPool.QueueUserWorkItem(_ =>
            {
                try
                {
                    // Re-check Apollo right before network send
                    if (IsApolloSessionActive())
                    {
                        Log("Skipped before send: Apollo session active");
                        return;
                    }

                    string dbusAddr = ReadDbusAddress();
                    if (string.IsNullOrEmpty(dbusAddr))
                    {
                        Log("Skipped: dbus.addr not found or empty");
                        return;
                    }

                    var devices = GetAvailableDevices(dbusAddr);
                    if (devices.Count == 0)
                    {
                        Log("No paired & reachable KDE Connect devices online");
                        return;
                    }

                    if (textToSend != null)
                    {
                        Parallel.ForEach(devices, devId =>
                        {
                            string stdout, stderr; int rc = RunCli(dbusAddr, "-d " + devId + " --send-clipboard", 8000, out stdout, out stderr);
                            Log("Text -> " + devId + " (" + textToSend.Length + " chars) rc=" + rc);
                        });
                    }
                    else if (imagePngToSend != null)
                    {
                        string fname = "__kdeclip_img_" + DateTimeOffset.UtcNow.ToUnixTimeMilliseconds() + ".png";
                        string tmpPath = Path.Combine(_tmpDir, fname);
                        File.WriteAllBytes(tmpPath, imagePngToSend);

                        Parallel.ForEach(devices, devId =>
                        {
                            string stdout, stderr; int rc = RunCli(dbusAddr, "-d " + devId + " --share \"" + tmpPath + "\"", 15000, out stdout, out stderr);
                            Log("Image -> " + devId + " (" + imagePngToSend.Length + " bytes) rc=" + rc);
                        });

                        // Clean up temp file after transfer settles
                        ThreadPool.QueueUserWorkItem(__ =>
                        {
                            Thread.Sleep(20000);
                            try { if (File.Exists(tmpPath)) File.Delete(tmpPath); } catch { }
                        });
                    }
                }
                catch (Exception ex)
                {
                    Log("Sync error: " + ex.Message);
                }
                finally
                {
                    Interlocked.Exchange(ref _isSyncing, 0);
                }
            });
        }

        private string ReadDbusAddress()
        {
            try
            {
                if (!File.Exists(_dbusAddrPath)) return null;
                using (var fs = new FileStream(_dbusAddrPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) using (var sr = new StreamReader(fs, Encoding.UTF8)) return sr.ReadToEnd().Trim();
            }
            catch { return null; }
        }

        private List<string> GetAvailableDevices(string dbusAddr)
        {
            var result = new List<string>();
            string stdout, stderr; int rc = RunCli(dbusAddr, "--list-available --id-only", 5000, out stdout, out stderr);
            if (rc != 0 || string.IsNullOrWhiteSpace(stdout)) return result;

            foreach (string raw in stdout.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries))
            {
                string id = raw.Trim();
                if (id.Length >= 8 && !id.Contains(" "))
                    result.Add(id);
            }
            return result;
        }

        private int RunCli(string dbusAddr, string arguments, int timeoutMs, out string stdout, out string stderr)
        {
            stdout = "";
            stderr = "";
            var psi = new ProcessStartInfo
            {
                FileName = _cliPath,
                Arguments = arguments,
                WorkingDirectory = _baseDir,
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true
            };
            psi.EnvironmentVariables["DBUS_SESSION_BUS_ADDRESS"] = dbusAddr;
            psi.EnvironmentVariables["XDG_DATA_DIRS"] = _xdgDataDir;

            using (var proc = Process.Start(psi))
            {
                if (proc == null) return -1;
                stdout = proc.StandardOutput.ReadToEnd();
                stderr = proc.StandardError.ReadToEnd();
                if (!proc.WaitForExit(timeoutMs))
                {
                    try { proc.Kill(); } catch { }
                    return -2;
                }
                return proc.ExitCode;
            }
        }

        private static byte[] ImageToPngBytes(Image img)
        {
            using (var ms = new MemoryStream())
            {
                img.Save(ms, ImageFormat.Png);
                return ms.ToArray();
            }
        }

        private static string Sha256Hex(byte[] data)
        {
            using (var sha = SHA256.Create())
            {
                byte[] hash = sha.ComputeHash(data);
                var sb = new StringBuilder(hash.Length * 2);
                foreach (byte b in hash) sb.Append(b.ToString("x2"));
                return sb.ToString();
            }
        }

        private void Log(string msg)
        {
            lock (_logLock)
            {
                try
                {
                    if (File.Exists(_logPath) && new FileInfo(_logPath).Length > 200 * 1024)
                    {
                        File.WriteAllText(_logPath, "");
                    }
                    File.AppendAllText(_logPath, DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss.fff") + " | " + msg + Environment.NewLine);
                }
                catch { }
            }
        }
    }
}
