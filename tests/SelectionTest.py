import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile

cli = Path(sys.argv[1]).resolve()

with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
    root = Path(directory)

    def run(*args, expected=0, data=None, at=root):
        proc = subprocess.run([str(cli), *map(str, args)], input=data,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE, cwd=at)
        assert proc.returncode == expected, (args, proc.returncode, proc.stdout, proc.stderr)
        return proc

    # Repository boundary (.git marker stops ancestor .cstyleignore outside repo).
    outer_bad = root / '.cstyleignore'
    outer_bad.write_text('*.cpp\n')

    repo = root / 'proj'
    repo.mkdir()
    (repo / '.git').mkdir()
    (repo / '.cstyle').write_text('[general]\nindent_size = 2\n')
    (repo / '.cstyleignore').write_text(
        '# Ignore generated subtree except keep.h\n'
        'gen/\n'
        '!gen/keep.h\n'
        '*.tmp.cpp\n'
        '/root_only.h\n'
        'has\\ space.cpp\n'
        '\\!bang.cpp\n'
        'sub/**/drop?.h\n'
    )

    gen = repo / 'gen' / 'nested'
    gen.mkdir(parents=True)
    drop_gen = gen / 'skip.cpp'
    drop_gen.write_bytes(b'int   skip(){return 1;}\n')
    keep_hdr = repo / 'gen' / 'keep.h'
    keep_hdr.write_bytes(b'int keep(){return 1;}\n')

    sub = repo / 'sub' / 'deep'
    sub.mkdir(parents=True)
    # Nested .cstyleignore overrides ancestor rule.
    (repo / 'sub' / '.cstyleignore').write_text(
        '!sub_keep.tmp.cpp\n'
    )
    nested_root_only = repo / 'sub' / 'root_only.h'
    nested_root_only.write_bytes(b'int ok(){return 2;}\n')
    root_only = repo / 'root_only.h'
    root_only.write_bytes(b'int   ignored_root(){return 2;}\n')
    drop_q = sub / 'drop1.h'
    drop_q.write_bytes(b'int   q(){return 3;}\n')
    keep_tmp = repo / 'sub' / 'sub_keep.tmp.cpp'
    keep_tmp.write_bytes(b'int kept_tmp(){return 4;}\n')
    spaced = repo / 'has space.cpp'
    spaced.write_bytes(b'int   sp(){return 5;}\n')
    bang = repo / '!bang.cpp'
    bang.write_bytes(b'int   bg(){return 6;}\n')
    main_cpp = repo / 'main.cpp'
    main_cpp.write_bytes(b'int ok(){return 0;}\n')

    # Check mode formats only unignored files (including re-included keep.h and nested override).
    chk = run('--check', '--strict', '--recursive', repo, expected=1)
    err = chk.stderr.decode('utf-8', errors='replace')
    assert 'gen/keep.h' in err
    assert 'sub/root_only.h' in err
    assert 'sub/sub_keep.tmp.cpp' in err
    assert 'main.cpp' in err
    assert 'gen/nested/skip.cpp' not in err
    assert 'drop1.h' not in err
    assert 'has space.cpp' not in err
    assert '!bang.cpp' not in err
    assert 'proj/root_only.h' not in err

    # Deduplication with Windows/forward separators and duplicate inputs.
    dup_out = run('--check', '--strict', main_cpp, str(repo / 'sub/../main.cpp'), expected=1)
    assert dup_out.stderr.decode('utf-8').count('formatting differs') == 1

    # Explicit ignored file returns 0 without formatting; --no-ignore overrides.
    explicit_ign = run('--check', '--strict', drop_gen, expected=0)
    assert explicit_ign.stderr == b''
    explicit_override = run('--check', '--strict', '--no-ignore', drop_gen, expected=1)
    assert b'formatting differs' in explicit_override.stderr

    # Editor --stdin-filename honors .cstyleignore and returns unchanged bytes.
    raw_bytes = b'int    messy(){return 9;}\n'
    stdin_ign = run('--stdin', '--stdin-filename', drop_gen, '--strict', data=raw_bytes)
    assert stdin_ign.stdout == raw_bytes
    stdin_reincl = run('--stdin', '--stdin-filename', keep_hdr, '--strict', data=raw_bytes)
    assert stdin_reincl.stdout == b'int messy()\n{\n  return 9;\n}\n'
    stdin_override = run('--stdin', '--stdin-filename', drop_gen, '--no-ignore', '--strict', data=raw_bytes)
    assert stdin_override.stdout == b'int messy()\n{\n  return 9;\n}\n'

    # All-ignored directory succeeds cleanly (exit 0).
    all_ign = repo / 'all_ignored'
    all_ign.mkdir()
    (all_ign / '.cstyleignore').write_text('*.cpp\n')
    (all_ign / 'only.cpp').write_bytes(b'int   x(){return 1;}\n')
    run('--check', '--strict', '--recursive', all_ign, expected=0)

    # Keep .cstyle lookup separate from .cstyleignore: ignoring .cstyle still applies .cstyle!
    (repo / '.cstyleignore').write_text('.cstyle\n')
    keep_cfg = run('--stdin', '--stdin-filename', main_cpp, '--strict', data=b'int x(){return 1;}\n')
    assert keep_cfg.stdout == b'int x()\n{\n  return 1;\n}\n'

with tempfile.TemporaryDirectory() as outside_dir:
    outside = Path(outside_dir)
    if not any((p / '.git').exists() for p in outside.parents):
        # Non-Git invocation boundary stops at invocation cwd, not outside/.cstyleignore above non_git.
        (outside / '.cstyleignore').write_text('*.cpp\n')
        non_git = outside / 'nogit'
        non_git.mkdir()
        (non_git / 'app.cpp').write_bytes(b'int a(){return 1;}\n')
        res_nogit = subprocess.run([str(cli), '--check', '--recursive', str(non_git)],
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, cwd=non_git)
        assert res_nogit.returncode == 1, (res_nogit.returncode, res_nogit.stderr)
        assert b'app.cpp: formatting differs' in res_nogit.stderr

        # Inaccessible directory fails gracefully while continuing traversal on sibling files.
        inacc = non_git / 'locked'
        inacc.mkdir()
        locked_ok = False
        locked_acl_applied = False
        user = os.environ.get('USERNAME', '')
        if os.name == 'nt' and user:
            acl_set = subprocess.run(['icacls', str(inacc), '/deny', f'{user}:(RD,REA)'],
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            locked_acl_applied = acl_set.returncode == 0
            if locked_acl_applied:
                try:
                    os.listdir(inacc)
                except PermissionError:
                    locked_ok = True
        elif os.name != 'nt':
            inacc.chmod(0)
            locked_ok = True
        try:
            if locked_ok:
                res_locked = subprocess.run([str(cli), '--check', '--recursive', str(non_git)],
                                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, cwd=non_git)
                assert res_locked.returncode == 3, (res_locked.returncode, res_locked.stderr)
                assert b'app.cpp: formatting differs' in res_locked.stderr
        finally:
            if os.name == 'nt' and locked_acl_applied:
                subprocess.run(['icacls', str(inacc), '/remove', user],
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            elif os.name != 'nt':
                inacc.chmod(stat.S_IRWXU)
