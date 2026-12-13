from pathlib import Path
import subprocess
import sys
import tempfile

cli = sys.argv[1]


def run(*args, data=None, expected=0):
    proc = subprocess.run([cli, *map(str, args)], input=data, capture_output=True)
    assert proc.returncode == expected, (args, proc.returncode, proc.stdout, proc.stderr)
    return proc


# Single line and inclusive range inside nested scope keep surrounding bytes untouched
nested = (
    b'void demo()\n'
    b'{\n'
    b'int a=1+2;\n'
    b'  int b=3+4;\n'
    b'int c=5+6;\n'
    b'}\n'
)
out_line3 = run('--stdin', '--language', 'cpp', '--lines', '3', data=nested).stdout
expected_line3 = (
    b'void demo()\n'
    b'{\n'
    b'    int a = 1 + 2;\n'
    b'  int b=3+4;\n'
    b'int c=5+6;\n'
    b'}\n'
)
assert out_line3 == expected_line3, out_line3
assert run('--stdin', '--language', 'cpp', '--lines', '3', data=out_line3).stdout == expected_line3

# Multiple disjoint --lines ranges
out_multi = run('--stdin', '--language', 'cpp', '--lines', '3', '--lines', '5', data=nested).stdout
expected_multi = (
    b'void demo()\n'
    b'{\n'
    b'    int a = 1 + 2;\n'
    b'  int b=3+4;\n'
    b'    int c = 5 + 6;\n'
    b'}\n'
)
assert out_multi == expected_multi, out_multi

# Out-of-file line range leaves input unchanged
assert run('--stdin', '--language', 'cpp', '--lines', '99:120', data=nested).stdout == nested

# --offset and --length (and 0-length cursor --offset)
offset = nested.index(b'b=3')
out_byte = run('--stdin', '--language', 'cpp', '--offset', str(offset), '--length', '3', data=nested).stdout
expected_line4 = (
    b'void demo()\n'
    b'{\n'
    b'int a=1+2;\n'
    b'    int b = 3 + 4;\n'
    b'int c=5+6;\n'
    b'}\n'
)
assert out_byte == expected_line4, out_byte
assert run('--stdin', '--language', 'cpp', '--offset', str(offset), data=nested).stdout == expected_line4

# Cross-boundary safety: attached brace style on line 2 must not rewrite line 1
cross = b'void f(int x)\n{\nreturn;\n}\n'
out_cross = run('--stdin', '--language', 'cpp', '--style', 'kr', '--lines', '2:3', data=cross).stdout
assert out_cross == b'void f(int x)\n{\n    return;\n}\n', out_cross

# Respects cstyle:off even when --lines includes the frozen lines
frozen = (
    b'// cstyle:off\n'
    b'int  x=1;\n'
    b'// cstyle:on\n'
    b'int y=2;\n'
)
out_frozen = run('--stdin', '--language', 'cpp', '--lines', '2:4', data=frozen).stdout
assert out_frozen == b'// cstyle:off\nint  x=1;\n// cstyle:on\nint y = 2;\n', out_frozen

with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
    cwd = Path(directory)
    cfg = cwd / 'range.cstyle'
    cfg.write_text(
        '[general]\nmax_line_length = 35\n'
        '[preprocessor]\nindent = after_hash\nindent_size = 2\n'
        '[comments]\nreflow = true\n',
        encoding='utf-8',
    )
    combo = (
        b'#if FOO\n'
        b'#ifdef BAR\n'
        b'#define A 1\n'
        b'// This out of range comment is way longer than thirty-five columns.\n'
        b'// This in range comment is way longer than thirty-five columns.\n'
        b'#endif\n'
        b'#endif\n'
    )
    out_combo = run('--stdin', '--language', 'cpp', '--config', cfg, '--lines', '3', '--lines', '5', data=combo).stdout
    assert b'\n#ifdef BAR\n#    define A 1\n' in out_combo
    assert b'// This out of range comment is way longer than thirty-five columns.\n' in out_combo
    assert b'// This in range comment is way\n// longer than thirty-five columns.\n' in out_combo

    cfg.write_text(
        '[general]\nmax_line_length = 32\n[comments]\nreflow = true\njoin_paragraphs = true\n',
        encoding='utf-8',
    )
    neighbor = b'// This neighboring line stays unchanged and too long.\n'
    selected = neighbor + b'// This selected line wraps into two lines.\n'
    result = run('--stdin', '--language', 'cpp', '--config', cfg, '--lines', '2', '--explain', data=selected)
    assert result.stdout == neighbor + b'// This selected line wraps into\n// two lines.\n'
    assert result.stderr.splitlines() == [b'<stdin>:2:1: explain comment_reflow (comments.join_paragraphs)']

    cfg.write_text('[braces]\ninsert_control_braces = true\n', encoding='utf-8')
    ranged_ctrl = (
        b'void demo(bool a)\n'
        b'{\n'
        b'    if (a)\n'
        b'        foo();\n'
        b'    else\n'
        b'        bar();\n'
        b'}\n'
    )
    out_then = run('--stdin', '--language', 'cpp', '--config', cfg, '--lines', '3:4', '--explain', data=ranged_ctrl)
    assert out_then.stdout == (
        b'void demo(bool a)\n'
        b'{\n'
        b'    if (a)\n'
        b'    {\n'
        b'        foo();\n'
        b'    }\n'
        b'    else\n'
        b'        bar();\n'
        b'}\n'
    ), out_then.stdout
    assert b'explain brace_insertion (braces.insert_control_braces)' in out_then.stderr
    # Selecting only the body line does not rewrite the out-of-range control header
    body_only = run('--stdin', '--language', 'cpp', '--config', cfg, '--lines', '4:4', data=ranged_ctrl).stdout
    assert body_only == ranged_ctrl, body_only

    target = cwd / 'sample.cpp'
    target.write_bytes(nested)
    run('--check', '--lines', '3:3', target, expected=1)
    diff_out = run('--diff', '--lines', '3:3', target, expected=1).stdout
    assert b'+    int a = 1 + 2;\n' in diff_out and b'-  int b=3+4;' not in diff_out and b'+  int b=3+4;' not in diff_out
    run('--in-place', '--lines', '3:3', target)
    assert target.read_bytes() == expected_line3
    run('--check', '--lines', '3:3', target, expected=0)

    # Error handling
    run('--stdin', '--language', 'cpp', '--lines', '0:2', data=nested, expected=2)
    run('--stdin', '--language', 'cpp', '--lines', '5:2', data=nested, expected=2)
    run('--stdin', '--language', 'cpp', '--length', '4', data=nested, expected=2)
    run('--lines', '1:2', '--recursive', cwd, expected=2)
    run('--lines', '1:2', '--generate-config', expected=2)
    oob = run('--stdin', '--language', 'cpp', '--offset', '9999', data=nested, expected=3)
    assert oob.stdout == nested
