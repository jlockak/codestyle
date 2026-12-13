"""Package a versioned, clean-prefix CStyle release bundle with SHA256SUMS."""

import argparse
import gzip
import hashlib
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile


def detect_version(source_dir: Path) -> str:
    cmake = (source_dir / 'CMakeLists.txt').read_text(encoding='utf-8')
    m = re.search(r'project\s*\(\s*CStyle\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)', cmake)
    if not m:
        raise RuntimeError('could not detect CStyle VERSION in CMakeLists.txt')
    return m.group(1)


def copy_file(src: Path, dst: Path) -> None:
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)


def stage_tree(source_dir: Path, build_dir: Path, config: str, stage_root: Path) -> None:
    subprocess.run(
        ['cmake', '--install', str(build_dir), '--config', config, '--prefix', str(stage_root)],
        check=True,
    )
    for rel in ['README.md', 'NOTICE', 'LICENSE', '.cstyle']:
        src = source_dir / rel
        if src.is_file():
            copy_file(src, stage_root / rel)
    docs_dir = source_dir / 'docs'
    for doc_name in ['support.md', 'report-example.json']:
        if (docs_dir / doc_name).is_file():
            copy_file(docs_dir / doc_name, stage_root / 'docs' / doc_name)
    for folder in ['styles', 'hooks']:
        src_folder = source_dir / folder
        if src_folder.is_dir():
            for item in sorted(src_folder.rglob('*')):
                if item.is_file():
                    copy_file(item, stage_root / folder / item.relative_to(src_folder))
    action_dir = source_dir / '.github' / 'actions' / 'cstyle'
    if action_dir.is_dir():
        for item in sorted(action_dir.rglob('*')):
            if item.is_file():
                copy_file(item, stage_root / 'share' / 'github-action' / item.relative_to(action_dir))


def make_zip(src_root: Path, root_name: str, out_zip: Path) -> None:
    out_zip.parent.mkdir(parents=True, exist_ok=True)
    fixed_time = (2026, 1, 1, 0, 0, 0)
    with zipfile.ZipFile(out_zip, 'w', compression=zipfile.ZIP_DEFLATED) as zf:
        for item in sorted(src_root.rglob('*')):
            if not item.is_file():
                continue
            rel = Path(root_name) / item.relative_to(src_root)
            info = zipfile.ZipInfo(rel.as_posix(), date_time=fixed_time)
            data = item.read_bytes()
            is_exec = item.suffix in {'.exe', '.dll', ''} and (item.parent.name == 'bin' or item.name == 'pre-commit')
            mode = 0o755 if is_exec else 0o644
            info.external_attr = (mode & 0xFFFF) << 16
            zf.writestr(info, data)


def make_tar_gz(src_root: Path, root_name: str, out_tar: Path) -> None:
    out_tar.parent.mkdir(parents=True, exist_ok=True)

    def reset_meta(ti: tarfile.TarInfo) -> tarfile.TarInfo:
        ti.uid = 0
        ti.gid = 0
        ti.uname = ''
        ti.gname = ''
        ti.mtime = 1767225600
        return ti

    with out_tar.open('wb') as raw:
        with gzip.GzipFile(filename='', mode='wb', fileobj=raw, mtime=0) as gz:
            with tarfile.open(fileobj=gz, mode='w', format=tarfile.PAX_FORMAT) as tf:
                for item in sorted(src_root.rglob('*')):
                    if not item.is_file():
                        continue
                    rel = (Path(root_name) / item.relative_to(src_root)).as_posix()
                    tf.add(item, arcname=rel, filter=reset_meta)


def package_vscode_bundle(source_dir: Path, out_zip: Path, version: str) -> None:
    vscode_dir = source_dir / 'editors' / 'vscode'
    with tempfile.TemporaryDirectory() as tmp:
        stage = Path(tmp)
        for item in ['package.json', 'extension.js', 'formatter.js', 'README.md', '.vscodeignore']:
            src = vscode_dir / item
            if src.is_file():
                copy_file(src, stage / item)
        for extra in ['NOTICE', 'LICENSE']:
            if (source_dir / extra).is_file():
                copy_file(source_dir / extra, stage / extra)
        make_zip(stage, f'cstyle-vscode-{version}', out_zip)


def write_checksums(out_dir: Path, artifacts: list[Path]) -> Path:
    lines = []
    for path in sorted(artifacts, key=lambda p: p.name):
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        lines.append(f'{digest}  {path.name}')
    sums_path = out_dir / 'SHA256SUMS.txt'
    sums_path.write_text('\n'.join(lines) + '\n', encoding='utf-8', newline='\n')
    return sums_path


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source-dir', type=Path, default=Path.cwd())
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--out-dir', type=Path, required=True)
    parser.add_argument('--config', default='Release')
    parser.add_argument('--target', required=True, help='Platform label such as windows-x64 or linux-x64')
    parser.add_argument('--version', default='')
    parser.add_argument('--vsix', type=Path, help='Optional built Visual Studio .vsix to include')
    args = parser.parse_args()

    source_dir = args.source_dir.resolve()
    build_dir = args.build_dir.resolve()
    out_dir = args.out_dir.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    version = args.version or detect_version(source_dir)
    root_name = f'cstyle-{version}-{args.target}'

    artifacts = []
    with tempfile.TemporaryDirectory() as tmp:
        stage = Path(tmp) / root_name
        stage_tree(source_dir, build_dir, args.config, stage)
        zip_path = out_dir / f'{root_name}.zip'
        tar_path = out_dir / f'{root_name}.tar.gz'
        make_zip(stage, root_name, zip_path)
        make_tar_gz(stage, root_name, tar_path)
        artifacts.extend([zip_path, tar_path])

    vscode_zip = out_dir / f'cstyle-vscode-{version}.zip'
    package_vscode_bundle(source_dir, vscode_zip, version)
    artifacts.append(vscode_zip)

    if args.vsix and args.vsix.is_file():
        dst_vsix = out_dir / f'CStyle.VisualStudio-{version}.vsix'
        copy_file(args.vsix, dst_vsix)
        artifacts.append(dst_vsix)

    sums = write_checksums(out_dir, artifacts)
    print(f'Packaged {len(artifacts)} release artifacts + {sums.name} in {out_dir}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
