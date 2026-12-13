using System;

namespace CStyle.VisualStudio.Core
{
    public sealed class MinimalEdit
    {
        public MinimalEdit(int startOffset, int length, string newText)
        {
            StartOffset = startOffset;
            Length = length;
            NewText = newText;
        }

        public int StartOffset { get; }
        public int Length { get; }
        public string NewText { get; }

        public static MinimalEdit? Compute(string original, string formatted)
        {
            if (original is null)
            {
                throw new ArgumentNullException(nameof(original));
            }

            if (formatted is null)
            {
                throw new ArgumentNullException(nameof(formatted));
            }

            if (string.Equals(original, formatted, StringComparison.Ordinal))
            {
                return null;
            }

            int minLength = Math.Min(original.Length, formatted.Length);
            int prefix = 0;
            while (prefix < minLength && original[prefix] == formatted[prefix])
            {
                prefix++;
            }

            int suffix = 0;
            int maxSuffix = minLength - prefix;
            while (suffix < maxSuffix
                && original[original.Length - 1 - suffix] == formatted[formatted.Length - 1 - suffix])
            {
                suffix++;
            }

            return new MinimalEdit(
                prefix,
                original.Length - prefix - suffix,
                formatted.Substring(prefix, formatted.Length - prefix - suffix));
        }
    }
}
