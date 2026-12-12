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
cstyle one-file.cpp
cstyle --lines 10:25 --in-place one-file.cpp
cstyle --diff --recursive src
cstyle --check --strict --config .cstyle --recursive src include
cstyle --in-place --recursive src
```

A single file or stdin defaults to printing formatted bytes to stdout.
Use repeatable `--lines START[:END]` or `--offset N [--length M]` on a single
file or stdin to format only the overlapping lines while leaving bytes outside
the range untouched. Select a mode explicitly for multiple inputs. Directory discovery covers
common C/C++ source and header extensions, with `.h` treated as C++ by default.
Supply `--language c` for C headers or an explicit language for a file with
an unrecognized extension. Recursive discovery skips symbolic links.

A named `--style` selects an embedded preset and bypasses configuration
discovery. Strict mode uses a configuration file. See the [starter guides](styles/README.md).

An explicit `--config` takes precedence over the nearest ancestor `.cstyle`
and built-in defaults. For stdin, ancestor lookup starts at the working directory.
Strict mode requires a configuration file. A configuration can set
`[general] based_on` to a built-in style. Its explicit keys override that
style regardless of section order. Use `cstyle --generate-config --config team.cstyle`
to export the effective settings as a standalone file. Use the CI checkout's
formatter version and pass an explicit configuration to pin the standard.

| Exit | Meaning |
| --- | --- |
| 0 | Success or clean check |
| 1 | Formatting differences in check or diff mode |
| 2 | Argument or configuration error |
| 3 | File, parsing, safety, or processing failure |

See the [style and support matrix](docs/support.md) for coverage and safety
limits and the [milestone handoff](docs/milestones.md) for verification results.
