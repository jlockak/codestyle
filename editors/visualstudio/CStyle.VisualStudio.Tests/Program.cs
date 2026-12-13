using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using CStyle.VisualStudio.Core;

namespace CStyle.VisualStudio.Tests
{
    internal static class Program
    {
        private static int _passed;

        private static async Task<int> Main(string[] args)
        {
            string? repoRoot = FindRepoRoot();
            string? realCli = args.Length > 0 ? args[0] : Environment.GetEnvironmentVariable("CSTYLE_CLI");
            if (string.IsNullOrWhiteSpace(realCli) && repoRoot != null)
            {
                foreach (string candidate in new[]
                {
                    Path.Combine(repoRoot, "build-roadmap", "cstyle.exe"),
                    Path.Combine(repoRoot, "build", "cstyle.exe"),
                })
                {
                    if (File.Exists(candidate))
                    {
                        realCli = candidate;
                        break;
                    }
                }
            }

            TestExecutableResolution();
            TestSelectionTranslation();
            TestMinimalEditAndDiagnostics();
            TestCoordinatorAndStaleChecks();
            TestCliArgumentBuilding();
            await TestFakeProcessAdapterAsync();

            if (!string.IsNullOrWhiteSpace(realCli) && File.Exists(realCli) && repoRoot != null)
            {
                await TestSharedFixturesAgainstRealCliAsync(realCli!, repoRoot);
            }
            else
            {
                Console.WriteLine("Skipping real-binary integration tests (no CSTYLE_CLI supplied).");
            }

            Console.WriteLine($"All {_passed} Visual Studio adapter tests passed.");
            return 0;
        }

        private static void Assert(bool condition, string message)
        {
            if (!condition)
            {
                throw new InvalidOperationException("Assertion failed: " + message);
            }
        }

        private static void RunTest(string name, Action action)
        {
            action();
            _passed++;
            Console.WriteLine($"[PASS] {name}");
        }

        private static async Task RunTestAsync(string name, Func<Task> action)
        {
            await action();
            _passed++;
            Console.WriteLine($"[PASS] {name}");
        }

        private static string? FindRepoRoot()
        {
            string? dir = AppContext.BaseDirectory;
            while (!string.IsNullOrEmpty(dir))
            {
                if (File.Exists(Path.Combine(dir, ".cstyle")) && Directory.Exists(Path.Combine(dir, "editors", "shared", "fixtures")))
                {
                    return dir;
                }

                dir = Path.GetDirectoryName(dir);
            }

            return null;
        }

        private static void TestExecutableResolution()
        {
            RunTest("ExecutableResolver rejects relative paths and repo-local auto-launch", () =>
            {
                ExecutableResolution rel = ExecutableResolver.Resolve(@"build\cstyle.exe", @"C:\repo");
                Assert(!rel.Success && rel.ErrorMessage!.Contains("absolute"), "relative path rejected");

                ExecutableResolution missing = ExecutableResolver.Resolve(@"C:\nonexistent\cstyle.exe", @"C:\repo", _ => false);
                Assert(!missing.Success && missing.ErrorMessage!.Contains("not found"), "missing absolute path rejected");

                string repoBin = @"C:\repo\build\cstyle.exe";
                string trustedBin = @"C:\Program Files\CStyle\bin\cstyle.exe";
                ExecutableResolution auto = ExecutableResolver.Resolve(
                    null,
                    @"C:\repo",
                    p => string.Equals(p, repoBin, StringComparison.OrdinalIgnoreCase)
                        || string.Equals(p, trustedBin, StringComparison.OrdinalIgnoreCase),
                    @"C:\repo\build;C:\tools",
                    new[] { @"C:\Program Files\CStyle" });
                Assert(auto.Success && string.Equals(auto.ExecutablePath, trustedBin, StringComparison.OrdinalIgnoreCase), "trusted binary selected");

                List<string> pathOnly = ExecutableResolver.GetTrustedCandidates(
                    @"C:\repo",
                    @"C:\repo\build;C:\Windows\System32",
                    Array.Empty<string>()).ToList();
                Assert(pathOnly.Count == 1 && pathOnly[0].StartsWith(@"C:\Windows\System32", StringComparison.OrdinalIgnoreCase), "repo build excluded from PATH discovery");

                Assert(ExecutableResolver.IsVersionCompatible("CStyle 0.6.0\n", out Version? v) && v == new Version(0, 6, 0), "0.6.0 accepted");
                Assert(!ExecutableResolver.IsVersionCompatible("CStyle 0.5.0", out _), "0.5.0 rejected");
                Assert(!ExecutableResolver.IsVersionCompatible("unknown", out _), "malformed version rejected");
            });
        }

