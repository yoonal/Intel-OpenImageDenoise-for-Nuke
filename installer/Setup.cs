// Independent Windows installer. Uses the Windows .NET Framework; no Python/PowerShell process.
using System;
using System.Collections;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Web.Script.Serialization;
using System.Windows.Forms;

sealed class Payload : IDisposable {
    public readonly string Root;
    public readonly string Json;
    public readonly Dictionary<string, object> Manifest;
    public readonly Dictionary<string, object> Files;
    public Payload() {
        Root = Path.Combine(Path.GetTempPath(), "IntelOIDN-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(Root);
        try {
            using (Stream stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("IntelOIDN.payload.zip")) {
                if (stream == null) throw new IOException("Installer payload is missing.");
                using (ZipArchive archive = new ZipArchive(stream, ZipArchiveMode.Read)) {
                    foreach (ZipArchiveEntry entry in archive.Entries) {
                        string path = SafePath(Root, entry.FullName);
                        if (entry.FullName.EndsWith("/")) { Directory.CreateDirectory(path); continue; }
                        Directory.CreateDirectory(Path.GetDirectoryName(path));
                        entry.ExtractToFile(path);
                    }
                }
            }
            Json = File.ReadAllText(Path.Combine(Root, "manifest.json"), Encoding.UTF8);
            Manifest = new JavaScriptSerializer().Deserialize<Dictionary<string, object>>(Json);
            Files = (Dictionary<string, object>)Manifest["files"];
            if ((string)Manifest["system"] != "Windows" || (string)Manifest["arch"] != "x86_64") throw new IOException("Unsupported package platform.");
            Verify(Root);
        } catch { Dispose(); throw; }
    }
    public static string SafePath(string root, string name) {
        if (name.IndexOf(':') >= 0 || Path.IsPathRooted(name)) throw new IOException("Unsafe package path.");
        string prefix = Path.GetFullPath(root).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
        string path = Path.GetFullPath(Path.Combine(root, name.Replace('/', Path.DirectorySeparatorChar)));
        if (!path.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)) throw new IOException("Unsafe package path.");
        return path;
    }
    static string Hash(string path) {
        using (SHA256 sha = SHA256.Create()) using (Stream stream = File.OpenRead(path))
            return BitConverter.ToString(sha.ComputeHash(stream)).Replace("-", "").ToLowerInvariant();
    }
    public void Verify(string root) {
        foreach (KeyValuePair<string, object> item in Files) {
            string path = SafePath(root, item.Key);
            if (!File.Exists(path) || Hash(path) != (string)item.Value) throw new IOException("Package verification failed: " + item.Key);
        }
    }
    public string Version { get { return (string)Manifest["version"]; } }
    public string Versions {
        get {
            List<string> values = new List<string>();
            foreach (object item in (IEnumerable)Manifest["supported_nuke"]) values.Add((string)item);
            return string.Join(", ", values.ToArray());
        }
    }
    const string Loader = "# IntelOIDN managed loader\nimport nuke as _ion_nuke\nimport os as _ion_os\n_ion_path = _ion_os.path.join(_ion_os.path.dirname(__file__), \"IntelOIDN\", \"plugins\", \"%d.%d\" % (_ion_nuke.NUKE_VERSION_MAJOR, _ion_nuke.NUKE_VERSION_MINOR))\nif _ion_os.path.isdir(_ion_path):\n    _ion_nuke.pluginAddPath(_ion_path)\n# End IntelOIDN managed loader\n";
    static void RejectLink(string path) {
        if ((File.Exists(path) || Directory.Exists(path)) && (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            throw new IOException("Installation target is a link. Choose a regular configuration folder: " + path);
    }
    static string ReadInitFile(string path, out Encoding encoding) {
        if (!File.Exists(path)) {
            encoding = new UTF8Encoding(false);
            return "";
        }
        byte[] raw = File.ReadAllBytes(path);
        try {
            UTF8Encoding strictUtf8 = new UTF8Encoding(false, true);
            string text = strictUtf8.GetString(raw);
            encoding = new UTF8Encoding(false);
            return text;
        } catch (DecoderFallbackException) {
            encoding = Encoding.Default;
            return encoding.GetString(raw);
        }
    }
    public string Install(string directory) {
        if (!Environment.Is64BitOperatingSystem) throw new IOException("Windows x64 is required.");
        directory = Path.GetFullPath(directory);
        Directory.CreateDirectory(directory);
        string destination = Path.Combine(directory, "IntelOIDN");
        string backup = Path.Combine(directory, "IntelOIDN.previous");
        string init = Path.Combine(directory, "init.py");
        RejectLink(destination); RejectLink(backup); RejectLink(init);
        Encoding initEncoding;
        string original = ReadInitFile(init, out initEncoding);
        Regex marker = new Regex(@"^# IntelOIDN managed loader\r?\n.*?^# End IntelOIDN managed loader(?:\r?\n|$)", RegexOptions.Multiline | RegexOptions.Singleline);
        if (original.Contains("# IntelOIDN managed loader") && marker.Matches(original).Count != 1)
            throw new IOException("The existing IntelOIDN loader block is incomplete. Restore or review init.py first.");
        string updated = marker.IsMatch(original) ? marker.Replace(original, delegate(Match m) { return Loader; }) : original + "\n" + Loader;
        bool identical = false;
        if (File.Exists(Path.Combine(destination, "manifest.json")) && File.ReadAllText(Path.Combine(destination, "manifest.json"), Encoding.UTF8) == Json) {
            try { Verify(destination); identical = true; } catch (IOException) { }
        }
        if (identical && updated == original) return destination;
        if (!identical && Directory.Exists(destination) && Directory.Exists(backup))
            backup += "-" + DateTime.UtcNow.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N").Substring(0, 8);
        string stage = Path.Combine(directory, ".inteloidn-stage-" + Guid.NewGuid().ToString("N"));
        string tempInit = Path.Combine(directory, ".inteloidn-init-" + Guid.NewGuid().ToString("N"));
        bool moved = false, installed = false;
        try {
            if (!identical) {
                Directory.CreateDirectory(stage);
                foreach (KeyValuePair<string, object> item in Files) {
                    string path = SafePath(stage, item.Key);
                    Directory.CreateDirectory(Path.GetDirectoryName(path));
                    File.Copy(SafePath(Root, item.Key), path);
                }
                File.WriteAllText(Path.Combine(stage, "manifest.json"), Json, new UTF8Encoding(false));
                Verify(stage);
            }
            if (updated != original) {
                if (File.Exists(init)) {
                    string initBackup = init + ".before-inteloidn";
                    if (File.Exists(initBackup)) initBackup += "-" + Guid.NewGuid().ToString("N");
                    File.Copy(init, initBackup);
                }
                File.WriteAllText(tempInit, updated, initEncoding);
            }
            if (!identical) {
                if (Directory.Exists(destination)) { Directory.Move(destination, backup); moved = true; }
                Directory.Move(stage, destination); installed = true;
            }
            if (updated != original) {
                if (File.Exists(init)) File.Replace(tempInit, init, null);
                else File.Move(tempInit, init);
            }
            return destination;
        } catch {
            if (installed && Directory.Exists(destination)) Directory.Delete(destination, true);
            if (moved && Directory.Exists(backup)) Directory.Move(backup, destination);
            throw;
        } finally {
            if (Directory.Exists(stage)) Directory.Delete(stage, true);
            if (File.Exists(tempInit)) File.Delete(tempInit);
        }
    }
    public void Dispose() { try { if (Directory.Exists(Root)) Directory.Delete(Root, true); } catch { } }
}

static class Setup {
    [STAThread]
    static int Main(string[] args) {
        try {
            using (Payload payload = new Payload()) {
                if (args.Length == 2 && args[0] == "--install-to") { payload.Install(args[1]); return 0; }
                Application.EnableVisualStyles();
                Application.SetCompatibleTextRenderingDefault(false);
                using (Form form = new Form()) {
                    form.Text = "Intel OIDN for Nuke - Setup " + payload.Version;
                    form.ClientSize = new Size(600, 336);
                    form.FormBorderStyle = FormBorderStyle.FixedDialog;
                    form.MaximizeBox = false;
                    form.StartPosition = FormStartPosition.CenterScreen;
                    form.BackColor = Color.FromArgb(248, 250, 252);
                    form.Font = new Font("Segoe UI", 9.5f, FontStyle.Regular);
                    try { form.Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch { }

                    Panel header = new Panel { Left = 0, Top = 0, Width = 600, Height = 86, BackColor = Color.White };
                    Panel headerLine = new Panel { Left = 0, Top = 86, Width = 600, Height = 1, BackColor = Color.FromArgb(224, 229, 236) };
                    PictureBox logo = new PictureBox { Left = 22, Top = 16, Width = 54, Height = 54, SizeMode = PictureBoxSizeMode.Zoom, BackColor = Color.White };
                    using (Stream logoStream = Assembly.GetExecutingAssembly().GetManifestResourceStream("IntelOIDN.logo.png")) {
                        if (logoStream != null) logo.Image = Image.FromStream(logoStream);
                    }
                    Label title = new Label { Left = 90, Top = 18, Width = 486, Height = 28, Font = new Font("Segoe UI", 13.5f, FontStyle.Bold), ForeColor = Color.FromArgb(20, 28, 40), Text = "Intel Open Image Denoise for Nuke" };
                    Label detail = new Label { Left = 92, Top = 48, Width = 484, Height = 22, Font = new Font("Segoe UI", 9f), ForeColor = Color.FromArgb(90, 102, 118), Text = "Windows x64  |  OIDN 2.5.1  |  Nuke " + payload.Versions };
                    header.Controls.AddRange(new Control[] { logo, title, detail });

                    Label label = new Label { Left = 24, Top = 104, Width = 552, Height = 20, Font = new Font("Segoe UI", 9.5f, FontStyle.Bold), ForeColor = Color.FromArgb(35, 45, 60), Text = "Nuke user configuration folder" };
                    TextBox folder = new TextBox { Left = 24, Top = 130, Width = 446, Height = 26, Font = new Font("Segoe UI", 9.5f), Text = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".nuke") };
                    Button browse = new Button { Left = 480, Top = 128, Width = 96, Height = 28, FlatStyle = FlatStyle.System, Text = "Browse..." };
                    Label note = new Label { Left = 24, Top = 164, Width = 552, Height = 20, Font = new Font("Segoe UI", 8.5f), ForeColor = Color.FromArgb(100, 112, 128), Text = "Close Nuke before installing. Existing init.py and previous versions are backed up automatically." };

                    ProgressBar progress = new ProgressBar { Left = 24, Top = 196, Width = 552, Height = 16, Minimum = 0, Maximum = 100, Value = 0, Style = ProgressBarStyle.Continuous, Visible = false };
                    Label status = new Label { Left = 24, Top = 220, Width = 552, Height = 40, Font = new Font("Segoe UI", 9f), ForeColor = Color.FromArgb(95, 105, 120), Text = "Ready to install." };

                    Panel footerLine = new Panel { Left = 0, Top = 278, Width = 600, Height = 1, BackColor = Color.FromArgb(224, 229, 236) };
                    Panel footer = new Panel { Left = 0, Top = 279, Width = 600, Height = 57, BackColor = Color.FromArgb(241, 244, 248) };
                    Button install = new Button { Left = 368, Top = 13, Width = 100, Height = 31, FlatStyle = FlatStyle.Flat, BackColor = Color.FromArgb(0, 102, 204), ForeColor = Color.White, Font = new Font("Segoe UI", 9.5f, FontStyle.Bold), Text = "Install" };
                    install.FlatAppearance.BorderSize = 0;
                    Button close = new Button { Left = 478, Top = 13, Width = 98, Height = 31, FlatStyle = FlatStyle.Flat, BackColor = Color.White, ForeColor = Color.FromArgb(40, 50, 65), Text = "Close" };
                    close.FlatAppearance.BorderColor = Color.FromArgb(200, 208, 218);
                    footer.Controls.AddRange(new Control[] { install, close });
                    form.AcceptButton = install;

                    bool busy = false;
                    browse.Click += delegate { using (FolderBrowserDialog dialog = new FolderBrowserDialog()) { dialog.SelectedPath = folder.Text; if (dialog.ShowDialog(form) == DialogResult.OK) folder.Text = dialog.SelectedPath; } };
                    close.Click += delegate { form.Close(); };
                    form.FormClosing += delegate(object sender, FormClosingEventArgs e) { if (busy) e.Cancel = true; };
                    install.Click += delegate {
                        string target = folder.Text;
                        if (string.IsNullOrWhiteSpace(target)) { MessageBox.Show(form, "Choose a configuration folder."); return; }
                        busy = true; install.Enabled = browse.Enabled = close.Enabled = folder.Enabled = false;
                        progress.Visible = true;
                        progress.Style = ProgressBarStyle.Marquee;
                        progress.MarqueeAnimationSpeed = 28;
                        status.ForeColor = Color.FromArgb(45, 55, 70);
                        status.Font = new Font("Segoe UI", 9f, FontStyle.Regular);
                        status.Text = "Installing plugin files and updating init.py...";
                        ThreadPool.QueueUserWorkItem(delegate {
                            string message; bool success;
                            try { payload.Install(target); message = "Installation complete! Restart Nuke, then use ZL_Tools > CG > Intel OIDN Denoise."; success = true; }
                            catch (Exception e) { message = e.Message; success = false; }
                            form.BeginInvoke(new Action(delegate {
                                busy = false;
                                install.Enabled = browse.Enabled = close.Enabled = folder.Enabled = true;
                                progress.Style = ProgressBarStyle.Continuous;
                                if (success) {
                                    progress.Value = 100;
                                    status.ForeColor = Color.FromArgb(16, 124, 16);
                                    status.Font = new Font("Segoe UI", 9.5f, FontStyle.Bold);
                                    status.Text = message;
                                    install.Text = "Reinstall";
                                    close.Text = "Finish";
                                    form.AcceptButton = close;
                                    MessageBox.Show(form, "Installation complete!\n\nInstalled Nuke versions: " + payload.Versions + "\nTarget folder: " + target + "\n\nRestart Nuke, then use ZL_Tools > CG > Intel OIDN Denoise.", "Intel OIDN for Nuke - Installed", MessageBoxButtons.OK, MessageBoxIcon.Information);
                                } else {
                                    progress.Visible = false;
                                    progress.Value = 0;
                                    status.ForeColor = Color.FromArgb(180, 32, 32);
                                    status.Font = new Font("Segoe UI", 9f, FontStyle.Regular);
                                    status.Text = "Installation failed: " + message;
                                    MessageBox.Show(form, message, "Installation failed", MessageBoxButtons.OK, MessageBoxIcon.Error);
                                }
                            }));
                        });
                    };
                    form.Controls.AddRange(new Control[] { header, headerLine, label, folder, browse, note, progress, status, footerLine, footer });
                    Application.Run(form);
                }
            }
            return 0;
        } catch (Exception e) {
            try { File.WriteAllText(Path.Combine(Path.GetTempPath(), "IntelOIDN-install-error.txt"), e.ToString()); } catch { }
            if (args.Length == 0) MessageBox.Show(e.Message, "Intel OIDN installer", MessageBoxButtons.OK, MessageBoxIcon.Error);
            return 1;
        }
    }
}
