using System;
using System.Collections.Generic;
using System.ComponentModel.Design;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using CStyle.VisualStudio.Core;
using Microsoft.VisualStudio;
using Microsoft.VisualStudio.ComponentModelHost;
using Microsoft.VisualStudio.Shell;
using Microsoft.VisualStudio.Shell.Interop;
using Microsoft.VisualStudio.Text;
using Microsoft.VisualStudio.Text.Editor;
using Task = System.Threading.Tasks.Task;

namespace CStyle.VisualStudio
{
    [PackageRegistration(UseManagedResourcesOnly = true, AllowsBackgroundLoading = true)]
    [InstalledProductRegistration("CStyle Formatter", "Formats C and C++ documents using CStyle.", "0.6.0")]
    [ProvideMenuResource("Menus.ctmenu", 1)]
    [ProvideOptionPage(typeof(CStyleOptionsPage), "CStyle", "General", 0, 0, true)]
    [ProvideAutoLoad(VSConstants.UICONTEXT.CodeWindow_string, PackageAutoLoadFlags.BackgroundLoad)]
    [Guid(PackageGuidString)]
    public sealed class CStylePackage : AsyncPackage, IVsRunningDocTableEvents3
    {
        public const string PackageGuidString = "2F88E469-88F2-4D4B-A13B-4FD6B5B0A101";
        public static readonly Guid CommandSetGuid = new Guid("2F88E469-88F2-4D4B-A13B-4FD6B5B0A201");

        public const int FormatDocumentCommandId = 0x0100;
        public const int FormatSelectionCommandId = 0x0101;
        public const int SelectStyleCommandId = 0x0102;
        public const int GenerateConfigCommandId = 0x0103;
        public const int ShowEffectiveConfigCommandId = 0x0104;
        public const int ShowOutputLogCommandId = 0x0105;

        private static readonly Guid OutputPaneGuid = new Guid("2F88E469-88F2-4D4B-A13B-4FD6B5B0A301");
        private readonly FormatCoordinator _coordinator = new FormatCoordinator();
        private IVsRunningDocumentTable? _rdt;
        private uint _rdtCookie;
        private IVsOutputWindowPane? _outputPane;

        protected override async Task InitializeAsync(CancellationToken cancellationToken, IProgress<ServiceProgressData> progress)
        {
            await JoinableTaskFactory.SwitchToMainThreadAsync(cancellationToken);

            if (await GetServiceAsync(typeof(IMenuCommandService)) is OleMenuCommandService commandService)
            {
                AddMenuCommand(commandService, FormatDocumentCommandId, (_, _) =>
                    JoinableTaskFactory.RunAsync(() => FormatActiveDocumentAsync(selectionOnly: false)),
                    BeforeQueryDocumentCommand);
                AddMenuCommand(commandService, FormatSelectionCommandId, (_, _) =>
                    JoinableTaskFactory.RunAsync(() => FormatActiveDocumentAsync(selectionOnly: true)),
                    BeforeQuerySelectionCommand);
                AddMenuCommand(commandService, SelectStyleCommandId, (_, _) =>
                    JoinableTaskFactory.RunAsync(CyclePresetAsync));
                AddMenuCommand(commandService, GenerateConfigCommandId, (_, _) =>
                    JoinableTaskFactory.RunAsync(GenerateConfigInNewBufferAsync));
                AddMenuCommand(commandService, ShowEffectiveConfigCommandId, (_, _) =>
                    JoinableTaskFactory.RunAsync(ShowEffectiveConfigAsync));
                AddMenuCommand(commandService, ShowOutputLogCommandId, (_, _) =>
                    ActivateOutputPane());
            }

            if (await GetServiceAsync(typeof(SVsRunningDocumentTable)) is IVsRunningDocumentTable rdt)
            {
                _rdt = rdt;
                rdt.AdviseRunningDocTableEvents(this, out _rdtCookie);
            }
        }

        protected override void Dispose(bool disposing)
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            if (disposing && _rdt != null && _rdtCookie != 0)
            {
                _rdt.UnadviseRunningDocTableEvents(_rdtCookie);
                _rdtCookie = 0;
            }

            base.Dispose(disposing);
        }

