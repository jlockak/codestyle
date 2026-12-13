import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

cli = Path(sys.argv[1]).resolve()


def run(cwd, *args, expected=0, data=None):
    proc = subprocess.run([str(cli), *map(str, args)], cwd=cwd, input=data,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    assert proc.returncode == expected, (args, proc.returncode, proc.stdout, proc.stderr)
    return proc


with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
    root = Path(directory)

    # 1. Malformed / incompatible option checks (exit 2).
    sample = root / 'clean.cpp'
    sample.write_bytes(b'int ok()\n{\n    return 0;\n}\n')
    for bad in [
        ('--report=xml', '--check', sample),
        ('--report', '--check', sample),
        ('--report=json', sample),
        ('--report=json', '--diff', sample),
        ('--report=json', '--in-place', sample),
        ('--report=json', '--generate-config'),
    ]:
        run(root, *bad, expected=2)

    # 2. Mixed outcomes, non-ASCII paths, JSON escaping, clean stdout, and deterministic order.
    proj = root / 'proj'
    proj.mkdir()
    (proj / '.cstyle').write_text(
        '[general]\nindent_size = 2\nmax_line_length = 40\n'
        '[wrapping]\nfunction_parameters = always\n'
        '[includes]\nsort = blocks\n'
        '[alignment]\nassignments = true\n'
        '[comments]\nreflow = true\n'
    )
    (proj / '.cstyleignore').write_text('ignored*.cpp\n')

    (proj / '01_clean.cpp').write_bytes(b'int ok()\n{\n  return 0;\n}\n')
    dirty_text = (
        '// Long standalone comment that definitely needs reflowing onto two wrapped lines.\n'
        '#include "z.h"\n'
        '#include "a.h"\n'
        'void fn(int first_arg, int second_arg){int x=1;int longer_name=20;}\n'
    )
    dirty_path = proj / '02_dirty caf\u00e9.cpp'
    dirty_path.write_bytes(dirty_text.encode('utf-8'))
    (proj / '03_refused.cpp').write_bytes(b'int bad(){return 1+;}\n')
    (proj / 'ignored_gen.cpp').write_bytes(b'int skip(){return 1;}\n')
    missing_path = proj / '04_missing.cpp'

    # Logical filename with quotes/backslashes/Unicode exercises strict JSON escaping.
    esc_res = run(proj, '--check', '--strict', '--report=json', '--stdin',
                  '--stdin-filename', 'virtual "quote"\\caf\u00e9\tdir\\file.cpp',
                  data=b'int ok(){return 1;}\n', expected=1)
    esc_json = json.loads(esc_res.stdout.decode('utf-8'))
    assert esc_json['files'][0]['path'] == 'virtual "quote"/caf\u00e9\tdir/file.cpp'

    # Run --check --report=json --explain --stats --verbose on mixed + missing files.
    res = run(root, '--check', '--strict', '--report=json', '--explain', '--stats', '--verbose',
              proj / '01_clean.cpp', dirty_path, proj / '03_refused.cpp', missing_path,
              expected=3)
    # Clean stdout: valid single JSON document with no source code leakage!
    report = json.loads(res.stdout.decode('utf-8'))
    assert report['schema_version'] == 1
    assert report['tool'] == 'CStyle'
    assert report['mode'] == 'check'
    assert re.match(r'^\d+\.\d+\.\d+', report['version'])
    assert 'first_arg' not in res.stdout.decode('utf-8')
    assert 'int bad()' not in res.stdout.decode('utf-8')

    # Reconciling totals:
    totals = report['totals']
    assert totals['clean'] == 1
    assert totals['changed'] == 1
    assert totals['refused'] == 1
    assert totals['failed'] == 1
    assert totals['ignored'] == 0
    assert totals['processed'] == totals['clean'] + totals['changed'] + totals['refused'] + totals['failed'] == 4
    assert totals['discovered'] == totals['processed'] + totals['ignored'] == 4
    assert isinstance(totals['elapsed_ms'], int) and totals['elapsed_ms'] >= 0

    # --verbose and --stats appear on stderr:
    stderr_text = res.stderr.decode('utf-8')
    assert 'discovery:' in stderr_text
    assert 'stats: discovered=4 ignored=0 processed=4 clean=1 changed=1 refused=1 failed=1' in stderr_text

    # Deterministic sorted file order and JSON escaping for special filename:
    files = report['files']
    assert [f['path'] for f in files] == sorted(f['path'] for f in files)
    by_name = {Path(f['path']).name: f for f in files}
    assert by_name['01_clean.cpp']['status'] == 'clean'
    assert by_name['01_clean.cpp']['diagnostics'] == []
    assert by_name['01_clean.cpp']['explanations'] == []

    dirty_entry = next(f for f in files if 'caf\u00e9' in f['path'])
    assert dirty_entry['status'] == 'changed'
    assert dirty_entry['diagnostics'][0]['code'] == 'CSTYLE_FORMAT_DIFFERS'
    rules = {e['rule'] for e in dirty_entry['explanations']}
    assert {'brace_placement', 'spacing', 'list_wrapping', 'include_sorting', 'comment_reflow'}.issubset(rules), rules

    refused_entry = by_name['03_refused.cpp']
    assert refused_entry['status'] == 'refused'
    assert refused_entry['diagnostics'][0]['code'] in {'CSTYLE_SYNTAX_ERROR', 'CSTYLE_LEX_ERROR'}
    assert refused_entry['diagnostics'][0]['line'] >= 1

    # Recursive check with ignored file:
    rec = run(proj, '--check', '--strict', '--recursive', '--report=json', '--stats', proj, expected=3)
    rec_json = json.loads(rec.stdout.decode('utf-8'))
    rt = rec_json['totals']
    assert rt == {
        'discovered': 4, 'ignored': 1, 'processed': 3,
        'clean': 1, 'changed': 1, 'refused': 1, 'failed': 0,
        'elapsed_ms': rt['elapsed_ms'],
    }
    assert len(rec_json['ignored']) == 1 and 'ignored_gen.cpp' in rec_json['ignored'][0]

    # Standalone --explain (stderr without --report=json) and alignment explanation:
    align_res = run(proj, '--check', '--explain', '--stdin', '--language', 'cpp',
                    data=b'int x=1;\nint longer_name=20;\n', expected=1)
    align_err = align_res.stderr.decode('utf-8')
    assert 'explain alignment (alignment.assignments)' in align_err
    assert 'explain spacing (spacing.binary_operators)' in align_err

    brace_cfg = root / 'brace_explain.cstyle'
    brace_cfg.write_text('[braces]\ninsert_control_braces = true\n', encoding='utf-8')
    brace_res = run(root, '--check', '--explain', '--config', brace_cfg, '--stdin', '--language', 'cpp',
                    data=b'void f(bool a)\n{\n    if (a)\n        foo();\n}\n', expected=1)
    assert b'explain brace_insertion (braces.insert_control_braces)' in brace_res.stderr

    # Untraced / normal path invariance: formatting with and without --explain yields identical bytes.
    raw_wrap = b'void f(int a, int b, int c, int d){int x=1+2;}\n'
    no_exp = run(proj, '--stdin', '--language', 'cpp', data=raw_wrap).stdout
    with_exp = run(proj, '--stdin', '--language', 'cpp', '--explain', data=raw_wrap)
    assert no_exp == with_exp.stdout and b'explain ' in with_exp.stderr
