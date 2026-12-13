using System;
using System.Collections.Generic;
using System.IO;
using System.Text.RegularExpressions;

namespace CStyle.VisualStudio.Core
{
    public sealed class ExecutableResolution
    {
        public ExecutableResolution(bool success, string? executablePath, string? errorMessage)
        {
            Success = success;
            ExecutablePath = executablePath;
            ErrorMessage = errorMessage;
        }

        public bool Success { get; }
        public string? ExecutablePath { get; }
        public string? ErrorMessage { get; }
    }

    public static class ExecutableResolver
    {
        public static readonly Version MinimumCliVersion = new Version(0, 6, 0);
        private static readonly Regex VersionRegex = new Regex(@"^\s*CStyle\s+(\d+\.\d+\.\d+)", RegexOptions.CultureInvariant);

        public static bool IsFullyQualifiedPath(string path)
        {
            if (string.IsNullOrWhiteSpace(path))
            {
                return false;
            }

            string trimmed = path.Trim();
            if (trimmed.StartsWith("\\\\", StringComparison.Ordinal))
            {
                return trimmed.Length > 2;
            }

            return trimmed.Length >= 3
                && char.IsLetter(trimmed[0])
                && trimmed[1] == ':'
                && (trimmed[2] == '\\' || trimmed[2] == '/');
        }

        public static ExecutableResolution Resolve(
            string? configuredPath,
            string? solutionOrDocumentDirectory,
            Func<string, bool>? fileExists = null,
            string? pathEnv = null,
            IReadOnlyList<string>? trustedRoots = null)
        {
            fileExists ??= File.Exists;
            string configured = (configuredPath ?? string.Empty).Trim();
            if (!string.IsNullOrEmpty(configured))
            {
                if (!IsFullyQualifiedPath(configured))
                {
                    return new ExecutableResolution(
                        false,
                        null,
                        $"Configured CStyle executable '{configured}' must be an absolute path. Repository-relative binaries are not launched automatically.");
                }

                string full = Path.GetFullPath(configured);
                if (!fileExists(full))
                {
                    return new ExecutableResolution(false, null, $"Configured CStyle executable not found: '{full}'.");
                }

                return new ExecutableResolution(true, full, null);
            }

            foreach (string candidate in GetTrustedCandidates(solutionOrDocumentDirectory, pathEnv, trustedRoots))
            {
                if (fileExists(candidate))
                {
                    return new ExecutableResolution(true, candidate, null);
                }
            }

            return new ExecutableResolution(
                false,
                null,
                "Could not find a trusted cstyle.exe installation. Install CStyle or configure an absolute executable path in Tools -> Options -> CStyle.");
        }

        public static IEnumerable<string> GetTrustedCandidates(
            string? workspaceRoot,
            string? pathEnv = null,
            IReadOnlyList<string>? trustedRoots = null)
        {
            var yielded = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

            IEnumerable<string> roots = trustedRoots ?? GetDefaultTrustedInstallDirectories();
            foreach (string dir in roots)
            {
                if (string.IsNullOrWhiteSpace(dir))
                {
                    continue;
                }

                foreach (string rel in new[] { Path.Combine(dir, "bin", "cstyle.exe"), Path.Combine(dir, "cstyle.exe") })
                {
                    string full = NormalizeDirOrFile(rel);
                    if (yielded.Add(full))
                    {
                        yield return full;
                    }
                }
            }

            string normalizedWorkspace = NormalizeDirectory(workspaceRoot);
            string rawPath = pathEnv ?? Environment.GetEnvironmentVariable("PATH") ?? string.Empty;
            foreach (string entry in rawPath.Split(new[] { ';' }, StringSplitOptions.RemoveEmptyEntries))
            {
                string trimmed = entry.Trim().Trim('"');
                if (string.IsNullOrEmpty(trimmed) || !IsFullyQualifiedPath(trimmed))
                {
                    continue;
                }

                string normalizedEntry = NormalizeDirectory(trimmed);
                if (!string.IsNullOrEmpty(normalizedWorkspace)
                    && (normalizedEntry.Equals(normalizedWorkspace, StringComparison.OrdinalIgnoreCase)
                        || normalizedEntry.StartsWith(normalizedWorkspace + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)))
                {
                    // Never auto-launch executables inside the open repository/solution tree.
                    continue;
                }

                string candidate = Path.Combine(normalizedEntry, "cstyle.exe");
                if (yielded.Add(candidate))
                {
                    yield return candidate;
                }
            }
        }

        public static bool TryParseVersion(string? versionOutput, out Version? version)
        {
            version = null;
            if (string.IsNullOrWhiteSpace(versionOutput))
            {
                return false;
            }

            Match match = VersionRegex.Match(versionOutput);
            if (!match.Success)
            {
                return false;
            }

            return Version.TryParse(match.Groups[1].Value, out version);
        }

        public static bool IsVersionCompatible(string? versionOutput, out Version? parsedVersion)
        {
            if (!TryParseVersion(versionOutput, out parsedVersion) || parsedVersion is null)
            {
                return false;
            }

            return parsedVersion >= MinimumCliVersion;
        }

        private static IEnumerable<string> GetDefaultTrustedInstallDirectories()
        {
            string? programFiles = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles);
            if (!string.IsNullOrEmpty(programFiles))
            {
                yield return Path.Combine(programFiles, "CStyle");
            }

            string? programFilesX86 = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86);
            if (!string.IsNullOrEmpty(programFilesX86))
            {
                yield return Path.Combine(programFilesX86, "CStyle");
            }

            string? localAppData = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            if (!string.IsNullOrEmpty(localAppData))
            {
                yield return Path.Combine(localAppData, "Programs", "CStyle");
            }
        }

        private static string NormalizeDirectory(string? dir)
        {
            if (string.IsNullOrWhiteSpace(dir))
            {
                return string.Empty;
            }

            return Path.GetFullPath(dir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        }

        private static string NormalizeDirOrFile(string path)
        {
            return Path.GetFullPath(path);
        }
    }
}
