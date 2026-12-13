from pathlib import Path
import subprocess
import sys
import tempfile

cli = sys.argv[1]


def run_cstyle(source, config_text, lang='cpp', expected=0):
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
        cfg = Path(directory) / 'options.cstyle'
        cfg.write_text(config_text, encoding='utf-8')
        proc = subprocess.run(
            [cli, '--stdin', '--language', lang, '--config', str(cfg)],
            input=source, capture_output=True,
        )
        assert proc.returncode == expected, (proc.returncode, proc.stderr, proc.stdout)
        return proc.stdout


def converges(source, expected, config_text, lang='cpp'):
    out = run_cstyle(source, config_text, lang=lang)
    assert out == expected, (out, expected)
    assert run_cstyle(out, config_text, lang=lang) == expected


# Middle pointer & reference alignment
ptr_src = b'int *a(int*p,const int&r,int**pp){int * const q=p;return *q;}\n'
ptr_expected = (
    b'int * a(int * p, const int & r, int ** pp)\n'
    b'{\n'
    b'    int * const q = p;\n'
    b'    return *q;\n'
    b'}\n'
)
converges(
    ptr_src,
    ptr_expected,
    '[declarations]\npointer_alignment = middle\nreference_alignment = middle\n',
)

# Middle alignment paired with declaration alignment aligns at the declarator token
align_src = b'int* short_name;\nconst int* longer_name;\n'
align_expected = b'int  * short_name;\nconst int * longer_name;\n'
# Wait: check exact column alignment of '*' in both lines:
# 'int' (3) + 1 space -> col 4; 'const int' (9) + 1 space -> col 10 -> target col 10 => 'int       * short_name;'
align_expected = b'int       * short_name;\nconst int * longer_name;\n'
converges(
    align_src,
    align_expected,
    '[declarations]\npointer_alignment = middle\n[alignment]\ndeclarations = true\n',
)

# Fine-grained spacing options
spacing_src = (
    b'template<class T> struct Box{int data[4];};\n'
    b'[[nodiscard]] int f(int* p){int arr[]={1,2};Box<int> b={{1,2,3,4}};int x=(int)p[0];int y=!x;return y+arr[0];}\n'
)
spacing_cfg = (
    '[spacing]\n'
    'inside_brackets = true\n'
    'inside_angles = true\n'
    'inside_braced_initializers = true\n'
    'after_cast = true\n'
    'after_unary_operators = true\n'
    'after_template_keyword = false\n'
    'before_template_brackets = true\n'
)
spacing_expected = (
    b'template< class T >\n'
    b'struct Box\n'
    b'{\n'
    b'    int data[ 4 ];\n'
    b'};\n'
    b'[[nodiscard]] int f(int* p)\n'
    b'{\n'
    b'    int arr[] = { 1, 2 };\n'
    b'    Box < int > b = { { 1, 2, 3, 4 } };\n'
    b'    int x = (int) p[ 0 ];\n'
    b'    int y = ! x;\n'
    b'    return y + arr[ 0 ];\n'
    b'}\n'
)
converges(spacing_src, spacing_expected, spacing_cfg)

# Empty template <> stays <> even when inside_angles = true
empty_tpl = b'template<> struct Tag{};\n'
converges(empty_tpl, b'template<>\nstruct Tag\n{\n};\n', spacing_cfg)

# before_inheritance_colon = false (only affects inheritance colon, not range-for or ternary)
inh_src = b'struct Child:public Base{void f(int*a){for(int x:arr){int y=x?1:0;}}};\n'
inh_expected = (
    b'struct Child: public Base\n'
    b'{\n'
    b'    void f(int* a)\n'
    b'    {\n'
    b'        for (int x : arr)\n'
    b'        {\n'
    b'            int y = x ? 1 : 0;\n'
    b'        }\n'
    b'    }\n'
    b'};\n'
)
converges(inh_src, inh_expected, '[spacing]\nbefore_inheritance_colon = false\n')

# constructor_initializer_colon = before
ctor_src = b'struct Pair{int a;int b;Pair(int x,int y):a(x),b(y){}};\n'
ctor_cfg = (
    '[wrapping]\n'
    'constructor_initializers = always\n'
    'constructor_initializer_colon = before\n'
)
ctor_expected = (
    b'struct Pair\n'
    b'{\n'
    b'    int a;\n'
    b'    int b;\n'
    b'    Pair(int x, int y)\n'
    b'        : a(x),\n'
    b'        b(y)\n'
    b'    {\n'
    b'    }\n'
    b'};\n'
)
converges(ctor_src, ctor_expected, ctor_cfg)