        private static void TestSelectionTranslation()
        {
            RunTest("TextRangeTranslator handles empty, multi, column-0, and content types", () =>
            {
                Assert(!TextRangeTranslator.TranslateSelection(1, true, 0, 0, 0, 0).Valid, "empty rejected");
                Assert(!TextRangeTranslator.TranslateSelection(2, false, 0, 0, 1, 4).Valid, "multi selection rejected");

                SelectionTranslation colZero = TextRangeTranslator.TranslateSelection(1, false, 0, 0, 2, 0);
                Assert(colZero.Valid && colZero.Range!.Value.Equals(new LineSelection(1, 2)), "trailing col-0 line excluded");

                SelectionTranslation inline = TextRangeTranslator.TranslateSelection(1, false, 1, 2, 1, 6);
                Assert(inline.Valid && inline.Range!.Value.Equals(new LineSelection(2, 2)), "single-line selection mapped");

                Assert(TextRangeTranslator.LanguageForContentType("C/C++", "foo.c") == "c", ".c detected");
                Assert(TextRangeTranslator.LanguageForContentType("C/C++", "foo.h") == "cpp", ".h detected as cpp");
                Assert(TextRangeTranslator.LanguageForContentType("Text", "README.md") is null, "non-C++ ignored");
            });
        }

        private static void TestMinimalEditAndDiagnostics()
        {
            RunTest("MinimalEdit isolates changed text and leaves identical text clean", () =>
            {
                Assert(MinimalEdit.Compute("int x = 1;\n", "int x = 1;\n") is null, "unchanged returns null");
                string before = "// café 😀\r\nint x=1;\r\nint y = 2;\r\n";
                string after = "// café 😀\r\nint x = 1;\r\nint y = 2;\r\n";
                MinimalEdit? edit = MinimalEdit.Compute(before, after);
                Assert(edit != null, "minimal edit created");
                string reconstructed = before.Remove(edit!.StartOffset, edit.Length).Insert(edit.StartOffset, edit.NewText);
                Assert(reconstructed == after, "edit reconstructs output");
                Assert(edit.Length < 10, "minimal edit is localized");

                IReadOnlyList<CStyleDiagnostic> diags = DiagnosticParser.Parse(
                    "<stdin>:3:12: incomplete statement\r\nC:/dir with spaces/file.cpp:10:1: refusal\n");
                Assert(diags.Count == 2 && diags[0].Line == 3 && diags[1].Line == 10, "diagnostics parsed");
            });
        }

