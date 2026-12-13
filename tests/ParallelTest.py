import hashlib
import json
from pathlib import Path
import re
import stat
import subprocess
import sys
import tempfile

cli = Path(sys.argv[1]).resolve()


def run(cwd, *args, expected=0, data=None):
    proc = subprocess.run([str(cli), *map(str, args)], cwd=cwd, input=data,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    assert proc.returncode == expected, (args, proc.returncode, proc.stdout, proc.stderr)
    return proc


def sha256_tree(root: Path):
    return {
        p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
        for p in sorted(root.rglob('*'))
        if p.is_file()
    }


with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
    root = Path(directory)

    # 1. Option validation (exit 2).
    sample = root / 'clean.cpp'
    sample.write_bytes(b'int ok()\n{\n    return 0;\n}\n')
    for bad in [
        ('--jobs', '0', '--check', sample),
        ('--jobs', '-1', '--check', sample),
        ('--jobs', 'abc', '--check', sample),
        ('--jobs', '--check', sample),
        ('--jobs', '1', '--jobs', '2', '--check', sample),
        ('--jobs', '2', '--generate-config'),
        ('--jobs', '2', '--help'),
    ]:
        run(root, *bad, expected=2)

    # 2. Stdin always runs single-worker safely even with --jobs 4.
    stdin_res = run(root, '--stdin', '--language', 'cpp', '--jobs', '4',
                    data=b'int f(){return 1;}\n')
    assert stdin_res.stdout == b'int f()\n{\n    return 1;\n}\n', stdin_res.stdout

    # 3. Deterministic JSON, stdout, stderr, and exit codes across --jobs 1, 2, 4, 8.
    proj = root / 'mixed'
    proj.mkdir()
    (proj / '.cstyle').write_text(
        '[general]\nindent_size = 2\nmax_line_length = 45\n'
        '[wrapping]\nfunction_parameters = always\n'
        '[includes]\nsort = blocks\n'
        '[alignment]\nassignments = true\n'
    )
    (proj / '.cstyleignore').write_text('ignored*.cpp\n')
    (proj / 'a_clean.cpp').write_text('int clean()\n{\n  return 0;\n}\n', encoding='utf-8', newline='\n')
    (proj / 'b_changed.cpp').write_text(
        '#include <vector>\n#include <algorithm>\n'
        'int add(int first_arg, int second_arg, int third_arg){return first_arg+second_arg+third_arg;}\n',
        encoding='utf-8',
    )
    (proj / 'c_refused.cpp').write_text('int line_no() { return __LINE__; }\n', encoding='utf-8')
    (proj / 'ignored_skip.cpp').write_text('int bad( ){return 1;}\n', encoding='utf-8')
    sub = proj / 'nested'
    sub.mkdir()
    (sub / '.cstyle').write_text('[general]\nindent_size = 4\n')
    (sub / 'd_sub.cpp').write_text('int sub_fn(){return 2;}\n', encoding='utf-8')
    unicode_file = proj / 'e_café.cpp'
    unicode_file.write_text('int cafe(){return 3;}\n', encoding='utf-8')

    ref_diff = run(proj, '--diff', '--jobs', '1', '--recursive', '.', expected=3)
    for jobs in (2, 4, 8):
        cur_diff = run(proj, '--diff', '--jobs', str(jobs), '--recursive', '.', expected=3)
        assert cur_diff.stdout == ref_diff.stdout, (jobs, cur_diff.stdout, ref_diff.stdout)
        assert cur_diff.stderr == ref_diff.stderr, (jobs, cur_diff.stderr, ref_diff.stderr)

    ref_diff_changed = run(proj, '--diff', '--jobs', '1', proj / 'b_changed.cpp', sub / 'd_sub.cpp', expected=1)
    cur_diff_changed = run(proj, '--diff', '--jobs', '4', proj / 'b_changed.cpp', sub / 'd_sub.cpp', expected=1)
    assert cur_diff_changed.stdout == ref_diff_changed.stdout
    assert cur_diff_changed.stderr == ref_diff_changed.stderr

    missing = proj / 'z_missing.cpp'
    ref_json_proc = run(
        proj, '--check', '--report=json', '--verbose', '--explain', '--stats', '--jobs', '1',
        proj / 'a_clean.cpp', proj / 'b_changed.cpp', proj / 'c_refused.cpp',
        proj / 'ignored_skip.cpp', unicode_file, sub / 'd_sub.cpp', missing,
        expected=3,
    )
    ref_json = json.loads(ref_json_proc.stdout.decode('utf-8'))
    ref_stderr_norm = re.sub(rb'elapsed=\d+ms', b'elapsed=Xms', ref_json_proc.stderr)
    ref_json['totals']['elapsed_ms'] = 0

    for jobs in (2, 4, 8):
        cur_proc = run(
            proj, '--check', '--report=json', '--verbose', '--explain', '--stats', '--jobs', str(jobs),
            proj / 'a_clean.cpp', proj / 'b_changed.cpp', proj / 'c_refused.cpp',
            proj / 'ignored_skip.cpp', unicode_file, sub / 'd_sub.cpp', missing,
            expected=3,
        )
        cur_json = json.loads(cur_proc.stdout.decode('utf-8'))
        cur_json['totals']['elapsed_ms'] = 0
        cur_stderr_norm = re.sub(rb'elapsed=\d+ms', b'elapsed=Xms', cur_proc.stderr)
        assert cur_json == ref_json, (jobs, cur_json, ref_json)
        assert cur_stderr_norm == ref_stderr_norm, (jobs, cur_stderr_norm, ref_stderr_norm)

    # 4. In-place parity (including duplicate explicit paths + many files exercising bounded window).
    dir1 = root / 'inplace1'
    dir4 = root / 'inplace4'
    for d in (dir1, dir4):
        d.mkdir()
        (d / '.cstyle').write_text('[general]\nindent_size = 2\n')
        for idx in range(96):
            (d / f'file_{idx:03d}.cpp').write_text(
                f'int fn_{idx}(int x){{return x+{idx};}}\n', encoding='utf-8'
            )
        (d / 'refused.cpp').write_text('int keep_refused(){return __LINE__;}\n', encoding='utf-8')

    # Pass explicit duplicate arguments on refused/changed file too to exercise per-path lock.
    p_in1 = run(dir1, '--in-place', '--jobs', '1', dir1 / 'file_000.cpp', dir1 / 'file_000.cpp',
                *[dir1 / f'file_{i:03d}.cpp' for i in range(1, 96)], dir1 / 'refused.cpp', expected=3)
    p_in4 = run(dir4, '--in-place', '--jobs', '4', dir4 / 'file_000.cpp', dir4 / 'file_000.cpp',
                *[dir4 / f'file_{i:03d}.cpp' for i in range(1, 96)], dir4 / 'refused.cpp', expected=3)
    t1 = sha256_tree(dir1)
    t4 = sha256_tree(dir4)
    diffs = {k: (t1.get(k), t4.get(k)) for k in sorted(set(t1) | set(t4)) if t1.get(k) != t4.get(k)}
    assert not diffs, (diffs, p_in1.stderr, p_in4.stderr)

    # Clean multi-file batch returns 0 across --jobs 4.
    clean_batch = root / 'clean_batch'
    clean_batch.mkdir()
    for idx in range(60):
        (clean_batch / f'c_{idx:03d}.cpp').write_text(
            f'int f_{idx}(int a)\n{{\n    return a + {idx};\n}}\n', encoding='utf-8', newline='\n'
        )
    run(clean_batch, '--check', '--jobs', '4', '--recursive', '.', expected=0)
    run(clean_batch, '--in-place', '--jobs', '4', '--recursive', '.', expected=0)

    # Read-only failure keeps target untouched and exits 3 even with --jobs 4.
    ro_dir = root / 'ro'
    ro_dir.mkdir()
    ro_ok = ro_dir / 'ok.cpp'
    ro_bad = ro_dir / 'locked.cpp'
    ro_ok.write_bytes(b'int ok(){return 1;}\n')
    ro_bad.write_bytes(b'int locked(){return 2;}\n')
    ro_bad.chmod(stat.S_IREAD)
    try:
        run(ro_dir, '--in-place', '--jobs', '4', ro_ok, ro_bad, expected=3)
        assert ro_bad.read_bytes() == b'int locked(){return 2;}\n'
        assert ro_ok.read_bytes() == b'int ok()\n{\n    return 1;\n}\n'
    finally:
        ro_bad.chmod(stat.S_IREAD | stat.S_IWRITE)
