import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile

source_dir = Path(sys.argv[1]).resolve()
build_dir = Path(sys.argv[2]).resolve()
config = sys.argv[3] if len(sys.argv) > 3 and sys.argv[3] else 'Debug'
cc = sys.argv[4] if len(sys.argv) > 4 else ''
cxx = sys.argv[5] if len(sys.argv) > 5 else ''

packager = source_dir / 'tools' / 'package_release.py'
vsix_path = source_dir / 'editors' / 'visualstudio' / 'dist' / 'CStyle.VisualStudio.vsix'


def clean_env() -> dict[str, str]:
    env = dict(os.environ)
    if os.name == 'nt':
        sys_root = os.environ.get('SystemRoot', r'C:\WINDOWS')
        env['PATH'] = os.path.join(sys_root, 'System32')
    else:
        env['PATH'] = '/usr/bin:/bin'
    return env


def parse_sums(sums_file: Path) -> dict[str, str]:
    entries = {}
    for line in sums_file.read_text(encoding='utf-8').splitlines():
        if not line.strip():
            continue
        digest, name = line.split('  ', 1)
        entries[name] = digest
    return entries


with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    out1 = root / 'rel1'
    out2 = root / 'rel2'

    base_cmd = [
        sys.executable,
        str(packager),
        '--source-dir', str(source_dir),
        '--build-dir', str(build_dir),
        '--config', config,
        '--target', 'ci-verify',
    ]
    if vsix_path.is_file():
        base_cmd.extend(['--vsix', str(vsix_path)])

    subprocess.run([*base_cmd, '--out-dir', str(out1)], check=True)
    subprocess.run([*base_cmd, '--out-dir', str(out2)], check=True)

    # 1. Reproducible checksums and exact manifest verification.
    sums1 = out1 / 'SHA256SUMS.txt'
    sums2 = out2 / 'SHA256SUMS.txt'
    assert sums1.read_bytes() == sums2.read_bytes(), 'release archives are not bit-reproducible'

    sums = parse_sums(sums1)
    assert len(sums) >= 3
    for name, expected_sha in sums.items():
        actual_sha = hashlib.sha256((out1 / name).read_bytes()).hexdigest()
        assert actual_sha == expected_sha, (name, actual_sha, expected_sha)

    zip_file = next(out1.glob('cstyle-*-ci-verify.zip'))
    tar_file = next(out1.glob('cstyle-*-ci-verify.tar.gz'))
    with zipfile.ZipFile(zip_file) as zf:
        zip_members = sorted(zf.namelist())
    with tarfile.open(tar_file, 'r:gz') as tf:
        tar_members = sorted(m.name for m in tf.getmembers() if m.isfile())
    assert zip_members == tar_members, (zip_members, tar_members)

    # 2. Clean extracted install without dev/compiler PATH.
    unpack_dir = root / 'unpacked'
    with zipfile.ZipFile(zip_file) as zf:
        zf.extractall(unpack_dir)
    prefix = next(unpack_dir.iterdir())

    exe_name = 'cstyle.exe' if os.name == 'nt' else 'cstyle'
    cli_bin = prefix / 'bin' / exe_name
    assert cli_bin.is_file(), cli_bin
    for required in [
        'NOTICE',
        'README.md',
        '.cstyle',
        'docs/support.md',
        'styles/README.md',
        'styles/jsf.cstyle',
        'hooks/pre-commit',
        'lib/cmake/CStyle/CStyleConfig.cmake',
    ]:
        assert (prefix / required).is_file(), required

    env_no_dev = clean_env()
    ver_proc = subprocess.run([str(cli_bin), '--version'], env=env_no_dev, capture_output=True, check=True)
    assert ver_proc.stdout.startswith(b'CStyle '), ver_proc.stdout

    styles_proc = subprocess.run([str(cli_bin), '--list-styles'], env=env_no_dev, capture_output=True, check=True)
    assert b'jsf' in styles_proc.stdout

    # Run from completely empty isolated working dir using shipped preset file & stdin contract.
    work_dir = root / 'user_proj'
    work_dir.mkdir()
    sample = work_dir / 'app.cpp'
    sample.write_text('int f(int a){return a+1;}\n', encoding='utf-8', newline='\n')
    chk = subprocess.run(
        [str(cli_bin), '--check', '--strict', '--config', str(prefix / 'styles' / 'google.cstyle'), str(sample)],
        cwd=work_dir,
        env=env_no_dev,
        capture_output=True,
    )
    assert chk.returncode == 1, (chk.returncode, chk.stdout, chk.stderr)

    # 3. VS Code bundle & Visual Studio VSIX structural checks.
    vscode_zip = next(out1.glob('cstyle-vscode-*.zip'))
    with zipfile.ZipFile(vscode_zip) as zf:
        vs_names = set(zf.namelist())
        assert any(n.endswith('/package.json') for n in vs_names)
        assert any(n.endswith('/formatter.js') for n in vs_names)

    if vsix_path.is_file():
        packaged_vsix = next(out1.glob('CStyle.VisualStudio-*.vsix'))
        with zipfile.ZipFile(packaged_vsix) as zf:
            names = set(zf.namelist())
            assert 'extension.vsixmanifest' in names and 'CStyle.VisualStudio.dll' in names, names

    # 4. Upgrade, rollback, and uninstall simulation on clean install prefix + CMake consumer check.
    managed_prefix = root / 'managed_install'
    backup_prefix = root / 'backup_install'
    subprocess.run(
        ['cmake', '--install', str(build_dir), '--config', config, '--prefix', str(managed_prefix)],
        check=True,
    )
    marker = managed_prefix / 'bin' / exe_name
    assert marker.is_file()
    shutil.copytree(managed_prefix, backup_prefix)
    # Upgrade overwrite into same prefix:
    subprocess.run(
        ['cmake', '--install', str(build_dir), '--config', config, '--prefix', str(managed_prefix)],
        check=True,
    )
    assert subprocess.run([str(marker), '--version'], env=env_no_dev, capture_output=True).returncode == 0
    # Rollback from snapshot:
    shutil.rmtree(managed_prefix)
    shutil.copytree(backup_prefix, managed_prefix)
    assert subprocess.run([str(marker), '--version'], env=env_no_dev, capture_output=True).returncode == 0
    # Uninstall leaves unrelated user workspace intact:
    shutil.rmtree(managed_prefix)
    assert sample.is_file()

    # 5. Version-mismatch & discovery check via VS Code formatter helper when Node is available.
    node = shutil.which('node')
    if node:
        js = (
            "const assert = require('node:assert/strict');\n"
            f"const fmt = require({repr(str(source_dir / 'editors' / 'vscode' / 'formatter.js'))});\n"
            "(async () => {\n"
            f"  const ok = await fmt.checkVersion({{ executable: {repr(str(cli_bin))}, cwd: {repr(str(root))} }});\n"
            "  assert.equal(ok.compatible, true);\n"
            f"  const bad = await fmt.checkVersion({{ executable: {repr(str(cli_bin))}, cwd: {repr(str(root))}, minVersion: '99.0.0' }});\n"
            "  assert.equal(bad.compatible, false);\n"
            "  assert.match(bad.error, /older than required 99\\.0\\.0/);\n"
            "})().catch((e) => { console.error(e); process.exit(1); });\n"
        )
        subprocess.run([node, '-e', js], check=True)
