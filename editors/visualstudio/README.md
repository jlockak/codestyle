# CStyle Visual Studio 2022 Extension

Formats C and C++ documents and selections inside Visual Studio 2022 using the standalone `cstyle` CLI (`0.6.0` or later).

## Extension Model & Tested Environment Decision

- **Extension model**: Classic VSSDK `AsyncPackage` (`CStylePackage`, `.NET Framework 4.7.2`) using `IWpfTextView`, `ITextBuffer.CreateEdit()`, `ITextUndoHistory` (`CreateTransaction`), and `IVsRunningDocTableEvents3.OnBeforeSave`.
  - Chosen because in-process `ITextBuffer` + `ITextUndoHistory` guarantees single-undo edits, snapshot version validation, caret/scroll/encoding/BOM preservation, and synchronous cancellation-aware `OnBeforeSave` participation for unsaved C/C++ buffers.
- **Tested target**: Visual Studio 2022 (`17.0`–`17.14.x`, `amd64`), built with `.NET SDK 9.0` / MSBuild against VS 2022 `PublicAssemblies` and `CommonExtensions\Microsoft\Editor` assemblies. Other Visual Studio major versions (e.g. VS 2019 or VS 2026) are not claimed as compatible until explicitly tested.
- **Minimum CLI version**: `0.6.0` (with `--stdin-filename` support from Work Item 02).

## Build, Test, and VSIX Packaging

```powershell
# Build solution
dotnet build editors\visualstudio\CStyle.VisualStudio.sln -c Release

# Run unit + fake-CLI + real-CLI shared-fixture tests
$env:CSTYLE_CLI = (Resolve-Path build-roadmap\cstyle.exe)
dotnet run --project editors\visualstudio\CStyle.VisualStudio.Tests\CStyle.VisualStudio.Tests.csproj -c Release

# Package local VSIX archive
powershell -ExecutionPolicy Bypass -File editors\visualstudio\Package-Vsix.ps1 -Configuration Release
```

## Installing, Upgrading, and Uninstalling

1. **Install the CLI separately**: Install `cstyle.exe` into `%ProgramFiles%\CStyle\bin\cstyle.exe`, `%ProgramFiles(x86)%\CStyle\bin\cstyle.exe`, `%LOCALAPPDATA%\Programs\CStyle\bin\cstyle.exe`, or put a trusted installation on `PATH`.
   - For safety, the Visual Studio extension **never automatically launches binaries found inside the open solution or repository**. To use a custom binary, set **Tools -> Options -> CStyle -> General -> CStyle Executable Path** to an **absolute path**.
2. **Install / Upgrade the VSIX**: Run `VSIXInstaller.exe editors\visualstudio\dist\CStyle.VisualStudio.vsix` (or open the `.vsix` file). Upgrading replaces the same `CStyle.VisualStudio.2F88E469` extension ID.
3. **Uninstall**: Open **Extensions -> Manage Extensions** inside Visual Studio 2022, locate **CStyle Formatter**, click **Uninstall**, and restart Visual Studio.

## Commands, Keybindings, and Format on Save

- **Editor context menu / Tools -> CStyle**:
  - **CStyle: Format Document** (active only for C/C++ buffers)
  - **CStyle: Format Selection** (disabled on empty selections; rejects multi-selection / box selections)
  - **CStyle: Select Preset** (cycles presets discovered via `cstyle --list-styles` or clears to `.cstyle` discovery)
  - **CStyle: Generate .cstyle Config** (runs `--generate-config` into a new unsaved editor buffer; never overwrites an existing `.cstyle`)
  - **CStyle: Show Effective Config** / **CStyle: Show Output Log**
- **Keyboard bindings**: Native Visual Studio formatting shortcuts (`Ctrl+K, Ctrl+D` and `Ctrl+K, Ctrl+F`) are left untouched. Assign custom shortcuts to `CStyle.FormatDocument` or `CStyle.FormatSelection` under **Tools -> Options -> Environment -> Keyboard**.
- **Format on Save (off by default)**: Enable **Tools -> Options -> CStyle -> General -> Format Document On Save**. To avoid double formatting, disable Visual Studio's built-in **Tools -> Options -> Text Editor -> Code Cleanup -> Run Code Cleanup profile on Save** (or native C/C++ format-on-save extensions). Failed or timed-out save formats leave user edits intact and allow saving the original buffer.

## Troubleshooting

- Open **View -> Output** and select **CStyle** in **Show output from** to inspect executable version checks, file-located refusal diagnostics, and timeouts (buffer contents are never logged).
- If `cstyle.exe` reports incompatible version, point **CStyle Executable Path** to an absolute path of `cstyle.exe` `0.6.0` or newer.
- Experimental Instance manual smoke test checklist (to run in an interactive VS 2022 `/RootSuffix Exp` session):
  1. Unsaved `.c` buffer + `CStyle: Format Document` -> `Ctrl+Z` restores original text in one undo.
  2. C++ template selection (`Format Selection`) + nested `.cstyle` header (`editors/shared/fixtures/nested/sample.cpp`).
  3. Refusal fixture (`editors/shared/fixtures/refusal.cpp`) leaves buffer untouched and prints file/line/column diagnostic to CStyle Output pane.
  4. Slow CLI timeout while typing discards stale edits and permits normal save on `FormatOnSave = true`.
