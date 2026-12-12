from pathlib import Path
import re
import subprocess
import sys
import tempfile

cli, cc, compiler_id, compiler_frontend, fixtures = sys.argv[1:]
fixtures = Path(fixtures)
msvc = compiler_id == 'MSVC' or compiler_frontend == 'MSVC'


def run_cstyle(source, config_text, lang='c', expected=0):
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
        cfg = Path(directory) / 'pp.cstyle'
        cfg.write_text(config_text, encoding='utf-8')
        proc = subprocess.run(
            [cli, '--stdin', '--language', lang, '--config', str(cfg)],
            input=source, capture_output=True,
        )
        assert proc.returncode == expected, (proc.returncode, proc.stderr, proc.stdout)
        return proc.stdout


def preprocess_tokens(source, flags):
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
        src = Path(directory) / 'sample.c'
        src.write_bytes(source)
        defines = [('/D' if msvc else '-D') + flag for flag in flags]
        options = ['/nologo', '/EP', '/std:c17'] if msvc else ['-E', '-P', '-std=c17']
        out = subprocess.check_output([cc, *options, *defines, str(src)])
        return re.findall(rb'"(?:\\.|[^"\\])*"|[A-Za-z_][A-Za-z_0-9]*|\d+|\S', out)


sample = (
    b'#if FOO\n'
    b'  #ifdef BAR\n'
    b'#define VAL 1\n'
    b'#else\n'
    b'    #define VAL 2\n'
    b'#endif\n'
    b'#endif\n'
    b'void f(void)\n'
    b'{\n'
    b'#if BAZ\n'
    b'int x = 1;\n'
    b'#endif\n'
    b'}\n'
)

assert run_cstyle(sample, '[preprocessor]\nindent = preserve\n') == sample

expected_none = (
    b'#if FOO\n'
    b'#ifdef BAR\n'
    b'#define VAL 1\n'
    b'#else\n'
    b'#define VAL 2\n'
    b'#endif\n'
    b'#endif\n'
    b'void f(void)\n'
    b'{\n'
    b'#if BAZ\n'
    b'    int x = 1;\n'
    b'#endif\n'
    b'}\n'
)
out_none = run_cstyle(sample, '[preprocessor]\nindent = none\n')
assert out_none == expected_none, out_none
assert run_cstyle(out_none, '[preprocessor]\nindent = none\n') == expected_none

expected_after = (
    b'#if FOO\n'
    b'#  ifdef BAR\n'
    b'#    define VAL 1\n'
    b'#  else\n'
    b'#    define VAL 2\n'
    b'#  endif\n'
    b'#endif\n'
    b'void f(void)\n'
    b'{\n'
    b'#if BAZ\n'
    b'    int x = 1;\n'
    b'#endif\n'
    b'}\n'
)
out_after = run_cstyle(sample, '[preprocessor]\nindent = after_hash\nindent_size = 2\n')
assert out_after == expected_after, out_after
assert run_cstyle(out_after, '[preprocessor]\nindent = after_hash\nindent_size = 2\n') == expected_after

expected_before = (
    b'#if FOO\n'
    b'  #ifdef BAR\n'
    b'    #define VAL 1\n'
    b'  #else\n'
    b'    #define VAL 2\n'
    b'  #endif\n'
    b'#endif\n'
    b'void f(void)\n'
    b'{\n'
    b'#if BAZ\n'
    b'    int x = 1;\n'
    b'#endif\n'
    b'}\n'
)
out_before = run_cstyle(sample, '[preprocessor]\nindent = before_hash\nindent_size = 2\n')
assert out_before == expected_before, out_before
assert run_cstyle(out_before, '[preprocessor]\nindent = before_hash\nindent_size = 2\n') == expected_before

expected_code = (
    b'#if FOO\n'
    b'#ifdef BAR\n'
    b'#define VAL 1\n'
    b'#else\n'
    b'#define VAL 2\n'
    b'#endif\n'
    b'#endif\n'
    b'void f(void)\n'
    b'{\n'
    b'    #if BAZ\n'
    b'    int x = 1;\n'
    b'    #endif\n'
    b'}\n'
)
out_code = run_cstyle(sample, '[preprocessor]\nindent = code\n')
assert out_code == expected_code, out_code
assert run_cstyle(out_code, '[preprocessor]\nindent = code\n') == expected_code

# BOM + leading directive + frozen exclusion region + multiline macro continuation
bom_and_frozen = (
    b'\xef\xbb\xbf  #if A\n'
    b'#define MUL(x) \\\n'
    b'    ((x) * 2)\n'
    b'// cstyle:off\n'
    b'   #define   KEPT   42\n'
    b'// cstyle:on\n'
    b'#endif\n'
)
bom_out = run_cstyle(bom_and_frozen, '[preprocessor]\nindent = after_hash\nindent_size = 3\n')
assert bom_out.startswith(b'\xef\xbb\xbf#if A\n#   define MUL(x) \\\n    ((x) * 2)\n')
assert b'// cstyle:off\n   #define   KEPT   42\n// cstyle:on\n' in bom_out
assert run_cstyle(bom_out, '[preprocessor]\nindent = after_hash\nindent_size = 3\n') == bom_out

# CRLF + tabs in code mode
crlf_tabs = run_cstyle(
    b'void g(void)\r\n{\r\n#if X\r\nint y = 0;\r\n#endif\r\n}\r\n',
    '[general]\nuse_tabs = true\nline_endings = crlf\n[preprocessor]\nindent = code\n',
)
assert crlf_tabs == b'void g(void)\r\n{\r\n\t#if X\r\n\tint y = 0;\r\n\t#endif\r\n}\r\n', crlf_tabs

# Preprocessing equivalence on conditional.c across all modes
cond = (fixtures / 'conditional.c').read_bytes()
for mode in ('preserve', 'none', 'after_hash', 'before_hash', 'code'):
    formatted = run_cstyle(cond, f'[preprocessor]\nindent = {mode}\nindent_size = 2\n', lang='c')
    assert run_cstyle(formatted, f'[preprocessor]\nindent = {mode}\nindent_size = 2\n', lang='c') == formatted
    for flags in [('FEATURE=1', 'OTHER=0'), ('FEATURE=0', 'OTHER=1'), ('FEATURE=0', 'OTHER=0')]:
        assert preprocess_tokens(cond, flags) == preprocess_tokens(formatted, flags), (mode, flags)

# Invalid settings rejected
run_cstyle(sample, '[preprocessor]\nindent = magic\n', expected=2)
run_cstyle(sample, '[preprocessor]\nindent_size = 0\n', expected=2)
run_cstyle(sample, '[preprocessor]\nindent_size = 17\n', expected=2)
