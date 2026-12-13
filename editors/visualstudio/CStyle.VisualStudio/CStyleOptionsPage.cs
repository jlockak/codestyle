using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using Microsoft.VisualStudio.Shell;

namespace CStyle.VisualStudio
{
    [ComVisible(true)]
    [Guid("9E41247A-9F70-4A3F-A531-0D5895D4F102")]
    public sealed class CStyleOptionsPage : DialogPage
    {
        [Category("Executable")]
        [DisplayName("CStyle Executable Path")]
        [Description("Optional absolute path to cstyle.exe. Leave empty to discover a trusted installation; repository-local executables are not auto-launched.")]
        public string ExecutablePath { get; set; } = string.Empty;

        [Category("Configuration")]
        [DisplayName("Built-in Style Preset")]
        [Description("Optional built-in preset (--style). Leave empty to discover .cstyle or use Config Path.")]
        public string Style { get; set; } = string.Empty;

        [Category("Configuration")]
        [DisplayName("Explicit Config Path")]
        [Description("Optional path to a .cstyle configuration file (--config). Ignored when Built-in Style Preset is set.")]
        public string ConfigPath { get; set; } = string.Empty;

        [Category("Configuration")]
        [DisplayName("Strict Mode")]
        [Description("Require a .cstyle configuration file (--strict) when no Built-in Style Preset is selected.")]
        public bool Strict { get; set; }

        [Category("Execution")]
        [DisplayName("Timeout (ms)")]
        [Description("Maximum time in milliseconds to wait for cstyle.exe before cancelling.")]
        public int TimeoutMs { get; set; } = 5000;

        [Category("Behavior")]
        [DisplayName("Format Document On Save")]
        [Description("Opt-in automatic formatting before saving a C/C++ document. Disable native Format on Save to avoid double formatting.")]
        public bool FormatOnSave { get; set; }
    }
}
