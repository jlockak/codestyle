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

```sh
cstyle --list-styles
cstyle --style kr --generate-config
cstyle --stdin --language cpp
cstyle --stdin --stdin-filename path/to/unsaved.cpp
cstyle one-file.cpp
cstyle --lines 10:25 --in-place one-file.cpp
cstyle --diff --recursive src
cstyle --changed --check --strict
cstyle --staged --diff --strict
cstyle --check --strict --report=json --recursive src include
cstyle --check --strict --jobs 4 --recursive src include
cstyle --check --strict --verbose --stats --explain --recursive src include
cstyle --check --strict --config .cstyle --recursive src include
cstyle --in-place --recursive src
```

A single file or stdin defaults to printing formatted bytes to stdout.
In a Git repository, `--changed` selects working-tree bytes for tracked paths
differing from `HEAD` (including staged edits, excluding untracked files) in
`--check`, `--diff`, or `--in-place` mode; `--staged` selects index blobs (added,
copied, modified, and renamed destinations) in `--check` or `--diff` mode,
resolving `.cstyle` and `.cstyleignore` from the Git index unless `--config` or
`--style` is passed explicitly. A valid empty selection succeeds cleanly.
With `--stdin --stdin-filename PATH`, CStyle reads only stdin and never writes `PATH`
(even if `PATH` does not exist on disk), using the logical path for extension-based
language detection and ancestor `.cstyle` discovery relative to the working directory.
Use repeatable `--lines START[:END]` or `--offset N [--length M]` on a single
file or stdin to format only the overlapping lines while leaving bytes outside
the range untouched. Select a mode explicitly for multiple inputs. Directory discovery covers
common C/C++ source and header extensions, with `.h` treated as C++ by default.
Supply `--language c` for C headers or an explicit language for a file with
an unrecognized extension. Recursive discovery skips symbolic links.

A named `--style` selects an embedded preset and bypasses configuration
discovery. Strict mode uses a configuration file. See the [starter guides](styles/README.md).

An explicit `--config` takes precedence over the nearest ancestor `.cstyle`
and built-in defaults. For stdin without `--stdin-filename`, ancestor lookup
starts at the working directory. Exclusions live separately in `.cstyleignore` files
(applied to recursive traversal, explicit file arguments, and `--stdin-filename`;
pass `--no-ignore` to bypass `.cstyleignore`). Strict mode requires a configuration file. A configuration can set
`[general] based_on` to a built-in style. Its explicit keys override that
style regardless of section order. Use `cstyle --generate-config --config team.cstyle`
to export the effective settings as a standalone file. Use the CI checkout's
formatter version and pass an explicit configuration to pin the standard.
Pass `--jobs N` (default `1`) to format multiple files in parallel across bounded worker queues while preserving deterministic output ordering.

| Exit | Meaning |
| --- | --- |
| 0 | Success or clean check |
| 1 | Formatting differences in check or diff mode |
| 2 | Argument or configuration error |
| 3 | File, parsing, safety, or processing failure |

See the [1.0 public contract](docs/contract.md), [onboarding guide](docs/onboarding.md), [0.6-to-1.0 upgrade guide](docs/upgrade-0.6-to-1.0.md), [style and support matrix](docs/support.md), [release checklist](docs/release-checklist.md), and [milestone handoff](docs/milestones.md).

## Integrations

- **Pre-commit hook**: Copy [hooks/pre-commit](hooks/pre-commit) to `.git/hooks/pre-commit`
  to check staged blobs with `cstyle --staged --check --strict` (see [hooks/README.md](hooks/README.md)).
- **GitHub Action**: Reuse [the composite action](.github/actions/cstyle/README.md) with
  read-only `contents: read` permissions (`changed-only: false` for full checks, or `changed-only: true` with `base-ref` and `fetch-depth: 0` for pull requests).
- **CMake package**: After installing CStyle, configure a consumer with `find_package(CStyle CONFIG REQUIRED)` and `cstyle_add_targets(DIRECTORIES src include CONFIG .cstyle)` to expose `check-style`, `format-style`, and `CStyle::cstyle`.
- **Editors**: Extensions under [editors/vscode/](editors/vscode/README.md) and
  [editors/visualstudio/](editors/visualstudio/README.md) share the `--stdin --stdin-filename` contract and fixtures in [editors/shared/fixtures/](editors/shared/fixtures).
