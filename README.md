# CStyle

CStyle formats common C17 and C++20 source using the checked-in standard in
[.cstyle](.cstyle). The CLI is read-only unless you pass `--in-place`. The
library takes source bytes, a language, and settings. It returns output bytes
and source-located diagnostics. A refusal returns the original input.

## Build and test

Use CMake 3.20 or later and a C++20 compiler. The tests also require Python
3.8 or later and C17 compiler support. Configure with `-DBUILD_TESTING=OFF`
for a build without the test dependencies.

```sh
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
cmake --build build --config Debug --target check-style
```

Find `cstyle` in the build directory or its configuration subdirectory,
depending on the generator. For a local installation prefix, use
`cmake --install build --config Debug --prefix build/install`.

## Use

### Synopsis

```sh
cstyle [--check|--diff|--in-place] [--strict] [--config PATH|--style NAME]
       [--language c|cpp] [--recursive] [--no-ignore] [--jobs N]
       [--lines START[:END]]... [--offset N [--length M]]
       [--verbose] [--stats] [--explain] [--report=json] [--] FILE...
cstyle --changed [--check|--diff|--in-place] [--strict] [--config PATH|--style NAME]
       [--language c|cpp] [--no-ignore] [--jobs N] [--verbose] [--stats] [--explain]
       [--report=json]
cstyle --staged [--check|--diff] [--strict] [--config PATH|--style NAME]
       [--language c|cpp] [--no-ignore] [--jobs N] [--verbose] [--stats] [--explain]
       [--report=json]
cstyle --stdin [--stdin-filename PATH] [--language c|cpp] [--config PATH|--style NAME]
       [--strict] [--no-ignore] [--jobs N] [--check|--diff] [--lines START[:END]]...
       [--offset N [--length M]] [--verbose] [--stats] [--explain] [--report=json]
cstyle [--style NAME|--config PATH] --generate-config
cstyle --list-styles | --version | --help
```

### Examples

| Command | Summary |
| --- | --- |
| `cstyle --list-styles` | Print the names of all built-in style presets, one per line. |
| `cstyle --style kr --generate-config` | Print the complete standalone INI configuration for the `kr` preset to stdout. |
| `cstyle --stdin --language cpp` | Read C++ source from stdin, format it using ancestor `.cstyle` discovery from the working directory, and write formatted bytes to stdout. |
| `cstyle --stdin --stdin-filename path/to/unsaved.cpp` | Format stdin as if it lived at `path/to/unsaved.cpp` for language detection, `.cstyle`/`.cstyleignore` lookup, and diagnostics without reading or writing disk. |
| `cstyle one-file.cpp` | Format a single file in read-only mode and print the formatted bytes to stdout. |
| `cstyle --lines 10:25 --in-place one-file.cpp` | Format only lines `10` through `25` of `one-file.cpp` in place, leaving bytes outside the range untouched. |
| `cstyle --diff --recursive src` | Recursively format all discovered C/C++ files under `src` in memory and print unified diffs without modifying files. |
| `cstyle --changed --check --strict` | Verify formatting on all Git working-tree files differing from `HEAD` (including staged edits, excluding untracked files), failing if no `.cstyle` config is found. |
| `cstyle --staged --diff --strict` | Show unified diffs for staged Git index blobs using `.cstyle` and `.cstyleignore` resolved from the Git index. |
| `cstyle --check --strict --report=json --recursive src include` | Check `src` and `include` against a required `.cstyle` config and emit a machine-readable JSON report (`schema_version = 1`) on stdout. |
| `cstyle --check --strict --jobs 4 --recursive src include` | Check `src` and `include` in parallel across 4 worker threads while preserving deterministic output ordering. |
| `cstyle --check --strict --verbose --stats --explain --recursive src include` | Check `src` and `include` and print per-file status, summary counts/timing, and rule-by-rule edit explanations to stderr. |
| `cstyle --check --strict --config .cstyle --recursive src include` | Check `src` and `include` using the explicit `.cstyle` configuration file instead of ancestor discovery. |
| `cstyle --in-place --recursive src` | Recursively format all non-ignored C/C++ files under `src` and atomically overwrite any file whose formatting changes. |

### Modes

If no mode flag is supplied for a single file or `--stdin`, CStyle prints formatted output to stdout without writing to disk. Multiple files, directories (`--recursive`), `--changed`, and `--staged` require an explicit mode (`--check`, `--diff`, or `--in-place`). Mode flags are mutually exclusive.

