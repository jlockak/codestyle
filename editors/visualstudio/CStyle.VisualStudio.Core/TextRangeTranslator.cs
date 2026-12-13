using System;

namespace CStyle.VisualStudio.Core
{
    public readonly struct LineSelection : IEquatable<LineSelection>
    {
        public LineSelection(int startLine, int endLine)
        {
            StartLine = startLine;
            EndLine = endLine;
        }

        public int StartLine { get; }
        public int EndLine { get; }

        public bool Equals(LineSelection other) => StartLine == other.StartLine && EndLine == other.EndLine;
        public override bool Equals(object? obj) => obj is LineSelection other && Equals(other);
        public override int GetHashCode() => (StartLine * 397) ^ EndLine;
    }

    public sealed class SelectionTranslation
    {
        public SelectionTranslation(bool valid, LineSelection? range, string? errorMessage)
        {
            Valid = valid;
            Range = range;
            ErrorMessage = errorMessage;
        }

        public bool Valid { get; }
        public LineSelection? Range { get; }
        public string? ErrorMessage { get; }
    }

    public static class TextRangeTranslator
    {
        /// <summary>
        /// Translates a 0-based editor selection into a 1-based inclusive CLI --lines range.
        /// Rejects empty or multi-span (box/multi-caret) selections. When a non-empty selection
        /// ends at column 0 of a subsequent line, that trailing line is excluded.
        /// </summary>
        public static SelectionTranslation TranslateSelection(
            int selectionCount,
            bool isEmpty,
            int startLine,
            int startColumn,
            int endLine,
            int endColumn)
        {
            if (selectionCount > 1)
            {
                return new SelectionTranslation(
                    false,
                    null,
                    "CStyle: Multi-selection or box selection formatting is not supported. Select a single contiguous range.");
            }

            if (isEmpty || (startLine == endLine && startColumn == endColumn))
            {
                return new SelectionTranslation(false, null, "CStyle: Select text before running Format Selection.");
            }

            if (startLine < 0 || startColumn < 0 || endLine < startLine || (endLine == startLine && endColumn < startColumn))
            {
                return new SelectionTranslation(false, null, "CStyle: Selection bounds are invalid.");
            }

            int oneBasedStart = startLine + 1;
            int oneBasedEnd = endColumn == 0 && endLine > startLine ? endLine : endLine + 1;
            return new SelectionTranslation(true, new LineSelection(oneBasedStart, Math.Max(oneBasedStart, oneBasedEnd)), null);
        }

        public static string? LanguageForContentType(string? contentTypeName, string? filename)
        {
            if (!string.IsNullOrEmpty(filename))
            {
                string ext = System.IO.Path.GetExtension(filename).ToLowerInvariant();
                if (ext == ".c")
                {
                    return "c";
                }

                if (ext == ".cc" || ext == ".cpp" || ext == ".cxx" || ext == ".c++"
                    || ext == ".h" || ext == ".hh" || ext == ".hpp" || ext == ".hxx"
                    || ext == ".h++" || ext == ".ipp" || ext == ".ixx")
                {
                    return "cpp";
                }
            }

            if (!string.IsNullOrEmpty(contentTypeName))
            {
                string ct = contentTypeName!;
                if (ct.Equals("C/C++", StringComparison.OrdinalIgnoreCase)
                    || ct.IndexOf("C/C++", StringComparison.OrdinalIgnoreCase) >= 0
                    || ct.Equals("Cpp", StringComparison.OrdinalIgnoreCase))
                {
                    return "cpp";
                }
            }

            return null;
        }
    }
}
