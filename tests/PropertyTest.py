import hashlib
from pathlib import Path
import random
import re
import subprocess
import sys
import tempfile

cli, cc, cxx, compiler_id, compiler_frontend, fixtures = sys.argv[1:]
fixtures = Path(fixtures)
msvc = compiler_id == 'MSVC' or compiler_frontend == 'MSVC'

SEED = 20261213
rng = random.Random(SEED)

PRESETS = [
    'allman', 'kr', 'compact', 'stroustrup', 'gnu', 'linux',
    'google', 'llvm', 'microsoft', 'webkit', 'jsf',
]


def run(args, *, cwd=None, data=None, expected=0):
    proc = subprocess.run(
        [str(a) for a in args],
        cwd=cwd,
        input=data,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    assert proc.returncode == expected, (
        f'seed={SEED}', args, proc.returncode, proc.stdout[:300], proc.stderr[:300]
    )
    return proc


def compile_check(source: Path, language: str, out_dir: Path, tag: str):
    compiler = cxx if language == 'cpp' else cc
    standard = 'c++20' if language == 'cpp' else 'c17'
    if msvc:
        obj = out_dir / f'{tag}.obj'
        run([compiler, '/nologo', '/c', '/std:' + standard, str(source), '/Fo' + str(obj)])
    else:
        run([compiler, '-std=' + standard, '-pedantic-errors', '-fsyntax-only', str(source)])


def random_valid_config(index: int) -> str:
    use_base = rng.choice([True, False])
    lines = ['[general]']
    if use_base:
        lines.append(f'based_on = {rng.choice(PRESETS)}')
    indent = rng.choice([2, 3, 4])
    lines += [
        f'indent_size = {indent}',
        f'max_line_length = {rng.choice([45, 72, 100, 120])}',
        f'use_tabs = {rng.choice(["true", "false"])}',
        f'line_endings = {rng.choice(["lf", "crlf"])}',
        'final_newline = true',
        '[braces]',
        f'functions = {rng.choice(["break", "attach"])}',
        f'types = {rng.choice(["break", "attach"])}',
        f'control_blocks = {rng.choice(["break", "attach"])}',
        f'else = {rng.choice(["own_line", "attach"])}',
        f'catch = {rng.choice(["own_line", "attach"])}',
        f'compact_single_statement_functions = {rng.choice(["true", "false"])}',
        f'compact_empty_lambdas = {rng.choice(["true", "false"])}',
        '[indentation]',
        f'continuation = {rng.choice([2, 4, indent])}',
        f'namespaces = {rng.choice(["true", "false"])}',
        f'access_modifiers = {rng.choice(["true", "false"])}',
        '[wrapping]',
        f'function_parameters = {rng.choice(["legacy", "when_needed", "always"])}',
        f'call_arguments = {rng.choice(["legacy", "when_needed", "always"])}',
        f'constructor_initializers = {rng.choice(["legacy", "when_needed", "always"])}',
        f'constructor_initializer_colon = {rng.choice(["after", "before"])}',
        f'base_classes = {rng.choice(["legacy", "when_needed", "always"])}',
        f'closing_delimiters = {rng.choice(["own_line", "attach"])}',
        f'boolean_operators = {rng.choice(["legacy", "when_needed", "always"])}',
        f'ternary_operators = {rng.choice(["legacy", "when_needed", "always"])}',
        f'call_chains = {rng.choice(["legacy", "when_needed", "always"])}',
        '[declarations]',
        f'pointer_alignment = {rng.choice(["type", "name", "middle"])}',
        f'reference_alignment = {rng.choice(["type", "name", "middle"])}',
        '[spacing]',
        f'inside_brackets = {rng.choice(["true", "false"])}',
        f'inside_angles = {rng.choice(["true", "false"])}',
        f'inside_braced_initializers = {rng.choice(["true", "false"])}',
        f'after_cast = {rng.choice(["true", "false"])}',
        f'after_unary_operators = {rng.choice(["true", "false"])}',
        f'after_template_keyword = {rng.choice(["true", "false"])}',
        f'before_template_brackets = {rng.choice(["true", "false"])}',
        f'before_inheritance_colon = {rng.choice(["true", "false"])}',
        '[alignment]',
        f'assignments = {rng.choice(["true", "false"])}',
        f'declarations = {rng.choice(["true", "false"])}',
        f'trailing_comments = {rng.choice(["true", "false"])}',
        '[preprocessor]',
        f'indent = {rng.choice(["preserve", "none", "after_hash", "before_hash", "code"])}',
        f'indent_size = {rng.choice([1, 2, 4])}',
        '[comments]',
        f'reflow = {rng.choice(["true", "false"])}',
        f'join_paragraphs = {rng.choice(["true", "false"])}',
        '[includes]',
        f'sort = {rng.choice(["preserve", "blocks"])}',
        f'group_angled = {rng.choice(["true", "false"])}',
    ]
    return '\n'.join(lines) + '\n'


def normalize_eol(text: str) -> str:
    return text.replace('\r\n', '\n')


with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
    root = Path(directory)

    c_src = (
        '#include <stdlib.h>\n'
        '#include <stddef.h>\n'
        '#define PICK(x, y) ((x) > (y) ? (x) : (y))\n'
        '// cstyle:off\n'
        'int   untouched_c(  int a,int b ){return a+b;}\n'
        '// cstyle:on\n'
        '/* Multi word explanatory comment that prose reflow can wrap cleanly at column limits. */\n'
        '#if 1\n'
        '#define INNER_VAL 42\n'
        '#else\n'
        '#define INNER_VAL 0\n'
        '#endif\n'
        'int compute(int alpha, int beta, int gamma) {\n'
        '    int table[3] = {1, 2, 3};\n'
        '    int* ptr = &table[0];\n'
        '    int  first = PICK(alpha, beta);\n'
        '    int  second_val = (int)gamma + INNER_VAL;\n'
        '    if (first > 0 && second_val >= 0) { return *ptr + first; } else { return -second_val; }\n'
        '}\n'
    )
    cpp_src = (
        '#include <vector>\n'
        '#include <algorithm>\n'
        '#include <string>\n'
        '// cstyle:off\n'
        'inline int  untouched_cpp( int v ){ return v+1; }\n'
        '// cstyle:on\n'
        'namespace prop {\n'
        'struct BaseA { int a = 1; };\n'
        'struct BaseB { int b = 2; };\n'
        'template <typename T>\n'
        'struct Holder : BaseA, BaseB {\n'
        '    T value;\n'
        '    Holder() : BaseA(), BaseB(), value() {}\n'
        '};\n'
        'int combine(const std::vector<int>& xs, int flag) {\n'
        '    auto fn = [](int x, int y) { return x + y; };\n'
        '    Holder<int> box;\n'
        '    int acc = box.a + box.b;\n'
        '    for (int v : xs) { if (flag > 0 && v > 0) { acc = fn(acc, v); } else { acc -= v; } }\n'
        '    return acc;\n'
        '}\n'
        '}\n'
    )

    c_file = root / 'orig.c'
    cpp_file = root / 'orig.cpp'
    c_file.write_text(c_src, encoding='utf-8', newline='\n')
    cpp_file.write_text(cpp_src, encoding='utf-8', newline='\n')
    compile_check(c_file, 'c', root, 'orig_c')
    compile_check(cpp_file, 'cpp', root, 'orig_cpp')

    c_off_marker = b'// cstyle:off\nint   untouched_c(  int a,int b ){return a+b;}\n// cstyle:on'
    cpp_off_marker = b'// cstyle:off\ninline int  untouched_cpp( int v ){ return v+1; }\n// cstyle:on'
    refusals = [
        ('c', fixtures / 'branch-refusal.c'),
        ('cpp', fixtures / 'linkage-refusal.cpp'),
    ]

    # 1. Randomized valid configs: determinism, 2nd-pass stability, protected regions, refusals, compiles.
    for i in range(24):
        cfg = root / f'valid_{i}.cstyle'
        cfg.write_text(random_valid_config(i), encoding='utf-8', newline='\n')
        for lang, raw_text, off_bytes in [
            ('c', c_src, c_off_marker),
            ('cpp', cpp_src, cpp_off_marker),
        ]:
            raw = raw_text.encode('utf-8')
            p1 = run([cli, '--stdin', '--strict', '--config', cfg, '--language', lang], data=raw)
            p1_again = run([cli, '--stdin', '--strict', '--config', cfg, '--language', lang], data=raw)
            assert p1.stdout == p1_again.stdout, f'seed={SEED} cfg={i} non-deterministic'
            p2 = run([cli, '--stdin', '--strict', '--config', cfg, '--language', lang], data=p1.stdout)
            assert p2.stdout == p1.stdout and not p2.stderr, f'seed={SEED} cfg={i} unstable 2nd pass'
            # Ignore CRLF vs LF inside cstyle:off? Protected block keeps exact original line endings too!
            assert off_bytes in p1.stdout, f'seed={SEED} cfg={i} mutated cstyle:off'
            # Preserve exact include multiset.
            orig_inc = sorted(l.strip() for l in normalize_eol(raw_text).splitlines() if l.strip().startswith('#include'))
            out_inc = sorted(l.strip() for l in normalize_eol(p1.stdout.decode('utf-8')).splitlines()
                             if l.strip().startswith('#include'))
            assert orig_inc == out_inc, f'seed={SEED} cfg={i} include multiset mismatch'
            if i < 8:
                out_src = root / f'compiled_{i}.{lang}'
                out_src.write_bytes(p1.stdout)
                compile_check(out_src, lang, root, f'prop_{i}_{lang}')

        # Refusal invariance under arbitrary valid config.
        lang_r, rpath = refusals[i % len(refusals)]
        rbytes = rpath.read_bytes()
        ref = run([cli, '--stdin', '--strict', '--config', cfg, '--language', lang_r], data=rbytes, expected=3)
        assert ref.stdout == rbytes, f'seed={SEED} cfg={i} refusal modified bytes'

    # 2. Randomized line-range and byte-range containment + explain byte invariance.
    multi_line = '\n'.join([
        'int  alpha(  int x ){return x+1;}',
        'int  beta( int y ){',
        '  return y*2;',
        '}',
        'int  gamma( int z ){return z+3;}',
        'int  delta( int w ){return w-4;}',
        '',
    ])
    orig_lines = multi_line.splitlines(keepends=True)
    for i in range(15):
        cfg = root / f'range_{i}.cstyle'
        cfg.write_text(random_valid_config(i), encoding='utf-8', newline='\n')
        start = rng.randint(1, len(orig_lines))
        end = rng.randint(start, len(orig_lines))
        raw = multi_line.encode('utf-8')
        p_norm = run([cli, '--stdin', '--strict', '--config', cfg, '--language', 'cpp',
                      '--lines', f'{start}:{end}'], data=raw)
        p_exp = run([cli, '--stdin', '--strict', '--config', cfg, '--language', 'cpp',
                     '--lines', f'{start}:{end}', '--explain'], data=raw)
        assert p_norm.stdout == p_exp.stdout, f'seed={SEED} range={i} --explain changed output'
        out_lines = p_norm.stdout.decode('utf-8').splitlines(keepends=True)
        # Lines strictly before start and strictly after total formatted delta remain verbatim if unshifted
        # Check prefix lines 1..(start-1) exact equality!
        assert ''.join(out_lines[:start - 1]) == ''.join(orig_lines[:start - 1]), (
            f'seed={SEED} range={start}:{end} altered prefix lines'
        )
        # Check trailing lines past last untouched line match original tail from bottom!
        tail_count = len(orig_lines) - end
        if tail_count > 0:
            assert ''.join(out_lines[-tail_count:]) == ''.join(orig_lines[-tail_count:]), (
                f'seed={SEED} range={start}:{end} altered suffix lines'
            )

    # 3. Randomized invalid/mutated configs: always exit 2, never modify files.
    mutations = [
        '[general]\nbased_on = unknown_style_xyz\n',
        '[general]\nunknown_key_prop = 1\n',
        '[general]\nindent_size = not_a_number\n',
        '[general]\nindent_size = 0\n',
        '[general]\nindent_size = 2\nindent_size = 4\n',
        '[general]\nindent_size = 2\n[general]\ncontinuation = 4\n',
        '[braces]\nfunctions = invalid_brace_mode\n',
        '[wrapping]\nfunction_parameters = maybe\n',
        '[includes]\nsort = invalid_sort\n',
        '[preprocessor]\nindent = floating\n',
        '[declarations]\npointer_alignment = outer\n',
        'missing_section_header = 1\n',
        '[unclosed_section\nindent_size = 2\n',
        '[unknown_section]\nfoo = bar\n',
        '[general]\nuse_tabs = perhaps\n',
    ]
    target = root / 'protected_target.cpp'
    target.write_bytes(b'int   dirty( int x ){return x;}\n')
    target_hash = hashlib.sha256(target.read_bytes()).hexdigest()
    for i in range(20):
        bad_cfg = root / f'bad_{i}.cstyle'
        base_mut = mutations[i % len(mutations)]
        if i >= len(mutations):
            base_mut = random_valid_config(i) + '\n[bad_extra]\njunk = 1\n'
        bad_cfg.write_text(base_mut, encoding='utf-8', newline='\n')
        res_in = run([cli, '--in-place', '--config', bad_cfg, target], expected=2)
        assert res_in.stderr.strip(), f'seed={SEED} bad={i} empty stderr'
        res_ck = run([cli, '--check', '--config', bad_cfg, target], expected=2)
        assert res_ck.stderr.strip(), f'seed={SEED} bad={i} empty check stderr'
        assert hashlib.sha256(target.read_bytes()).hexdigest() == target_hash
