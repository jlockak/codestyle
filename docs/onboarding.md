# CStyle 1.0 Onboarding Guide

## Minimal Team `.cstyle` Configuration

Commit a `.cstyle` file at your repository root inheriting a built-in style and overriding only what your team standard requires:

```ini
[general]
based_on = google
max_line_length = 100

[includes]
sort = blocks
```

Export the resolved standalone config any time with `cstyle --generate-config --config .cstyle`. Pair with a root `.cstyleignore` for generated build directories (for example `build/` or `third_party/`). To freeze formatting rules across machines, pin both the `cstyle` CLI version/SHA-256 and pass `--strict --config .cstyle`.

## Integrations

- **Visual Studio Code**: Open or package [editors/vscode/](../editors/vscode/README.md), set `cstyle.executablePath` if `cstyle` is not on `PATH` (or in `build/`), and optionally enable `"editor.formatOnSave": true` with `"cstyle.strict": true`.
- **Visual Studio 2022**: Install [editors/visualstudio/](../editors/visualstudio/README.md) (`CStyle.VisualStudio-*.vsix`), configure the absolute CLI executable path under **Tools -> Options -> CStyle**, and use **Format Document**, **Format Selection**, or opt-in format-on-save.
- **Git Pre-Commit Hook**:
  ```sh
  cp hooks/pre-commit .git/hooks/pre-commit
  chmod +x .git/hooks/pre-commit
  ```
  Checks only staged index blobs (`cstyle --staged --check --strict`); see [hooks/README.md](../hooks/README.md).
- **GitHub Actions**:
  Use [the composite action](../.github/actions/cstyle/README.md) with read-only `contents: read` permissions and either full-repo checks (`changed-only: false`) or PR diff checks (`changed-only: true`, `base-ref: ${{ github.base_ref }}`, `fetch-depth: 0`), pinning `cstyle-version` and `cstyle-sha256` (or `cstyle-executable`).
- **CMake Projects**:
  ```cmake
  find_package(CStyle CONFIG REQUIRED)
  cstyle_add_targets(
      DIRECTORIES src include
      CONFIG .cstyle
  )
  ```
  Adds `check-style` and `format-style` targets without mutating sources during normal builds.
