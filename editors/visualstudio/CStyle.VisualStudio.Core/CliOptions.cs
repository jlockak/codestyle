using System;
using System.Collections.Generic;

namespace CStyle.VisualStudio.Core
{
    public sealed class FormatRequestOptions
    {
        public string? StdinFilename { get; set; }
        public string? Language { get; set; }
        public string? Style { get; set; }
        public string? ConfigPath { get; set; }
        public bool Strict { get; set; }
        public LineSelection? LineRange { get; set; }
        public string[] ExtraArgs { get; set; } = Array.Empty<string>();
    }

    public static class CliArguments
    {
        public static IReadOnlyList<string> BuildFormatArgs(FormatRequestOptions options)
        {
            if (options is null)
            {
                throw new ArgumentNullException(nameof(options));
            }

            var args = new List<string> { "--stdin" };
            if (!string.IsNullOrWhiteSpace(options.StdinFilename))
            {
                args.Add("--stdin-filename");
                args.Add(options.StdinFilename!);
            }

            if (!string.IsNullOrWhiteSpace(options.Language))
            {
                args.Add("--language");
                args.Add(options.Language!.Trim());
            }

            string style = (options.Style ?? string.Empty).Trim();
            string config = (options.ConfigPath ?? string.Empty).Trim();
            if (!string.IsNullOrEmpty(style))
            {
                args.Add("--style");
                args.Add(style);
            }
            else
            {
                if (!string.IsNullOrEmpty(config))
                {
                    args.Add("--config");
                    args.Add(config);
                }

                if (options.Strict)
                {
                    args.Add("--strict");
                }
            }

            if (options.LineRange.HasValue)
            {
                args.Add("--lines");
                args.Add($"{options.LineRange.Value.StartLine}:{options.LineRange.Value.EndLine}");
            }

            if (options.ExtraArgs != null)
            {
                foreach (string extra in options.ExtraArgs)
                {
                    if (!string.IsNullOrEmpty(extra))
                    {
                        args.Add(extra);
                    }
                }
            }

            return args;
        }
    }
}