- **Default (stdout)**: Formats a single `FILE` or `--stdin` and writes the resulting bytes to stdout.
- **`--check`**: Checks formatting without modifying files. Exits `0` if all processed files match the style, or `1` if any differ.
- **`--diff`**: Prints unified diffs (`--- a/...` / `+++ b/...`) to stdout for files whose formatting differs. Exits `0` when clean or `1` when diffs are emitted.
- **`--in-place`**: Atomically replaces modified files via sibling temporary files after verifying unchanged permissions and mtime. Rejected for `--stdin` and `--staged`.
- **`--generate-config`**: Prints a complete standalone INI configuration to stdout. Accepts only `--style NAME` or `--config PATH` (defaults to the built-in `allman` style when neither is passed).
- **`--list-styles`**: Lists all built-in preset names (`allman`, `kr`, `compact`, `stroustrup`, `gnu`, `linux`, `google`, `llvm`, `microsoft`, `webkit`, `jsf`). Must be used alone.
- **`--version`**: Prints `CStyle <version>` and exits. Must be used alone.
- **`--help`**: Prints CLI usage summary and exits. Must be used alone.

### Input selection

Directory discovery covers `.c`, `.cc`, `.cpp`, `.cxx`, `.c++`, `.h`, `.hh`, `.hpp`, `.hxx`, `.h++`, `.ipp`, and `.ixx` (case-insensitive), skipping symbolic links.

- **`FILE...`**: One or more file or directory paths. Multiple files or directories require `--check`, `--diff`, or `--in-place`.
- **`--recursive`**: Traverses directory arguments recursively, skipping symbolic links.
- **`--stdin` (or `-`)**: Reads source bytes from stdin instead of files. Cannot be combined with `FILE...`, `--recursive`, or `--in-place`.
- **`--stdin-filename PATH`**: Requires `--stdin`. Supplies a logical path (which need not exist on disk) for extension-based language detection, ancestor `.cstyle` / `.cstyleignore` lookup relative to the working directory, and diagnostic locations. Never reads or writes `PATH`.
- **`--changed`**: Selects Git working-tree files differing from `HEAD` (including staged edits, excluding untracked files). Supported with `--check`, `--diff`, or `--in-place`; cannot be combined with `FILE...`, `--recursive`, `--stdin`, or ranges. A valid empty selection exits `0`.
- **`--staged`**: Selects Git index blobs (added, copied, modified, and renamed destinations) and resolves `.cstyle` and `.cstyleignore` from the Git index unless `--config` or `--style` is given explicitly. Supported only with `--check` or `--diff`; cannot be combined with `FILE...`, `--recursive`, `--stdin`, or ranges.
- **`--no-ignore`**: Bypasses `.cstyleignore` filtering across recursive traversal, explicit `FILE...`, `--changed`, `--staged`, and `--stdin-filename`.
- **`--`**: Ends option parsing so subsequent arguments (including filenames starting with `-`) are treated as positional `FILE` paths.

### Configuration, language, range, and execution options

- **`--config PATH`**: Uses an explicit `.cstyle` configuration file instead of ancestor `.cstyle` discovery. Cannot be combined with `--style`. Configurations may set `[general] based_on = NAME` to inherit a built-in preset and override specific keys; `cstyle --generate-config --config PATH` exports the flattened result.
- **`--style NAME`**: Selects an embedded preset directly and bypasses `.cstyle` discovery. See the [starter guides](styles/README.md). Cannot be combined with `--config` or `--strict`.
- **`--strict`**: Requires a `.cstyle` configuration file (via `--config` or ancestor/index discovery); exits `2` if none is found. Cannot be combined with `--style`.
- **`--language c|cpp`**: Forces C17 (`c`) or C++20 (`cpp`) parsing instead of extension detection. Useful for `.h` headers (which default to `cpp`), `--stdin` without `--stdin-filename`, or unrecognized file extensions.
- **`--lines START[:END]`**: Repeatable 1-based inclusive line range (`START >= 1`, `END >= START`; omitting `:END` selects line `START` only). Formats only tokens overlapping the selected lines and leaves surrounding bytes untouched. Valid only for a single file or `--stdin`.
- **`--offset N`**: 0-based UTF-8 byte offset selecting the overlapping line(s) for single-file or `--stdin` formatting. When `--length` is omitted, targets the cursor line at byte `N`.
- **`--length M`**: Byte length paired with `--offset N` (invalid without `--offset`). Expands to all lines overlapping `[N, N + M)`.
- **`--jobs N`**: Positive integer (`N >= 1`, default `1`) controlling worker-thread parallelism for multi-file runs while preserving deterministic output ordering.

### Diagnostics and reporting

All status, timing, explanations, and errors are written to stderr; formatted bytes, diffs, generated configs, and JSON reports are written exclusively to stdout.

- **`--verbose`**: Logs discovery counts, resolved language and config source per file, exclusions, and refusal reasons to stderr.
- **`--stats`**: Prints reconciled summary counts (`discovered`, `ignored`, `processed`, `clean`, `changed`, `refused`, `failed`) and elapsed milliseconds to stderr.
- **`--explain`**: Emits source-located rule explanations (`file:line:col: explain <rule> (<setting>)`) to stderr (or embeds them in JSON output when paired with `--report=json`).
- **`--report=json`**: Valid only with `--check`. Emits a single RFC 8259 JSON summary (`schema_version = 1`) on stdout without source file contents; see [report-example.json](docs/report-example.json).

### Exit status

