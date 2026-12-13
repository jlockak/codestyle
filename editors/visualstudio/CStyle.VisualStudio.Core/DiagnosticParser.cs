using System;
using System.Collections.Generic;
using System.Text.RegularExpressions;

namespace CStyle.VisualStudio.Core
{
    public sealed class CStyleDiagnostic
    {
        public CStyleDiagnostic(int line, int column, string message)
        {
            Line = line;
            Column = column;
            Message = message;
        }

        public int Line { get; }
        public int Column { get; }
        public string Message { get; }
    }

    public static class DiagnosticParser
    {
        private static readonly Regex LinePattern = new Regex(
            @"^(?:<stdin>|.+?):(\d+):(\d+):\s*(.+)$",
            RegexOptions.CultureInvariant);

        public static IReadOnlyList<CStyleDiagnostic> Parse(string? stderr)
        {
            var results = new List<CStyleDiagnostic>();
            if (string.IsNullOrEmpty(stderr))
            {
                return results;
            }

            string[] lines = stderr!.Split(new[] { "\r\n", "\n" }, StringSplitOptions.None);
            foreach (string line in lines)
            {
                if (string.IsNullOrWhiteSpace(line))
                {
                    continue;
                }

                Match match = LinePattern.Match(line);
                if (match.Success
                    && int.TryParse(match.Groups[1].Value, out int lineNumber)
                    && int.TryParse(match.Groups[2].Value, out int columnNumber))
                {
                    results.Add(new CStyleDiagnostic(lineNumber, columnNumber, match.Groups[3].Value.Trim()));
                }
            }

            return results;
        }
    }
}
