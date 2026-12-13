"""Composite GitHub Action runner for CStyle (read-only checking)."""

import hashlib
import os
from pathlib import Path
import shlex
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile

CPP_EXTENSIONS = {
    '.c', '.cc', '.cpp', '.cxx', '.c++',
    '.h', '.hh', '.hpp', '.hxx', '.h++', '.ipp', '.ixx',
}


def as_bool(value: str, default: bool = False) -> bool:
    if not value:
        return default
    return value.strip().lower() in {'1', 'true', 'yes', 'on'}


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open('rb') as handle:
        for chunk in iter(lambda: handle.read(65536), b''):
            h.update(chunk)
    return h.hexdigest().lower()


def resolve_expected_sha256(checksum_spec: str, filename: str) -> str:
    spec = checksum_spec.strip()
    if not spec:
        raise RuntimeError('Downloading a CStyle artifact requires inputs.checksum (SHA-256 hex or checksums file)')
    maybe_path = Path(spec)
    if maybe_path.is_file():
        for raw_line in maybe_path.read_text(encoding='utf-8').splitlines():
            parts = raw_line.strip().split()
            if len(parts) >= 2:
                digest, name = parts[0].lower(), parts[-1].lstrip('*')
                if name == filename or Path(name).name == filename:
                    return digest
        raise RuntimeError(f'No SHA-256 entry for {filename} in {maybe_path}')
    if len(spec) == 64 and all(c in '0123456789abcdefABCDEF' for c in spec):
        return spec.lower()
    raise RuntimeError(f'Invalid SHA-256 checksum specification: {spec}')


def install_pinned_artifact(version: str, download_url: str, checksum_spec: str, cache_dir: Path) -> Path:
    if not download_url:
        raise RuntimeError(
            f'No download-url supplied for pinned version {version}. Pass inputs.executable or inputs.download-url.'
        )
    archive_name = Path(download_url.split('?')[0]).name or f'cstyle-{version}'
    archive_path = cache_dir / archive_name
    urllib.request.urlretrieve(download_url, archive_path)
    expected = resolve_expected_sha256(checksum_spec, archive_name)
    actual = sha256_file(archive_path)
    if actual != expected:
        raise RuntimeError(f'Checksum mismatch for {archive_name}: expected {expected}, got {actual}')

    extract_dir = cache_dir / 'bin'
    extract_dir.mkdir(parents=True, exist_ok=True)
    if archive_name.endswith('.zip'):
        with zipfile.ZipFile(archive_path) as zf:
            zf.extractall(extract_dir)
    elif archive_name.endswith(('.tar.gz', '.tgz')):
        with tarfile.open(archive_path, 'r:gz') as tf:
            tf.extractall(extract_dir)
    else:
        target = extract_dir / archive_name
        shutil.copy2(archive_path, target)
        target.chmod(target.stat().st_mode | stat.S_IXUSR)

    exe_name = 'cstyle.exe' if os.name == 'nt' else 'cstyle'
    for candidate in [extract_dir / exe_name, *extract_dir.rglob(exe_name)]:
        if candidate.is_file():
            candidate.chmod(candidate.stat().st_mode | stat.S_IXUSR)
            return candidate
    raise RuntimeError(f'Extracted archive did not contain {exe_name}')


def collect_merge_base_files(base_ref: str) -> list[str]:
    if not base_ref.strip():
        raise RuntimeError('changed-only=true requires an explicit base-ref (e.g. PR base SHA or origin/main)')
    shallow = subprocess.run(
        ['git', 'rev-parse', '--is-shallow-repository'],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
    )
    if shallow.returncode != 0:
        raise RuntimeError(f'git rev-parse failed: {shallow.stderr.strip()}')

    merge_base = subprocess.run(
        ['git', 'merge-base', base_ref.strip(), 'HEAD'],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
    )
    if merge_base.returncode != 0:
        hint = ' (shallow clone detected; use fetch-depth: 0)' if shallow.stdout.strip() == 'true' else ''
        raise RuntimeError(f'Cannot compute merge-base with {base_ref}{hint}: {merge_base.stderr.strip()}')
    base_sha = merge_base.stdout.strip()

    diff = subprocess.run(
        ['git', 'diff', '--name-only', '--diff-filter=ACMRT', '-z', f'{base_sha}...HEAD'],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE,
    )
    if diff.returncode != 0:
        raise RuntimeError(f'git diff failed: {diff.stderr.decode(errors="replace").strip()}')
    top = subprocess.check_output(['git', 'rev-parse', '--show-toplevel'], text=True).strip()
    top_path = Path(top)
    files = []
    for raw in diff.stdout.split(b'\x00'):
        if not raw:
            continue
        rel = raw.decode('utf-8', errors='surrogateescape')
        candidate = top_path / rel
        if candidate.suffix.lower() in CPP_EXTENSIONS and candidate.is_file():
            files.append(str(candidate))
    return files


def main() -> int:
    executable = os.environ.get('CSTYLE_ACTION_EXECUTABLE', '').strip()
    version = os.environ.get('CSTYLE_ACTION_VERSION', '').strip()
    download_url = os.environ.get('CSTYLE_ACTION_DOWNLOAD_URL', '').strip()
    checksum = os.environ.get('CSTYLE_ACTION_CHECKSUM', '').strip()
    config = os.environ.get('CSTYLE_ACTION_CONFIG', '').strip()
    style = os.environ.get('CSTYLE_ACTION_STYLE', '').strip()
    raw_paths = os.environ.get('CSTYLE_ACTION_PATHS', '.')
    recursive = as_bool(os.environ.get('CSTYLE_ACTION_RECURSIVE', 'true'), True)
    strict = as_bool(os.environ.get('CSTYLE_ACTION_STRICT', 'true'), True)
    changed_only = as_bool(os.environ.get('CSTYLE_ACTION_CHANGED_ONLY', 'false'), False)
    base_ref = os.environ.get('CSTYLE_ACTION_BASE_REF', '').strip()
    extra_args = shlex.split(os.environ.get('CSTYLE_ACTION_EXTRA_ARGS', ''), posix=(os.name != 'nt'))

    with tempfile.TemporaryDirectory() as tmp:
        if executable:
            cli = Path(executable)
            if not cli.is_file():
                raise RuntimeError(f'Configured executable not found: {cli}')
        elif version:
            cli = install_pinned_artifact(version, download_url, checksum, Path(tmp))
        else:
            found = shutil.which('cstyle')
            if not found:
                raise RuntimeError('Provide inputs.executable, inputs.version + checksum, or install cstyle on PATH')
            cli = Path(found)

        args = [str(cli), '--check']
        if style:
            args.extend(['--style', style])
        else:
            if config:
                args.extend(['--config', config])
            if strict:
                args.append('--strict')
        args.extend(extra_args)

        if changed_only:
            targets = collect_merge_base_files(base_ref)
            if not targets:
                print('No changed C/C++ files relative to merge-base.')
                return 0
        else:
            targets = [item for line in raw_paths.splitlines() for item in shlex.split(line) if item]
            if not targets:
                targets = ['.']
            if recursive and any(Path(t).is_dir() for t in targets):
                args.append('--recursive')

        args.append('--')
        args.extend(targets)
        return subprocess.run(args).returncode


if __name__ == '__main__':
    try:
        sys.exit(main())
    except Exception as exc:
        print(f'cstyle action error: {exc}', file=sys.stderr)
        sys.exit(3)