# constructor_initializers = when_needed stays inline when it fits, wraps with colon before when over width
ctor_fit = b'struct Pair{Pair(int x):a(x){}};\n'
converges(
    ctor_fit,
    b'struct Pair\n{\n    Pair(int x) : a(x)\n    {\n    }\n};\n',
    '[wrapping]\nconstructor_initializers = when_needed\nconstructor_initializer_colon = before\n',
)

# Invalid enum values rejected
run_cstyle(ptr_src, '[declarations]\npointer_alignment = invalid\n', expected=2)
run_cstyle(ptr_src, '[wrapping]\nconstructor_initializer_colon = middle\n', expected=2)
run_cstyle(ptr_src, '[braces]\ninsert_control_braces = maybe\n', expected=2)

# Opt-in brace insertion for unbraced control statements
brace_cfg = '[braces]\ninsert_control_braces = true\n'
brace_src = (
    b'void demo(bool a, bool b)\n'
    b'{\n'
    b'    if (a)\n'
    b'        if (b)\n'
    b'            foo();\n'
    b'        else\n'
    b'            bar();\n'
    b'    else if (b)\n'
    b'        baz();\n'
    b'    else\n'
    b'        qux();\n'
    b'    for (int i = 0; i < 3; ++i)\n'
    b'        while (cond && check(items[i]))\n'
    b'            step();\n'
    b'    do\n'
    b'        tick();\n'
    b'    while (running());\n'
    b'    if constexpr (sizeof(int) > 1)\n'
    b'        items = {};\n'
    b'}\n'
)
brace_expected = (
    b'void demo(bool a, bool b)\n'
    b'{\n'
    b'    if (a)\n'
    b'    {\n'
    b'        if (b)\n'
    b'        {\n'
    b'            foo();\n'
    b'        }\n'
    b'        else\n'
    b'        {\n'
    b'            bar();\n'
    b'        }\n'
    b'    }\n'
    b'    else if (b)\n'
    b'    {\n'
    b'        baz();\n'
    b'    }\n'
    b'    else\n'
    b'    {\n'
    b'        qux();\n'
    b'    }\n'
    b'    for (int i = 0; i < 3; ++i)\n'
    b'    {\n'
    b'        while (cond && check(items[i]))\n'
    b'        {\n'
    b'            step();\n'
    b'        }\n'
    b'    }\n'
    b'    do\n'
    b'    {\n'
    b'        tick();\n'
    b'    } while (running());\n'
    b'    if constexpr (sizeof(int) > 1)\n'
    b'    {\n'
    b'        items = {};\n'
    b'    }\n'
    b'}\n'
)
converges(brace_src, brace_expected, brace_cfg)

# Brace insertion respects K&R attached braces, comments, cstyle:off, and directives
kr_brace_cfg = '[general]\nbased_on = kr\n[braces]\ninsert_control_braces = true\n'
converges(
    b'void g(bool a)\n{\n    if (a) // why\n        foo(); // done\n    else\n        bar();\n}\n',
    b'void g(bool a)\n{\n    if (a) // why\n    {\n        foo(); // done\n    }\n    else {\n        bar();\n    }\n}\n',
    kr_brace_cfg,
)
converges(
    b'void g(bool a)\n{\n    if (a)\n        foo();\n    else\n        bar();\n}\n',
    b'void g(bool a)\n{\n    if (a) {\n        foo();\n    } else {\n        bar();\n    }\n}\n',
    '[general]\nbased_on = kr\n[braces]\nelse = attach\ninsert_control_braces = true\n',
)
converges(
    b'void h(bool a)\n{\n// cstyle:off\n    if (a)\n        foo();\n// cstyle:on\n    if (a)\n#ifdef FLAG\n        foo();\n#else\n        bar();\n#endif\n}\n',
    b'void h(bool a)\n{\n// cstyle:off\n    if (a)\n        foo();\n// cstyle:on\n    if (a)\n#ifdef FLAG\n        foo();\n#else\n        bar();\n#endif\n}\n',
    brace_cfg,
)
