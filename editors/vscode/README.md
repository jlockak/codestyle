# CStyle VS Code Extension

Formats C and C++ files and selections (`Format Document` and `Format Selection`) using the `cstyle` CLI, surfaces safety refusal diagnostics in the Problems panel, and includes commands to pick a built-in preset or generate a `.cstyle` configuration file.

## Requirements

Build or install the `cstyle` executable (`0.6.0` or later). If `cstyle` is not on your `PATH`, set `cstyle.executablePath` (or keep a `build/cstyle(.exe)` binary inside the workspace, which the extension checks automatically).

## Quick Try (Extension Development Host)

1. Open `editors/vscode` in VS Code.
2. Press `F5` to launch an Extension Development Host window.
3. Open a C/C++ project (or this repository) and set CStyle as the default formatter:

```json
{
  "[c]": {
    "editor.defaultFormatter": "cstyle.cstyle"
  },
  "[cpp]": {
    "editor.defaultFormatter": "cstyle.cstyle"
  },
  "editor.formatOnSave": true
}
```

## Installing or Packaging Locally

* **Symlink / copy for local use:** Copy `editors/vscode` into `~/.vscode/extensions/cstyle-0.6.0` and reload VS Code.
* **Package `.vsix`:** Run `npx @vscode/vsce package` inside `editors/vscode`, then `code --install-extension cstyle-0.6.0.vsix`.

## Commands & Settings

* **CStyle: Generate `.cstyle` Config** (`cstyle.generateConfig`) — Choose a built-in preset and write `.cstyle` at the workspace root (or open a new `.cstyle` buffer).
* **CStyle: Select Built-in Style** (`cstyle.selectStyle`) — Set `cstyle.style` for the current workspace.
* **CStyle: Show Output Log** (`cstyle.showOutput`) — Inspect invoked commands and stderr output.

See `package.json` for all `cstyle.*` settings (`executablePath`, `style`, `configPath`, `strict`, `extraArgs`, `showRefusalDiagnostics`).