| Exit | Meaning |
| --- | --- |
| 0 | Success or clean check |
| 1 | Formatting differences in check or diff mode |
| 2 | Argument or configuration error |
| 3 | File, parsing, safety, or processing failure |

### Creating and inheriting styles (`.cstyle`)

CStyle uses an INI-style `.cstyle` configuration file with case-sensitive section and key names, optional UTF-8 BOM, and whole-line comments starting with `#` or `;`. Duplicate sections, duplicate keys, unknown sections/keys, and invalid values fail with exit `2` before reading or modifying target files.

- **Precedence**:
  1. `--style NAME` selects an embedded preset (`allman`, `kr`, `compact`, `stroustrup`, `gnu`, `linux`, `google`, `llvm`, `microsoft`, `webkit`, or `jsf`) and bypasses `.cstyle` discovery.
  2. `--config PATH` loads the specified `.cstyle` file directly.
  3. Otherwise, CStyle searches from the file's directory (or working directory for `--stdin` without `--stdin-filename`) upward for the nearest `.cstyle` file, or falls back to built-in `allman` defaults if none is found (`--strict` exits `2` when no `.cstyle` file is found). In `--staged` mode, `.cstyle` is resolved from the Git index unless `--config` or `--style` is passed explicitly.
- **Starting from a built-in preset**:
  - Export a full standalone configuration for any preset:
    ```sh
    cstyle --style jsf --generate-config > .cstyle
    ```
  - Or create a minimal `.cstyle` that inherits a single built-in preset via `[general] based_on` and overrides only the keys your project changes (explicit keys take precedence regardless of section order; `based_on` accepts built-in preset names only, not file paths):
    ```ini
    [general]
    based_on = google
    max_line_length = 100

    [includes]
    sort = blocks
    ```
- **Flattening / pinning a config**: Run `cstyle --generate-config --config .cstyle` to expand an inherited configuration into a standalone `.cstyle` with all effective keys explicit.

See the [starter guides](styles/README.md) and [style and support matrix](docs/support.md) for all presets and setting keys.

### Exclusions (`.cstyleignore`)

`.cstyleignore` files exclude paths independently of `.cstyle` configuration lookup. Filtering applies to `--recursive` directory traversal, explicit `FILE...` arguments, `--changed`, `--staged` (resolved from the Git index), and `--stdin --stdin-filename PATH` (which returns stdin bytes unchanged with exit `0`). Pass `--no-ignore` to disable `.cstyleignore` filtering.

- **Discovery and order**: Rules are evaluated in order from ancestor `.cstyleignore` files down to nested directories, stopping at the repository `.git` root (or the invocation directory outside a Git repository). Symlinked `.cstyleignore` files are skipped. When negation rules exist, ignored directories are still traversed so re-included descendants can be visited.
- **Pattern syntax**:
  - Blank lines and lines starting with `#` are ignored (escape literal `#`, `!`, `*`, `?`, or trailing spaces with `\`).
  - Leading `/` anchors the pattern to the directory containing that `.cstyleignore`; any other unescaped `/` before a trailing `/` also anchors the pattern relative to that directory. Without an anchoring slash, the pattern matches the basename at any depth.
  - Trailing `/` matches directories and everything inside them.
  - `*` matches zero or more non-`/` characters, `?` matches a single non-`/` character, and a standalone `**` segment matches zero or more directories.
  - Prefixing a pattern with `!` negates earlier matching rules to re-include paths.
  - Matching is case-insensitive on Windows and case-sensitive on POSIX.
- **Example `.cstyleignore`**:
  ```gitignore
  build*/
  third_party/
  generated_*.cpp
  !third_party/local_patch.h
  ```
- **In-file exclusions**: To leave a block inside a formatted file untouched without excluding the whole file, surround complete statements at the same enclosing delimiter scope with standalone `// cstyle:off` and `// cstyle:on` comments.

See the [onboarding guide](docs/onboarding.md) and [style and support matrix](docs/support.md).

## Integrations

- **Pre-commit hook**: Copy [hooks/pre-commit](hooks/pre-commit) to `.git/hooks/pre-commit`
  to check staged blobs with `cstyle --staged --check --strict` (see [hooks/README.md](hooks/README.md)).
- **GitHub Action**: Reuse [the composite action](.github/actions/cstyle/README.md) with
  read-only `contents: read` permissions (`changed-only: false` for full checks, or `changed-only: true` with `base-ref` and `fetch-depth: 0` for pull requests).
- **CMake package**: After installing CStyle, configure a consumer with `find_package(CStyle CONFIG REQUIRED)` and `cstyle_add_targets(DIRECTORIES src include CONFIG .cstyle)` to expose `check-style`, `format-style`, and `CStyle::cstyle`.
- **Editors**: Extensions under [editors/vscode/](editors/vscode/README.md) and
  [editors/visualstudio/](editors/visualstudio/README.md) share the `--stdin --stdin-filename` contract and fixtures in [editors/shared/fixtures/](editors/shared/fixtures).