        private static void AddMenuCommand(
            OleMenuCommandService service,
            int commandId,
            EventHandler invokeHandler,
            EventHandler? beforeQuery = null)
        {
            var id = new CommandID(CommandSetGuid, commandId);
            var cmd = new OleMenuCommand(invokeHandler, id);
            if (beforeQuery != null)
            {
                cmd.BeforeQueryStatus += beforeQuery;
            }

            service.AddCommand(cmd);
        }

        private void BeforeQueryDocumentCommand(object sender, EventArgs e)
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            if (sender is not OleMenuCommand cmd)
            {
                return;
            }

            IWpfTextView? view = EditorSession.GetActiveWpfTextView(this);
            string? path = view is null ? null : EditorSession.TryGetDocumentPath(this, view.TextBuffer);
            string? language = view is null ? null : TextRangeTranslator.LanguageForContentType(view.TextBuffer.ContentType?.TypeName, path);
            cmd.Visible = language != null;
            cmd.Enabled = language != null && !EditorSession.IsBufferReadOnly(view!.TextBuffer);
        }

        private void BeforeQuerySelectionCommand(object sender, EventArgs e)
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            if (sender is not OleMenuCommand cmd)
            {
                return;
            }

            IWpfTextView? view = EditorSession.GetActiveWpfTextView(this);
            string? path = view is null ? null : EditorSession.TryGetDocumentPath(this, view.TextBuffer);
            string? language = view is null ? null : TextRangeTranslator.LanguageForContentType(view.TextBuffer.ContentType?.TypeName, path);
            cmd.Visible = language != null;
            cmd.Enabled = language != null
                && !EditorSession.IsBufferReadOnly(view!.TextBuffer)
                && !view.Selection.IsEmpty;
        }

        private CStyleOptionsPage GetOptions()
        {
            return (CStyleOptionsPage)GetDialogPage(typeof(CStyleOptionsPage));
        }

        private async Task FormatActiveDocumentAsync(bool selectionOnly)
        {
            await JoinableTaskFactory.SwitchToMainThreadAsync();
            IWpfTextView? view = EditorSession.GetActiveWpfTextView(this);
            if (view is null)
            {
                LogLine("No active text editor view.");
                return;
            }

            if (!EditorSession.TryCapture(this, view, selectionOnly, out CapturedEditorDocument? captured, out string? error)
                || captured is null)
            {
                LogAndAlert(error ?? "Unable to capture document.");
                return;
            }

            await FormatCapturedAsync(captured, CStyleOptionsSnapshot.FromPage(GetOptions()));
        }

        private async Task<bool> FormatCapturedAsync(CapturedEditorDocument captured, CStyleOptionsSnapshot options)
        {
            await JoinableTaskFactory.SwitchToMainThreadAsync();
            string? docDir = !string.IsNullOrEmpty(captured.FilePath) ? Path.GetDirectoryName(captured.FilePath) : null;
            ExecutableResolution resolved = ExecutableResolver.Resolve(options.ExecutablePath, docDir);
            if (!resolved.Success || string.IsNullOrEmpty(resolved.ExecutablePath))
            {
                LogAndAlert(resolved.ErrorMessage ?? "CStyle executable could not be resolved.");
                return false;
            }

            string executable = resolved.ExecutablePath!;
            CancellationToken cancelToken = _coordinator.BeginRequest(captured.DocumentKey);

            try
            {
                ProcessRunResult versionResult = await CStyleProcessRunner.RunAsync(
                    executable,
                    new[] { "--version" },
                    docDir,
                    null,
                    Math.Max(1000, options.TimeoutMs),
                    cancelToken).ConfigureAwait(false);

                string versionLine = versionResult.Stdout.Trim();
                if (versionResult.LaunchError != null)
                {
                    await JoinableTaskFactory.SwitchToMainThreadAsync();
                    LogAndAlert($"{captured.FilePath ?? "<unsaved>"}: {versionResult.LaunchError}");
                    return false;
                }

                if (versionResult.ExitCode != 0 || !ExecutableResolver.IsVersionCompatible(versionLine, out Version? parsedVersion))
                {
                    await JoinableTaskFactory.SwitchToMainThreadAsync();
                    LogAndAlert(
                        $"{captured.FilePath ?? "<unsaved>"}: Incompatible CStyle CLI ({versionLine}) at '{executable}'. Minimum required version is {ExecutableResolver.MinimumCliVersion}.");
                    return false;
                }

                IReadOnlyList<string> args = CliArguments.BuildFormatArgs(new FormatRequestOptions
                {
                    StdinFilename = captured.FilePath,
                    Language = captured.Language,
                    Style = options.Style,
                    ConfigPath = options.ConfigPath,
                    Strict = options.Strict,
                    LineRange = captured.LineSelection,
                });

                ProcessRunResult formatResult = await CStyleProcessRunner.RunAsync(
                    executable,
                    args,
                    docDir,
                    captured.Text,
                    options.TimeoutMs,
                    cancelToken).ConfigureAwait(false);

                await JoinableTaskFactory.SwitchToMainThreadAsync();

                if (formatResult.Cancelled)
                {
                    LogLine($"{captured.FilePath ?? "<unsaved>"}: Formatting cancelled ({versionLine}).");
                    return false;
                }

                if (formatResult.TimedOut)
                {
                    LogAndAlert($"{captured.FilePath ?? "<unsaved>"}: Formatting timed out after {options.TimeoutMs} ms ({versionLine}).");
                    return false;
                }

                if (formatResult.LaunchError != null)
                {
                    LogAndAlert($"{captured.FilePath ?? "<unsaved>"}: {formatResult.LaunchError}");
                    return false;
                }

                if (formatResult.ExitCode != 0)
                {
                    // Never apply stdout when CLI exits non-zero; log diagnostics without buffer text.
                    IReadOnlyList<CStyleDiagnostic> diagnostics = DiagnosticParser.Parse(formatResult.Stderr);
                    if (diagnostics.Count > 0)
                    {
                        foreach (CStyleDiagnostic d in diagnostics)
                        {
                            LogLine($"{captured.FilePath ?? "<unsaved>"}({d.Line},{d.Column}): {d.Message} [{versionLine}]");
                        }
                    }
                    else
                    {
                        string msg = string.IsNullOrWhiteSpace(formatResult.Stderr)
                            ? $"exit code {formatResult.ExitCode}"
                            : formatResult.Stderr.Trim();
                        LogLine($"{captured.FilePath ?? "<unsaved>"}: {msg} [{versionLine}]");
                    }

                    ActivateOutputPane();
                    return false;
                }

                if (!EditorSession.ApplyMinimalEdit(this, captured, formatResult.Stdout, cancelToken.IsCancellationRequested, out string? rejection))
                {
                    LogLine($"{captured.FilePath ?? "<unsaved>"}: {rejection}");
                    return false;
                }

                return true;
            }
            finally
            {
                _coordinator.EndRequest(captured.DocumentKey, cancelToken);
            }
        }

        private async Task CyclePresetAsync()
        {
            await JoinableTaskFactory.SwitchToMainThreadAsync();
            CStyleOptionsPage page = GetOptions();
            ExecutableResolution resolved = ExecutableResolver.Resolve(page.ExecutablePath, null);
            if (!resolved.Success || resolved.ExecutablePath is null)
            {
                LogAndAlert(resolved.ErrorMessage ?? "CStyle executable not found.");
                return;
            }

            ProcessRunResult listResult = await CStyleProcessRunner.RunAsync(
                resolved.ExecutablePath,
                new[] { "--list-styles" },
                null,
                null,
                page.TimeoutMs,
                CancellationToken.None).ConfigureAwait(false);

            await JoinableTaskFactory.SwitchToMainThreadAsync();
            if (listResult.ExitCode != 0)
            {
                LogAndAlert($"Failed to query presets: {listResult.Stderr.Trim()}");
                return;
            }

            var choices = new List<string> { string.Empty };
            foreach (string line in listResult.Stdout.Split(new[] { "\r\n", "\n" }, StringSplitOptions.RemoveEmptyEntries))
            {
                choices.Add(line.Trim());
            }

            int idx = choices.FindIndex(s => string.Equals(s, page.Style ?? string.Empty, StringComparison.OrdinalIgnoreCase));
            string next = choices[(idx + 1) % choices.Count];
            page.Style = next;
            page.SaveSettingsToStorage();
            LogLine(string.IsNullOrEmpty(next)
                ? "Preset cleared; using .cstyle discovery."
                : $"Selected CStyle preset: {next}");
        }

        private async Task GenerateConfigInNewBufferAsync()
        {
            await JoinableTaskFactory.SwitchToMainThreadAsync();
            CStyleOptionsPage page = GetOptions();
            ExecutableResolution resolved = ExecutableResolver.Resolve(page.ExecutablePath, null);
            if (!resolved.Success || resolved.ExecutablePath is null)
            {
                LogAndAlert(resolved.ErrorMessage ?? "CStyle executable not found.");
                return;
            }

            var args = new List<string> { "--generate-config" };
            if (!string.IsNullOrWhiteSpace(page.Style))
            {
                args.Insert(0, page.Style.Trim());
                args.Insert(0, "--style");
            }

            ProcessRunResult res = await CStyleProcessRunner.RunAsync(
                resolved.ExecutablePath,
                args,
                null,
                null,
                page.TimeoutMs,
                CancellationToken.None).ConfigureAwait(false);

            await JoinableTaskFactory.SwitchToMainThreadAsync();
            if (res.ExitCode != 0)
            {
                LogAndAlert($"Failed to generate config: {res.Stderr.Trim()}");
                return;
            }

            OpenUnsavedTextBuffer(res.Stdout);
        }

        private async Task ShowEffectiveConfigAsync()
        {
            await JoinableTaskFactory.SwitchToMainThreadAsync();
            CStyleOptionsPage page = GetOptions();
            IWpfTextView? view = EditorSession.GetActiveWpfTextView(this);
            string? docPath = view is null ? null : EditorSession.TryGetDocumentPath(this, view.TextBuffer);
            string? docDir = !string.IsNullOrEmpty(docPath) ? Path.GetDirectoryName(docPath) : null;
            ExecutableResolution resolved = ExecutableResolver.Resolve(page.ExecutablePath, docDir);
            if (!resolved.Success || resolved.ExecutablePath is null)
            {
                LogAndAlert(resolved.ErrorMessage ?? "CStyle executable not found.");
                return;
            }

            var args = new List<string>();
            if (!string.IsNullOrWhiteSpace(page.Style))
            {
                args.Add("--style");
                args.Add(page.Style.Trim());
            }
            else if (!string.IsNullOrWhiteSpace(page.ConfigPath))
            {
                args.Add("--config");
                args.Add(page.ConfigPath.Trim());
            }

            args.Add("--generate-config");
            ProcessRunResult res = await CStyleProcessRunner.RunAsync(
                resolved.ExecutablePath,
                args,
                docDir,
                null,
                page.TimeoutMs,
                CancellationToken.None).ConfigureAwait(false);

            await JoinableTaskFactory.SwitchToMainThreadAsync();
            if (res.ExitCode != 0)
            {
                LogAndAlert($"Failed to resolve effective configuration: {res.Stderr.Trim()}");
                return;
            }

            LogLine("=== Effective CStyle Configuration ===");
            foreach (string line in res.Stdout.Split(new[] { "\r\n", "\n" }, StringSplitOptions.None))
            {
                LogLine(line);
            }

            ActivateOutputPane();
        }

        private void OpenUnsavedTextBuffer(string content)
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            try
            {
                object? dte = GetService(typeof(SDTE));
                if (dte != null)
                {
                    object? itemOps = dte.GetType().InvokeMember("ItemOperations", System.Reflection.BindingFlags.GetProperty, null, dte, null);
                    itemOps?.GetType().InvokeMember("NewFile", System.Reflection.BindingFlags.InvokeMethod, null, itemOps,
                        new object[] { "General\\Text File", ".cstyle", string.Empty });
                    IWpfTextView? view = EditorSession.GetActiveWpfTextView(this);
                    if (view != null)
                    {
                        using ITextEdit edit = view.TextBuffer.CreateEdit();
                        edit.Replace(0, view.TextBuffer.CurrentSnapshot.Length, content);
                        edit.Apply();
                        return;
                    }
                }
            }
            catch
            {
                // Fall back to output pane logging when NewFile is unavailable.
            }

            LogLine("Generated .cstyle configuration (save manually to apply; existing .cstyle files are not overwritten):");
            foreach (string line in content.Split(new[] { "\r\n", "\n" }, StringSplitOptions.None))
            {
                LogLine(line);
            }

            ActivateOutputPane();
        }

        private void ActivateOutputPane()
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            EnsureOutputPane()?.Activate();
        }

        private void LogLine(string message)
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            EnsureOutputPane()?.OutputStringThreadSafe(message + Environment.NewLine);
        }

        private void LogAndAlert(string message)
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            LogLine(message);
            ActivateOutputPane();
        }

        private IVsOutputWindowPane? EnsureOutputPane()
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            if (_outputPane != null)
            {
                return _outputPane;
            }

            if (GetService(typeof(SVsOutputWindow)) is IVsOutputWindow outputWindow)
            {
                Guid paneGuid = OutputPaneGuid;
                outputWindow.CreatePane(ref paneGuid, "CStyle", 1, 1);
                outputWindow.GetPane(ref paneGuid, out _outputPane);
            }

            return _outputPane;
        }

        public int OnBeforeSave(uint docCookie)
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            CStyleOptionsPage page = GetOptions();
            if (!page.FormatOnSave || _rdt is null)
            {
                return VSConstants.S_OK;
            }

            _rdt.GetDocumentInfo(docCookie, out _, out _, out _, out string moniker, out _, out _, out IntPtr docData);
            if (string.IsNullOrEmpty(moniker) || docData == IntPtr.Zero)
            {
                return VSConstants.S_OK;
            }

            if (!_coordinator.TryEnterSave(moniker))
            {
                return VSConstants.S_OK;
            }

            try
            {
                IWpfTextView? activeView = EditorSession.GetActiveWpfTextView(this);
                if (activeView != null
                    && string.Equals(EditorSession.TryGetDocumentPath(this, activeView.TextBuffer), moniker, StringComparison.OrdinalIgnoreCase)
                    && EditorSession.TryCapture(this, activeView, false, out CapturedEditorDocument? captured, out _)
                    && captured != null)
                {
                    JoinableTaskFactory.Run(() => FormatCapturedAsync(captured, CStyleOptionsSnapshot.FromPage(page)));
                }
            }
            catch (Exception ex)
            {
                LogLine($"{moniker}: Format on save skipped ({ex.Message}); original edits remain saveable.");
            }
            finally
            {
                _coordinator.ExitSave(moniker);
            }

            return VSConstants.S_OK;
        }

        public int OnAfterFirstDocumentLock(uint docCookie, uint dwRDTLockType, uint dwReadLocksRemaining, uint dwEditLocksRemaining) => VSConstants.S_OK;
        public int OnBeforeLastDocumentUnlock(uint docCookie, uint dwRDTLockType, uint dwReadLocksRemaining, uint dwEditLocksRemaining) => VSConstants.S_OK;
        public int OnAfterSave(uint docCookie) => VSConstants.S_OK;
        public int OnAfterAttributeChange(uint docCookie, uint grfAttribs) => VSConstants.S_OK;
        public int OnBeforeDocumentWindowShow(uint docCookie, int fFirstShow, IVsWindowFrame pFrame) => VSConstants.S_OK;
        public int OnAfterDocumentWindowHide(uint docCookie, IVsWindowFrame pFrame) => VSConstants.S_OK;
        public int OnAfterAttributeChangeEx(uint docCookie, uint grfAttribs, IVsHierarchy pHierOld, uint itemidOld, string pszMkDocumentOld, IVsHierarchy pHierNew, uint itemidNew, string pszMkDocumentNew) => VSConstants.S_OK;

        private sealed class CStyleOptionsSnapshot
        {
            public string ExecutablePath { get; private set; } = string.Empty;
            public string Style { get; private set; } = string.Empty;
            public string ConfigPath { get; private set; } = string.Empty;
            public bool Strict { get; private set; }
            public int TimeoutMs { get; private set; } = 5000;

            public static CStyleOptionsSnapshot FromPage(CStyleOptionsPage page) => new CStyleOptionsSnapshot
            {
                ExecutablePath = page.ExecutablePath,
                Style = page.Style,
                ConfigPath = page.ConfigPath,
                Strict = page.Strict,
                TimeoutMs = page.TimeoutMs > 0 ? page.TimeoutMs : 5000,
            };
        }
    }
}
