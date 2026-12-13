using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace CStyle.VisualStudio.Core
{
    public sealed class ProcessRunResult
    {
        public ProcessRunResult(
            int exitCode,
            string stdout,
            string stderr,
            bool timedOut,
            bool cancelled,
            string? launchError = null)
        {
            ExitCode = exitCode;
            Stdout = stdout;
            Stderr = stderr;
            TimedOut = timedOut;
            Cancelled = cancelled;
            LaunchError = launchError;
        }

        public int ExitCode { get; }
        public string Stdout { get; }
        public string Stderr { get; }
        public bool TimedOut { get; }
        public bool Cancelled { get; }
        public string? LaunchError { get; }
    }

    public static class CStyleProcessRunner
    {
        private static readonly UTF8Encoding Utf8NoBom = new UTF8Encoding(false);

        public static async Task<ProcessRunResult> RunAsync(
            string executablePath,
            IReadOnlyList<string> arguments,
            string? workingDirectory,
            string? stdinText,
            int timeoutMs,
            CancellationToken cancellationToken)
        {
            var psi = new ProcessStartInfo
            {
                FileName = executablePath,
                UseShellExecute = false,
                RedirectStandardInput = stdinText != null,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                CreateNoWindow = true,
                StandardOutputEncoding = Utf8NoBom,
                StandardErrorEncoding = Utf8NoBom,
            };

            if (!string.IsNullOrWhiteSpace(workingDirectory))
            {
                psi.WorkingDirectory = workingDirectory;
            }

            // Use explicit argument escaping rather than shell interpolation;
            // ProcessStartInfo.ArgumentList is unavailable on netstandard2.0.
            psi.Arguments = JoinWindowsArguments(arguments);

            using var process = new Process { StartInfo = psi };
            try
            {
                if (!process.Start())
                {
                    return new ProcessRunResult(-1, string.Empty, string.Empty, false, false, $"Failed to start '{executablePath}'.");
                }
            }
            catch (Win32Exception ex)
            {
                return new ProcessRunResult(-1, string.Empty, string.Empty, false, false, $"Unable to start '{executablePath}': {ex.Message}");
            }

            Task<string> stdoutTask = process.StandardOutput.ReadToEndAsync();
            Task<string> stderrTask = process.StandardError.ReadToEndAsync();

            if (stdinText != null)
            {
                using (var writer = new System.IO.StreamWriter(process.StandardInput.BaseStream, Utf8NoBom))
                {
                    await writer.WriteAsync(stdinText).ConfigureAwait(false);
                    await writer.FlushAsync().ConfigureAwait(false);
                }
            }

            bool timedOut = false;
            bool cancelled = false;

            using var timeoutCts = timeoutMs > 0 ? new CancellationTokenSource(timeoutMs) : new CancellationTokenSource();
            using var linkedCts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken, timeoutCts.Token);

            try
            {
                await WaitForExitAsync(process, linkedCts.Token).ConfigureAwait(false);
            }
            catch (OperationCanceledException)
            {
                timedOut = timeoutMs > 0 && timeoutCts.IsCancellationRequested && !cancellationToken.IsCancellationRequested;
                cancelled = cancellationToken.IsCancellationRequested;
                TryKill(process);
            }

            string stdout = await stdoutTask.ConfigureAwait(false);
            string stderr = await stderrTask.ConfigureAwait(false);
            int exitCode = process.HasExited ? process.ExitCode : -1;
            return new ProcessRunResult(exitCode, stdout, stderr, timedOut, cancelled);
        }

        public static string JoinWindowsArguments(IEnumerable<string> arguments)
        {
            var sb = new StringBuilder();
            bool first = true;
            foreach (string arg in arguments)
            {
                if (!first)
                {
                    sb.Append(' ');
                }

                first = false;
                sb.Append(QuoteWindowsArgument(arg ?? string.Empty));
            }

            return sb.ToString();
        }

        private static string QuoteWindowsArgument(string argument)
        {
            if (argument.Length == 0)
            {
                return "\"\"";
            }

            bool needsQuotes = false;
            for (int i = 0; i < argument.Length; i++)
            {
                char c = argument[i];
                if (c == ' ' || c == '\t' || c == '"' || c == '\n' || c == '\r')
                {
                    needsQuotes = true;
                    break;
                }
            }

            if (!needsQuotes)
            {
                return argument;
            }

            var sb = new StringBuilder();
            sb.Append('"');
            int backslashes = 0;
            for (int i = 0; i < argument.Length; i++)
            {
                char c = argument[i];
                if (c == '\\')
                {
                    backslashes++;
                }
                else if (c == '"')
                {
                    sb.Append('\\', backslashes * 2 + 1);
                    sb.Append('"');
                    backslashes = 0;
                }
                else
                {
                    sb.Append('\\', backslashes);
                    sb.Append(c);
                    backslashes = 0;
                }
            }

            sb.Append('\\', backslashes * 2);
            sb.Append('"');
            return sb.ToString();
        }

        private static Task WaitForExitAsync(Process process, CancellationToken token)
        {
            if (process.HasExited)
            {
                return Task.CompletedTask;
            }

            var tcs = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
            process.EnableRaisingEvents = true;
            EventHandler handler = null!;
            handler = (sender, args) =>
            {
                process.Exited -= handler;
                tcs.TrySetResult(true);
            };
            process.Exited += handler;

            if (process.HasExited)
            {
                process.Exited -= handler;
                tcs.TrySetResult(true);
            }

            CancellationTokenRegistration reg = token.Register(() => tcs.TrySetCanceled(token));
            return tcs.Task.ContinueWith(
                t =>
                {
                    reg.Dispose();
                    if (t.IsCanceled)
                    {
                        throw new OperationCanceledException(token);
                    }
                },
                TaskScheduler.Default);
        }

        private static void TryKill(Process process)
        {
            try
            {
                if (!process.HasExited)
                {
                    process.Kill();
                }
            }
            catch
            {
                // Best effort termination on timeout or cancellation.
            }
        }
    }
}