        private static void TestCoordinatorAndStaleChecks()
        {
            RunTest("FormatCoordinator guards stale versions, concurrent runs, and save re-entry", () =>
            {
                var coord = new FormatCoordinator();
                CancellationToken first = coord.BeginRequest("doc.cpp");
                CancellationToken second = coord.BeginRequest("doc.cpp");
                Assert(first.IsCancellationRequested && !second.IsCancellationRequested, "superseding request cancels previous");
                coord.EndRequest("doc.cpp", first);
                coord.CancelDocument("doc.cpp");
                Assert(second.IsCancellationRequested, "cancel document cancels active token");

                Assert(coord.TryEnterSave("doc.cpp"), "first save enters");
                Assert(!coord.TryEnterSave("doc.cpp"), "recursive save blocked");
                coord.ExitSave("doc.cpp");
                Assert(coord.TryEnterSave("doc.cpp"), "re-entry permitted after exit");
                coord.ExitSave("doc.cpp");

                Assert(FormatCoordinator.CanApplyEdit("a.cpp", 4, "a.cpp", 4, false, false, false), "matching snapshot allowed");
                Assert(!FormatCoordinator.CanApplyEdit("a.cpp", 4, "a.cpp", 5, false, false, false), "stale version rejected");
                Assert(!FormatCoordinator.CanApplyEdit("a.cpp", 4, "a.cpp", 4, true, false, false), "closed view rejected");
                Assert(!FormatCoordinator.CanApplyEdit("a.cpp", 4, "a.cpp", 4, false, true, false), "read-only rejected");
                Assert(!FormatCoordinator.CanApplyEdit("a.cpp", 4, "b.cpp", 4, false, false, false), "path mismatch rejected");
            });
        }

        private static void TestCliArgumentBuilding()
        {
            RunTest("CliArguments enforces style precedence and safe quoting", () =>
            {
                IReadOnlyList<string> args = CliArguments.BuildFormatArgs(new FormatRequestOptions
                {
                    StdinFilename = @"C:\my repo\café\a file.cpp",
                    Language = "cpp",
                    Style = "jsf",
                    ConfigPath = @"C:\my repo\.cstyle",
                    Strict = true,
                    LineRange = new LineSelection(4, 6),
                });
                Assert(args.SequenceEqual(new[]
                {
                    "--stdin", "--stdin-filename", @"C:\my repo\café\a file.cpp",
                    "--language", "cpp", "--style", "jsf", "--lines", "4:6",
                }), "style suppresses config and strict");
            });
        }

