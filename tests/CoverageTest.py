from pathlib import Path
import subprocess
import sys
import tempfile

cli, cc, cxx, compiler_id, compiler_frontend, fixtures = sys.argv[1:]
fixtures = Path(fixtures)
msvc = compiler_id == 'MSVC' or compiler_frontend == 'MSVC'


def checked(args, **kwargs):
    return subprocess.run(args, capture_output=True, check=True, **kwargs).stdout


def format_source(path, language):
    return checked([cli, '--stdin', '--language', language], input=path.read_bytes(), cwd=fixtures)


def compile_source(compiler, standard, source, target):
    if msvc:
        return checked([compiler, '/nologo', '/c', '/std:' + standard,
                        str(source), '/Fo' + str(target)])
    return checked([compiler, '-std=' + standard, '-pedantic-errors', '-fsyntax-only', str(source)])


def preprocess(source, flags, language='c'):
    defines = [('/D' if msvc else '-D') + flag for flag in flags]
    standard = 'c++20' if language == 'cpp' else 'c17'
    compiler = cxx if language == 'cpp' else cc
    options = ['/nologo', '/EP', '/std:' + standard] if msvc else ['-E', '-P', '-std=' + standard]
    data = checked([compiler, *options, *defines, str(source)])
    # Token spacing may differ between preprocessor output modes. Preserve every string
    # literal when comparing and split other tokens independently of physical lines.
    import re
    return re.findall(rb'"(?:\\.|[^"\\])*"|[A-Za-z_][A-Za-z_0-9]*|\d+|\S', data)


with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
    for filename, lang, compiler, standard in [
        ('coverage.c', 'c', cc, 'c17'),
        ('coverage.cpp', 'cpp', cxx, 'c++20'),
        ('declarators.c', 'c', cc, 'c17'),
        ('dependent.cpp', 'cpp', cxx, 'c++20'),
        ('conditional.c', 'c', cc, 'c17'),
    ]:
        original = fixtures / filename
        formatted = Path(directory) / filename
        output = format_source(original, lang)
        assert output != original.read_bytes(), filename
        formatted.write_bytes(output)
        assert format_source(formatted, lang) == output, output
        compile_source(compiler, standard, original, Path(directory) / 'original.obj')
        compile_source(compiler, standard, formatted, Path(directory) / 'formatted.obj')
        if filename == 'coverage.c':
            assert b'*(Integer*)ptr' in output
        if filename == 'conditional.c':
            for flags in [('FEATURE=1', 'OTHER=0'), ('FEATURE=0', 'OTHER=1'),
                          ('FEATURE=0', 'OTHER=0')]:
                assert preprocess(original, flags) == preprocess(formatted, flags), flags
            assert b'STRINGIFY(1+  2)' in output
            assert b'#define SCALE(x) \\\n    ((x) + 1)' in output

    header = fixtures / 'linkage.h'
    for lang, suffix, compiler, standard in [('c', '.c', cc, 'c17'), ('cpp', '.cpp', cxx, 'c++20')]:
        original = Path(directory) / ('original' + suffix)
        formatted = Path(directory) / ('formatted' + suffix)
        original.write_bytes(header.read_bytes())
        output = format_source(original, lang)
        assert b'return value + value;' in output
        assert b'#ifdef __cplusplus\nextern "C" {\n#endif' in output
        formatted.write_bytes(output)
        assert format_source(formatted, lang) == output
        compile_source(compiler, standard, original, Path(directory) / 'original.obj')
        compile_source(compiler, standard, formatted, Path(directory) / 'formatted.obj')
        assert preprocess(original, [], lang) == preprocess(formatted, [], lang)

    refusals = [
        ('branch-refusal.c', 'c', b'incompatible scope'),
        ('linkage-refusal.cpp', 'cpp', b'unclassified opening brace'),
        ('macro-scope-refusal.cpp', 'cpp', b'unclosed delimiter'),
    ]
    for name, lang, message in refusals:
        source = (fixtures / name).read_bytes()
        run = subprocess.run([cli, '--stdin', '--language', lang], input=source, capture_output=True)
        assert run.returncode == 3 and run.stdout == source and message in run.stderr, run.stderr

    throw_spec = b'struct Legacy{bool operator!=(const Legacy&)const throw(){return false;}};\n'
    formatted_throw = checked([cli, '--stdin', '--language', 'cpp'], input=throw_spec)
    assert b'const throw ()' in formatted_throw
    assert checked([cli, '--stdin', '--language', 'cpp'], input=formatted_throw) == formatted_throw

    paired_macros = (
        b'#ifndef GUARD_H\n'
        b'#define GUARD_H\n'
        b'#include_next <stdlib.h>\n'
        b'DEMO_BEGIN_NAMESPACE\n'
        b'template<typename T, typename U> using AliasRef = U&&;\n'
        b'template<typename T> void choose(T,\n'
        b'#if defined(USE_RVALUE)\n'
        b'    T&&);\n'
        b'#else\n'
        b'    T&);\n'
        b'#endif\n'
        b'#define DECLARE_OP(OP) bool operator OP(int) const;\n'
        b'#define DEFINE_HELPER(NAME) void NAME() {}\n'
        b'struct S {\n'
        b'    DECLARE_OP(<)\n'
        b'    DEFINE_HELPER(run)\n'
        b'};\n'
        b'void pick(int a,\n'
        b'#if defined(COND_A)\n'
        b'    int b)\n'
        b'#else\n'
        b'    long b)\n'
        b'#endif\n'
        b'{\n'
        b'}\n'
        b'#undef DEFINE_HELPER\n'
        b'#undef DECLARE_OP\n'
        b'bool checked = true && [&]() { return true; }();\n'
        b'#define EMIT_FN(NAME) inline void NAME() {}\n'
        b'namespace wrap {\n'
        b'WRAP_BEGIN_VERSION\n'
        b'EMIT_FN(helper)\n'
        b'WRAP_END_VERSION\n'
        b'}\n'
        b'DEMO_END_NAMESPACE\n'
        b'#endif\n'
    )
    formatted_macros = checked([cli, '--stdin', '--language', 'cpp'], input=paired_macros)
    assert b'DEMO_BEGIN_NAMESPACE\n' in formatted_macros and b'DEMO_END_NAMESPACE\n' in formatted_macros
    assert b'WRAP_BEGIN_VERSION\n' in formatted_macros and b'WRAP_END_VERSION\n' in formatted_macros
    assert b'#include_next <stdlib.h>\n' in formatted_macros
    assert checked([cli, '--stdin', '--language', 'cpp'], input=formatted_macros) == formatted_macros
