import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

cli, cc, cxx, compiler_id, compiler_frontend, fixtures = sys.argv[1:]
fixtures = Path(fixtures)
msvc = compiler_id == 'MSVC' or compiler_frontend == 'MSVC'

EXPECTED_PRESETS = [
    'allman',
    'kr',
    'compact',
    'stroustrup',
    'gnu',
    'linux',
    'google',
    'llvm',
    'microsoft',
    'webkit',
    'jsf',
]


def run(args, *, cwd=None, data=None, expected=0):
    proc = subprocess.run(
        [str(a) for a in args],
        cwd=cwd,
        input=data,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    assert proc.returncode == expected, (args, proc.returncode, proc.stdout, proc.stderr)
    return proc


def compile_check(source: Path, language: str, out_dir: Path, tag: str):
    compiler = cxx if language == 'cpp' else cc
    standard = 'c++20' if language == 'cpp' else 'c17'
    if msvc:
        obj = out_dir / f'{tag}.obj'
        run([compiler, '/nologo', '/c', '/std:' + standard, str(source), '/Fo' + str(obj)])
    else:
        run([compiler, '-std=' + standard, '-pedantic-errors', '-fsyntax-only', str(source)])


listed = run([cli, '--list-styles']).stdout.decode('utf-8').splitlines()
assert listed == EXPECTED_PRESETS, listed

with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
    root = Path(directory)

    c_sample = root / 'matrix_c.c'
    c_sample.write_text(
        '#include <stddef.h>\n'
        '#define APPLY_TWICE(fn, val) ((fn)((fn)(val)))\n'
        'static int inc(int x) { return x + 1; }\n'
        'enum kind { K_ZERO = 0, K_ONE = 1 };\n'
        'struct pair { int* left; int* right; };\n'
        '/* Sample C17 prose comment with multiple words that exercises preset spacing and braces. */\n'
        '// cstyle:off\n'
        'int   kept_verbatim_c(  int a,int b ){return a+b;}\n'
        '// cstyle:on\n'
        'int dispatch(struct pair* p, int mode) {\n'
        '    int acc = 0;\n'
        '    switch (mode) {\n'
        '        case K_ZERO: acc = APPLY_TWICE(inc, 1); break;\n'
        '        default: acc = (p != NULL && p->left != NULL) ? *p->left : 0; break;\n'
        '    }\n'
        '    if (acc > 0) { return acc; } else { return -1; }\n'
        '}\n',
        encoding='utf-8',
        newline='\n',
    )

    cpp_sample = root / 'matrix_cpp.cpp'
    cpp_sample.write_text(
        '#include <vector>\n'
        '#include <algorithm>\n'
        '#include <string>\n'
        'namespace demo {\n'
        'template <typename T>\n'
        'struct Box {\n'
        '    T value;\n'
        '    Box() : value() {}\n'
        '    explicit Box(const T& v) : value(v) {}\n'
        '};\n'
        '// cstyle:off\n'
        'inline int  kept_verbatim_cpp( int x ){ return x*2; }\n'
        '// cstyle:on\n'
        'class Worker {\n'
        'public:\n'
        '    Worker() : first_(1), second_(2) {}\n'
        '    int run(const std::vector<int>& items) const {\n'
        '        auto lam = [](int a, int b) { return a + b; };\n'
        '        int sum = first_ + second_;\n'
        '        if (sum > 0) /* regression guard for paren + comment + unary operator */\n'
        '            sum = (sum) /* binary minus */ - 0;\n'
        '        else\n'
        '            sum = -sum;\n'
        '        for (int v : items) { if (v > 0) { sum = lam(sum, v); } else { sum -= v; } }\n'
        '        return sum;\n'
        '    }\n'
        'private:\n'
        '    int first_;\n'
        '    int second_;\n'
        '};\n'
        '}\n',
        encoding='utf-8',
        newline='\n',
    )

    compile_samples = [
        ('c', fixtures / 'coverage.c'),
        ('c', fixtures / 'declarators.c'),
        ('c', c_sample),
        ('cpp', fixtures / 'coverage.cpp'),
        ('cpp', cpp_sample),
    ]
    for idx, (lang, path) in enumerate(compile_samples):
        compile_check(path, lang, root, f'orig_{idx}')

    protected_c = b'// cstyle:off\nint   kept_verbatim_c(  int a,int b ){return a+b;}\n// cstyle:on'
    protected_cpp = b'// cstyle:off\ninline int  kept_verbatim_cpp( int x ){ return x*2; }\n// cstyle:on'

    refusal_cases = [
        ('c', fixtures / 'branch-refusal.c'),
        ('cpp', fixtures / 'linkage-refusal.cpp'),
        ('cpp', fixtures / 'macro-scope-refusal.cpp'),
    ]

    for style in EXPECTED_PRESETS:
        cfg = root / f'{style}.cstyle'
        cfg.write_text(f'[general]\nbased_on = {style}\n', encoding='utf-8', newline='\n')
        preset_dir = root / f'batch_{style}'
        preset_dir.mkdir()

        for idx, (lang, path) in enumerate(compile_samples):
            raw = path.read_bytes()
            p1 = run([cli, '--stdin', '--style', style, '--language', lang], data=raw)
            assert not p1.stderr, (style, path, p1.stderr)
            p2 = run([cli, '--stdin', '--style', style, '--language', lang], data=p1.stdout)
            assert not p2.stderr and p2.stdout == p1.stdout, (style, path, '2nd pass unstable')
            p_cfg = run([cli, '--stdin', '--strict', '--config', cfg, '--language', lang], data=raw)
            assert p_cfg.stdout == p1.stdout, (style, path, 'based_on mismatch')

            if path == c_sample:
                assert protected_c in p1.stdout, (style, 'cstyle:off altered in C')
            if path == cpp_sample:
                assert protected_cpp in p1.stdout, (style, 'cstyle:off altered in C++')

            out_file = preset_dir / f'sample_{idx}.{lang}'
            out_file.write_bytes(p1.stdout)
            compile_check(out_file, lang, root, f'{style}_{idx}')

        for lang, rpath in refusal_cases:
            raw = rpath.read_bytes()
            ref = run([cli, '--stdin', '--style', style, '--language', lang], data=raw, expected=3)
            assert ref.stdout == raw, (style, rpath, 'refusal mutated stdout')
            assert ref.stderr.strip(), (style, rpath, 'refusal missing diagnostic')

        # Copy one refusal + compiled outputs and verify --jobs 1 vs --jobs 4 parity per preset.
        shutil.copyfile(fixtures / 'branch-refusal.c', preset_dir / 'refused.c')
        j1 = run([cli, '--check', '--style', style, '--report=json', '--jobs', '1', '--recursive', preset_dir],
                 expected=3)
        j4 = run([cli, '--check', '--style', style, '--report=json', '--jobs', '4', '--recursive', preset_dir],
                 expected=3)
        d1 = json.loads(j1.stdout.decode('utf-8'))
        d4 = json.loads(j4.stdout.decode('utf-8'))
        d1['totals']['elapsed_ms'] = 0
        d4['totals']['elapsed_ms'] = 0
        assert d1 == d4, (style, 'serial vs --jobs 4 mismatch')
        assert d1['totals']['clean'] == len(compile_samples) and d1['totals']['refused'] == 1
