import os
from pathlib import Path
import subprocess
import sys
import tempfile

cli = Path(sys.argv[1]).resolve()


def git(cwd, *args, expected=0):
    proc = subprocess.run(['git', *args], cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if expected is not None:
        assert proc.returncode == expected, (args, proc.returncode, proc.stdout, proc.stderr)
    return proc


def run(cwd, *args, expected=0, env=None):
    proc = subprocess.run([str(cli), *map(str, args)], cwd=cwd,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
    assert proc.returncode == expected, (args, proc.returncode, proc.stdout, proc.stderr)
    return proc


# 1. Outside a repository: fail clearly (exit 3).
with tempfile.TemporaryDirectory() as outside_dir:
    outside = Path(outside_dir)
    if not any((p / '.git').exists() for p in outside.parents):
        out_res = run(outside, '--changed', '--check', expected=3)
        assert b'not inside a git repository' in out_res.stderr

# 2. When git is unavailable on PATH: fail clearly (exit 3).
with tempfile.TemporaryDirectory() as empty_bin:
    clean_env = dict(os.environ)
    clean_env['PATH'] = empty_bin
    no_git = run(Path(empty_bin), '--staged', '--check', expected=3, env=clean_env)
    assert b'git executable not found' in no_git.stderr

# 3. Initial commit (unborn HEAD) and full Git selector coverage in isolated temp repos.
with tempfile.TemporaryDirectory() as tmp:
    repo = Path(tmp) / 'repo'
    repo.mkdir()
    git(repo, 'init', '-q')
    git(repo, 'config', 'user.email', 'test@example.com')
    git(repo, 'config', 'user.name', 'Test User')
    git(repo, 'config', 'core.autocrlf', 'false')

    (repo / '.cstyle').write_text('[general]\nindent_size = 2\n')
    (repo / 'first.cpp').write_bytes(b'int first(){return 1;}\n')
    git(repo, 'add', '.cstyle', 'first.cpp')
    # Reject --staged --in-place.
    run(repo, '--staged', '--in-place', expected=2)
    # Initial commit staged diff & check before HEAD exists:
    init_staged = run(repo, '--staged', '--check', '--strict', expected=1)
    assert b'first.cpp: formatting differs' in init_staged.stderr
    # Untracked file must be excluded from --changed even before HEAD exists:
    (repo / 'untracked.cpp').write_bytes(b'int   untracked(){return 9;}\n')
    init_changed = run(repo, '--changed', '--check', '--strict', expected=1)
    assert b'first.cpp' in init_changed.stderr and b'untracked.cpp' not in init_changed.stderr

    # Commit clean formatted files for baseline HEAD.
    (repo / 'first.cpp').write_bytes(b'int first()\n{\n  return 1;\n}\n')
    (repo / 'unchanged.cpp').write_bytes(b'int keep()\n{\n  return 2;\n}\n')
    (repo / 'to_delete.cpp').write_bytes(b'int gone()\n{\n  return 3;\n}\n')
    (repo / 'sub').mkdir()
    (repo / 'sub' / 'rename_src.cpp').write_bytes(b'int ren()\n{\n  return 4;\n}\n')
    (repo / 'bin.c').write_bytes(b'\x00\x01\x02\x03')
    git(repo, 'add', '.cstyle', 'first.cpp', 'unchanged.cpp', 'to_delete.cpp', 'sub/rename_src.cpp', 'bin.c')
    git(repo, 'commit', '-q', '-m', 'clean baseline')

    # Clean repository: empty selection succeeds with exit 0.
    run(repo, '--changed', '--check', '--strict', expected=0)
    run(repo, '--staged', '--check', '--strict', expected=0)

    # Opposite staged vs unstaged states + partially staged .cstyle and .cstyleignore!
    target = repo / 'first.cpp'
    # Staged state: CLEAN under staged indent_size=2; Unstaged worktree: DIRTY + disk indent_size=8!
    (repo / '.cstyle').write_text('[general]\nindent_size = 2\n')
    target.write_bytes(b'int first()\n{\n  return 1;\n}\n')
    git(repo, 'add', '.cstyle', 'first.cpp')
    # Now mutate working tree (.cstyle -> indent_size=8, first.cpp -> unformatted):
    (repo / '.cstyle').write_text('[general]\nindent_size = 8\n')
    target.write_bytes(b'int first(){return 1;}\n')

    staged_before = git(repo, 'show', ':first.cpp').stdout
    work_before = target.read_bytes()
    assert staged_before != work_before

    # --staged sees clean index blob under index .cstyle (indent_size=2) -> exit 0!
    run(repo, '--staged', '--check', '--strict', expected=0)
    # --changed sees unformatted working-tree bytes -> exit 1!
    chg = run(repo, '--changed', '--diff', '--strict', expected=1)
    assert b'        return 1;' in chg.stdout

    # Now stage DIRTY file and restore CLEAN on disk (exact opposite!).
    (repo / '.cstyle').write_text('[general]\nindent_size = 2\n')
    target.write_bytes(b'int first(){return 1;}\n')
    git(repo, 'add', 'first.cpp', '.cstyle')
    target.write_bytes(b'int first()\n{\n  return 1;\n}\n')
    staged_blob_before = git(repo, 'show', ':first.cpp').stdout
    assert run(repo, '--staged', '--check', '--strict', expected=1).stderr.count(b'first.cpp: formatting differs') == 1
    staged_diff = run(repo, '--staged', '--diff', '--strict', expected=1).stdout
    assert b'+  return 1;' in staged_diff
    # Read-only commands preserved both index and working tree verbatim.
    assert git(repo, 'show', ':first.cpp').stdout == staged_blob_before
    assert target.read_bytes() == b'int first()\n{\n  return 1;\n}\n'

    # Explicit external --config overrides staged .cstyle.
    ext_cfg = Path(tmp) / 'ext.cstyle'
    ext_cfg.write_text('[general]\nindent_size = 6\n')
    ext_diff = run(repo, '--staged', '--diff', '--config', ext_cfg, expected=1).stdout
    assert b'+      return 1;' in ext_diff

    # Stage clean first.cpp back so we can isolate paths with dashes, spaces, Unicode, renames, deletions, binaries.
    target.write_bytes(b'int first()\n{\n  return 1;\n}\n')
    git(repo, 'add', 'first.cpp')
    git(repo, 'rm', '-q', 'to_delete.cpp')
    git(repo, 'mv', 'sub/rename_src.cpp', 'sub/-dash caf\u00e9.cpp')
    (repo / 'sub' / '-dash caf\u00e9.cpp').write_bytes(b'int ren(){return 4;}\n')
    (repo / 'bin.c').write_bytes(b'\x00\x01\x09\xff')
    git(repo, 'add', '--', 'sub/-dash caf\u00e9.cpp', 'bin.c')

    # Execute from subdirectory: paths resolved relative to repo root, dashes/spaces/Unicode handled!
    sub_res = run(repo / 'sub', '--staged', '--diff', '--strict', expected=1)
    assert 'sub/-dash caf\u00e9.cpp'.encode('utf-8') in sub_res.stdout
    assert b'to_delete.cpp' not in sub_res.stdout and b'bin.c' not in sub_res.stdout

    # Staged .cstyleignore excludes renamed file without using working-tree .cstyleignore.
    (repo / '.cstyleignore').write_text('*-dash*\n')
    # Unstaged .cstyleignore does NOT ignore staged file!
    run(repo, '--staged', '--check', '--strict', expected=1)
    git(repo, 'add', '.cstyleignore')
    run(repo, '--staged', '--check', '--strict', expected=0)
    # --no-ignore overrides staged .cstyleignore:
    run(repo, '--staged', '--no-ignore', '--check', '--strict', expected=1)

    # In-place --changed formats working tree cleanly.
    git(repo, 'rm', '-q', '-f', '.cstyleignore')
    (repo / '.cstyleignore').unlink(missing_ok=True)
    run(repo, '--changed', '--in-place', '--strict', expected=0)
    assert (repo / 'sub' / '-dash caf\u00e9.cpp').read_bytes() == b'int ren()\n{\n  return 4;\n}\n'

    # Conflicts fail clearly (exit 3).
    git(repo, 'commit', '-q', '-a', '-m', 'checkpoint')
    git(repo, 'checkout', '-q', '-b', 'branch_b')
    (repo / 'first.cpp').write_bytes(b'int first()\n{\n  return 10;\n}\n')
    git(repo, 'commit', '-q', '-a', '-m', 'b')
    git(repo, 'checkout', '-q', 'master') if git(repo, 'rev-parse', '--verify', 'master', expected=None).returncode == 0 else git(repo, 'checkout', '-q', 'main')
    (repo / 'first.cpp').write_bytes(b'int first()\n{\n  return 20;\n}\n')
    git(repo, 'commit', '-q', '-a', '-m', 'a')
    merge = git(repo, 'merge', 'branch_b', expected=1)
    conflict_chk = run(repo, '--changed', '--check', expected=3)
    assert b'unresolved merge conflict' in conflict_chk.stderr
