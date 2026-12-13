# CStyle Pre-Commit Hook

An opt-in Git `pre-commit` hook that checks staged C and C++ index blobs (`cstyle --staged --check --strict`) using the `.cstyle` and `.cstyleignore` files staged in the Git index. It never modifies working-tree files, never restages files automatically, and never edits global Git settings.

## Installation

Copy the hook into your repository's `.git/hooks/` directory:

```sh
cp hooks/pre-commit .git/hooks/pre-commit
chmod +x .git/hooks/pre-commit
```

On Windows (Git for Windows), set `CSTYLE_BIN` in your environment if `cstyle.exe` is not already on `PATH`.

## Chaining with Existing Hooks

If you already have a `.git/hooks/pre-commit` script (or a hook manager), either invoke `hooks/pre-commit` from your existing hook or set `CSTYLE_NEXT_HOOK=/path/to/previous-pre-commit` before invoking `cstyle`'s hook.

## Usage & Removal

- **Preview staged diff before committing**: `cstyle --staged --diff --strict`
- **Format tracked working-tree changes**: `cstyle --changed --in-place --strict` (then inspect and `git add` selectively)
- **Temporary bypass**: `git commit --no-verify`
- **Uninstall**: `rm .git/hooks/pre-commit`
