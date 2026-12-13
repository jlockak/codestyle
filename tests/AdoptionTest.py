import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

cli, build_dir, c_compiler, cxx_compiler = sys.argv[1:5]
build_config = sys.argv[5] if len(sys.argv) > 5 and sys.argv[5] else 'Debug'
cli = Path(cli).resolve()
repo_root = Path(__file__).resolve().parent.parent
shared_fixtures = repo_root / 'editors' / 'shared' / 'fixtures'


def run(cmd, cwd=None, data=None, expected=0, env=None):
    proc = subprocess.run(cmd, cwd=cwd, input=data, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, env=env)
    assert proc.returncode == expected, (cmd, proc.returncode, proc.stdout, proc.stderr)
    return proc


with tempfile.TemporaryDirectory(dir=Path.cwd()) as tmp:
    work = Path(tmp)

    # 1. CMake package install + relocation under paths containing spaces!
    install_a = work / 'install prefix one'
    install_b = work / 'relocated install space'
    run(['cmake', '--install', build_dir, '--config', build_config, '--prefix', str(install_a)])
    assert (install_a / 'lib' / 'cmake' / 'CStyle' / 'CStyleConfig.cmake').is_file()
    shutil.move(str(install_a), str(install_b))

    consumer_src = work / 'consumer with spaces'
    (consumer_src / 'src').mkdir(parents=True)
    (consumer_src / 'include').mkdir(parents=True)
    (consumer_src / '.cstyle').write_text('[general]\nindent_size = 2\n')
    dirty_cpp = consumer_src / 'src' / 'app.cpp'
    dirty_cpp.write_bytes(b'int app(){return 1;}\n')
    clean_h = consumer_src / 'include' / 'app.h'
    clean_h.write_bytes(b'int app();\n')
    (consumer_src / 'CMakeLists.txt').write_text(
        'cmake_minimum_required(VERSION 3.20)\n'
        'project(Consumer LANGUAGES CXX)\n'
        'find_package(CStyle CONFIG REQUIRED)\n'
        'cstyle_add_targets(\n'
        '    DIRECTORIES src include\n'
        '    CONFIG .cstyle\n'
        ')\n'
        'cstyle_add_targets(\n'
        '    PREFIX lib_\n'
        '    FILES include/app.h\n'
        '    STYLE allman\n'
        ')\n'
    )
    consumer_bld = work / 'consumer build space'
    run([
        'cmake', '-S', str(consumer_src), '-B', str(consumer_bld),
        f'-DCMAKE_PREFIX_PATH={install_b}',
        f'-DCMAKE_C_COMPILER={c_compiler}',
        f'-DCMAKE_CXX_COMPILER={cxx_compiler}',
    ])
    # Normal build must NOT format sources.
    run(['cmake', '--build', str(consumer_bld)])
    assert dirty_cpp.read_bytes() == b'int app(){return 1;}\n'

    # Downstream check-style fails on dirty file, format-style fixes it, check-style passes.
    run(['cmake', '--build', str(consumer_bld), '--target', 'check-style'], expected=1)
    run(['cmake', '--build', str(consumer_bld), '--target', 'format-style'])
    assert dirty_cpp.read_bytes() == b'int app()\n{\n  return 1;\n}\n'
    run(['cmake', '--build', str(consumer_bld), '--target', 'check-style'])
    run(['cmake', '--build', str(consumer_bld), '--target', 'lib_check-style'])

    # 2. Pre-commit hook rejects partially staged commit while leaving unstaged edits untouched.
    git_repo = work / 'hook repo'
    git_repo.mkdir()
    run(['git', 'init', '-q'], cwd=git_repo)
    run(['git', 'config', 'user.email', 'hook@example.com'], cwd=git_repo)
    run(['git', 'config', 'user.name', 'Hook Test'], cwd=git_repo)
    run(['git', 'config', 'core.autocrlf', 'false'], cwd=git_repo)
    (git_repo / '.cstyle').write_text('[general]\nindent_size = 2\n')
    staged_file = git_repo / 'code.cpp'
    staged_file.write_bytes(b'int f(){return 1;}\n')
    run(['git', 'add', '.cstyle', 'code.cpp'], cwd=git_repo)
    staged_file.write_bytes(b'int f()\n{\n  return 1;\n}\n')  # Unstaged working tree is clean!

    hook_sh = shutil.which('sh')
    if not hook_sh and shutil.which('git'):
        git_sh = Path(shutil.which('git')).resolve().parent.parent / 'bin' / 'sh.exe'
        if git_sh.is_file():
            hook_sh = str(git_sh)
    assert hook_sh, 'Expected sh (or Git Bash sh.exe) for hook test'
    if hook_sh:
        hook_env = dict(os.environ)
        hook_env['CSTYLE_BIN'] = str(cli)
        hook_script = repo_root / 'hooks' / 'pre-commit'
        hook_fail = run([hook_sh, str(hook_script)], cwd=git_repo, env=hook_env, expected=1)
        assert b'formatting check failed' in hook_fail.stderr
        assert staged_file.read_bytes() == b'int f()\n{\n  return 1;\n}\n'
        # Restaging formatted file makes the hook pass!
        run(['git', 'add', 'code.cpp'], cwd=git_repo)
        run([hook_sh, str(hook_script)], cwd=git_repo, env=hook_env, expected=0)

    # 3. GitHub Action script tests: checksum verification, clean/dirty/refused, PR merge-base!
    action_script = repo_root / '.github' / 'actions' / 'cstyle' / 'run_action.py'
    pkg_zip = work / 'cstyle-pkg.zip'
    with zipfile.ZipFile(pkg_zip, 'w') as zf:
        zf.write(cli, cli.name)
    good_sha = hashlib.sha256(pkg_zip.read_bytes()).hexdigest()
    checksum_file = work / 'checksums.txt'
    checksum_file.write_text(f'{good_sha}  {pkg_zip.name}\n')

    # Pinned artifact URL + bad checksum fails; good checksum succeeds:
    act_base_env = dict(os.environ)
    act_base_env.update({
        'CSTYLE_ACTION_EXECUTABLE': '',
        'CSTYLE_ACTION_VERSION': '1.0.0',
        'CSTYLE_ACTION_DOWNLOAD_URL': pkg_zip.as_uri(),
        'CSTYLE_ACTION_PATHS': 'code.cpp',
        'CSTYLE_ACTION_RECURSIVE': 'false',
        'CSTYLE_ACTION_STRICT': 'true',
        'CSTYLE_ACTION_CHANGED_ONLY': 'false',
    })
    bad_chk = dict(act_base_env, CSTYLE_ACTION_CHECKSUM='0' * 64)
    run([sys.executable, str(action_script)], cwd=git_repo, env=bad_chk, expected=3)
    good_chk = dict(act_base_env, CSTYLE_ACTION_CHECKSUM=str(checksum_file))
    run([sys.executable, str(action_script)], cwd=git_repo, env=good_chk, expected=0)

    # Dirty and refused action runs:
    staged_file.write_bytes(b'int f(){return 1;}\n')
    dirty_env = dict(act_base_env, CSTYLE_ACTION_EXECUTABLE=str(cli), CSTYLE_ACTION_VERSION='')
    run([sys.executable, str(action_script)], cwd=git_repo, env=dirty_env, expected=1)
    refusal_file = git_repo / 'broken.cpp'
    refusal_file.write_bytes((shared_fixtures / 'refusal.cpp').read_bytes())
    refused_env = dict(dirty_env, CSTYLE_ACTION_PATHS='broken.cpp')
    run([sys.executable, str(action_script)], cwd=git_repo, env=refused_env, expected=3)

    # PR merge-base check:
    refusal_file.unlink()
    staged_file.write_bytes(b'int f()\n{\n  return 1;\n}\n')
    run(['git', 'add', '.cstyle', 'code.cpp'], cwd=git_repo)
    run(['git', 'commit', '-q', '-m', 'base'], cwd=git_repo)
    base_sha = run(['git', 'rev-parse', 'HEAD'], cwd=git_repo).stdout.decode().strip()
    run(['git', 'checkout', '-q', '-b', 'pr-branch'], cwd=git_repo)
    (git_repo / 'pr_dirty.cpp').write_bytes(b'int p(){return 2;}\n')
    run(['git', 'add', 'pr_dirty.cpp'], cwd=git_repo)
    run(['git', 'commit', '-q', '-m', 'pr commit'], cwd=git_repo)
    pr_env = dict(dirty_env, CSTYLE_ACTION_CHANGED_ONLY='true', CSTYLE_ACTION_BASE_REF=base_sha)
    run([sys.executable, str(action_script)], cwd=git_repo, env=pr_env, expected=1)

    # 4. 0.7 Gate equivalence: shared nested fixture & refusal across CLI, hook, action, Node/VS adapters!
    nested_sample = shared_fixtures / 'nested' / 'sample.cpp'
    nested_bytes = nested_sample.read_bytes()
    cli_fmt = run([str(cli), '--stdin', '--stdin-filename', str(nested_sample), '--strict'], data=nested_bytes).stdout
    cli_ref = run([str(cli), '--stdin', '--stdin-filename', str(shared_fixtures / 'refusal.cpp'), '--strict'],
                  data=(shared_fixtures / 'refusal.cpp').read_bytes(), expected=3)
    assert cli_ref.stdout == (shared_fixtures / 'refusal.cpp').read_bytes()
    node = shutil.which('node')
    if node:
        vs_code_check = (
            "const fs=require('fs');"
            "const f=require('./editors/vscode/formatter');"
            "f.runCstyle({executable:process.argv[1],args:f.buildArgs({stdinFilename:process.argv[2],language:'cpp',strict:true}),"
            "input:fs.readFileSync(process.argv[2],'utf8')}).then(r=>{process.stdout.write(r.stdout);process.exit(r.exitCode);});"
        )
        node_fmt = run([node, '-e', vs_code_check, str(cli), str(nested_sample)], cwd=repo_root).stdout
        assert node_fmt == cli_fmt
