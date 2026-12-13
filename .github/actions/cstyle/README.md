# CStyle GitHub Action

Reusable read-only composite GitHub Action checking C/C++ formatting in CI.

## Permissions & Safety

- Uses read-only workflow permissions (`permissions: { contents: read }`) and never makes commits.
- Passes arguments safely without shell interpolation.
- Verifies SHA-256 checksums before unpacking any downloaded archive.
- Full-project check is the default on clean CI checkouts (`changed-only: false`). When `changed-only: true` is enabled for pull requests, specify `base-ref` and check out with adequate Git history (`fetch-depth: 0`) so `git merge-base` can resolve accurately.

## Usage Example

```yaml
permissions:
  contents: read

steps:
  - uses: actions/checkout@v4
  - uses: ./\.github/actions/cstyle
    with:
      executable: ./build/cstyle
      config: .cstyle
      paths: |
        src
        include
```