        private static async Task TestFakeProcessAdapterAsync()
        {
            await RunTestAsync("Runner handles fake CLI execution, large streams, cancellation, timeout, and missing exe", async () =>
            {
                string python = Environment.GetEnvironmentVariable("PYTHON") ?? "python";
                string tmpDir = Path.Combine(Path.GetTempPath(), "cstyle-vs-test-" + Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(tmpDir);
                try
                {
                    string fakeScript = Path.Combine(tmpDir, "fake_cli.py");
                    File.WriteAllText(fakeScript,
                        "import sys, time\n" +
                        "mode = sys.argv[1]\n" +
                        "data = sys.stdin.buffer.read().decode('utf-8') if mode != 'sleep' else ''\n" +
                        "if mode == 'ok':\n" +
                        "    sys.stdout.buffer.write(data.replace('=1;', ' = 1;').encode('utf-8'))\n" +
                        "    sys.exit(0)\n" +
                        "elif mode == 'refuse':\n" +
                        "    sys.stdout.buffer.write(data.encode('utf-8'))\n" +
                        "    sys.stderr.buffer.write(b'<stdin>:1:5: fake refusal\\n')\n" +
                        "    sys.exit(3)\n" +
                        "elif mode == 'flood':\n" +
                        "    sys.stdout.buffer.write(b'A' * 131072)\n" +
                        "    sys.stderr.buffer.write(b'B' * 65536)\n" +
                        "    sys.exit(0)\n" +
                        "elif mode == 'sleep':\n" +
                        "    time.sleep(5)\n" +
                        "    sys.exit(0)\n");

                    ProcessRunResult ok = await CStyleProcessRunner.RunAsync(
                        python, new[] { fakeScript, "ok" }, tmpDir, "int x=1;\n", 5000, CancellationToken.None);
                    Assert(ok.ExitCode == 0 && ok.Stdout == "int x = 1;\n", "fake ok");

                    ProcessRunResult flood = await CStyleProcessRunner.RunAsync(
                        python, new[] { fakeScript, "flood" }, tmpDir, string.Empty, 5000, CancellationToken.None);
                    Assert(flood.ExitCode == 0 && flood.Stdout.Length == 131072 && flood.Stderr.Length == 65536, "concurrent stdout/stderr drained");

                    ProcessRunResult timedOut = await CStyleProcessRunner.RunAsync(
                        python, new[] { fakeScript, "sleep" }, tmpDir, string.Empty, 100, CancellationToken.None);
                    Assert(timedOut.TimedOut, "timeout triggered");

                    using var cts = new CancellationTokenSource(100);
                    ProcessRunResult cancelled = await CStyleProcessRunner.RunAsync(
                        python, new[] { fakeScript, "sleep" }, tmpDir, string.Empty, 5000, cts.Token);
                    Assert(cancelled.Cancelled, "cancellation triggered");

                    ProcessRunResult missing = await CStyleProcessRunner.RunAsync(
                        Path.Combine(tmpDir, "does_not_exist.exe"), Array.Empty<string>(), tmpDir, string.Empty, 1000, CancellationToken.None);
                    Assert(missing.LaunchError != null, "missing executable reports launchError");
                }
                finally
                {
                    Directory.Delete(tmpDir, true);
                }
            });
        }

        private static async Task TestSharedFixturesAgainstRealCliAsync(string cliPath, string repoRoot)
        {
            await RunTestAsync("Real CLI integration against shared editor fixtures", async () =>
            {
                ProcessRunResult version = await CStyleProcessRunner.RunAsync(cliPath, new[] { "--version" }, repoRoot, null, 5000, CancellationToken.None);
                Assert(version.ExitCode == 0 && ExecutableResolver.IsVersionCompatible(version.Stdout, out _), "real CLI version compatible");

                ProcessRunResult styles = await CStyleProcessRunner.RunAsync(cliPath, new[] { "--list-styles" }, repoRoot, null, 5000, CancellationToken.None);
                Assert(styles.ExitCode == 0 && styles.Stdout.Contains("allman") && styles.Stdout.Contains("jsf"), "real CLI --list-styles");

                string fixtures = Path.Combine(repoRoot, "editors", "shared", "fixtures");
                string samplePath = Path.Combine(fixtures, "nested", "sample.cpp");
                string sampleText = File.ReadAllText(samplePath);
                SelectionTranslation sel = TextRangeTranslator.TranslateSelection(1, false, 3, 0, 4, 0);
                IReadOnlyList<string> args = CliArguments.BuildFormatArgs(new FormatRequestOptions
                {
                    StdinFilename = samplePath,
                    Language = TextRangeTranslator.LanguageForContentType("C/C++", samplePath),
                    Strict = true,
                    LineRange = sel.Range,
                });

                ProcessRunResult formatted = await CStyleProcessRunner.RunAsync(cliPath, args, repoRoot, sampleText, 5000, CancellationToken.None);
                Assert(formatted.ExitCode == 0, "shared nested sample formatted");
                MinimalEdit? edit = MinimalEdit.Compute(sampleText, formatted.Stdout);
                Assert(edit != null && formatted.Stdout.Contains("    int x = value + 1;\nint y=x*2;\n"), "minimal selection edit matches nested indent=4");

                string refusalPath = Path.Combine(fixtures, "refusal.cpp");
                string refusalText = File.ReadAllText(refusalPath);
                IReadOnlyList<string> refusalArgs = CliArguments.BuildFormatArgs(new FormatRequestOptions
                {
                    StdinFilename = refusalPath,
                    Language = "cpp",
                    Strict = true,
                });
                ProcessRunResult refused = await CStyleProcessRunner.RunAsync(cliPath, refusalArgs, repoRoot, refusalText, 5000, CancellationToken.None);
                Assert(refused.ExitCode == 3 && DiagnosticParser.Parse(refused.Stderr).Count == 1, "shared refusal reports exit 3 and diagnostic");
            });
        }
    }
}
