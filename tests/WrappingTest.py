from pathlib import Path
import subprocess
import sys
import tempfile

cli = sys.argv[1]


with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
    config = Path(directory) / 'wrapping.cstyle'

    def layout(source, width, extra='', lang='cpp'):
        config.write_text(f'[general]\nmax_line_length = {width}\n{extra}')
        return subprocess.run([cli, '--stdin', '--language', lang, '--config', str(config)],
                              input=source, capture_output=True, check=True).stdout

    def converges(inputs, expected, width, extra='', lang='cpp'):
        for source in [*inputs, expected]:
            formatted = layout(source, width, extra, lang)
            assert formatted == expected, (source, formatted, expected)

    inputs = [b'int sample(int first,int second){return first;}',
              b'int sample(\n int first,\n int second\n)\n{\n return first;\n}']
    flat = b'int sample(int first, int second)\n{\n    return first;\n}\n'
    width = len(flat.splitlines()[0])
    converges(inputs, flat, width)
    converges(inputs, flat, width + 1)
    wrapped = b'int sample(\n    int first,\n    int second\n)\n{\n    return first;\n}\n'
    converges(inputs, wrapped, width - 1)
    nested = (b'int f()\n{\n    return function(\n        first,\n'
              b'        nested(\n            alpha,\n            second\n        ),\n'
              b'        other\n    );\n}\n')
    converges([b'int f(){return function(first,nested(alpha,second),other);}',
               b'int f(){return function(first,\n nested(alpha,second),\n other); }'], nested, 24)
    literal = b'"abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"'
    unchanged_token = b'int f()\n{\n    return use(\n        ' + literal + b'\n    );\n}\n'
    converges([b'int f(){return use(' + literal + b');}'], unchanged_token, 26)
    comment_source = b'int f(){return use(one, /* note */two,\nthree);}'
    comment_flat = b'int f()\n{\n    return use(one, /* note */ two, three);\n}\n'
    converges([comment_source, b'int f(){ return use(one, /* note */ two,three); }'],
              comment_flat, 45)
    expressions = [b'int f(){return first+second+third+fourth;}',
                   b'int f(){return first\n+second+third\n+fourth;}']
    formatted = layout(expressions[0], 28)
    assert b'\n        +' in formatted and all(len(line) <= 28 for line in formatted.splitlines())
    converges(expressions, formatted, 28)
    adjacent = b'struct A{int member;}; struct B{int member;}; int f(){return 1;} int g(){return 2;}'
    vertical = (b'struct A\n{\n    int member;\n};\n\nstruct B\n{\n    int member;\n};\n'
                b'int f()\n{\n    return 1;\n}\n\nint g()\n{\n    return 2;\n}\n')
    converges([adjacent], vertical, 120)
    converges([adjacent], vertical.replace(b'\n\n', b'\n'), 120,
              '[blank_lines]\nmax_consecutive = 0\n')
    switches = b'int f(int x){switch(x){case 1:return 2;default:return 3;}}'
    expected = (b'int f(int x)\n{\n    switch (x)\n    {\n    case 1:\n'
                b'    return 2;\n    default:\n    return 3;\n    }\n}\n')
    converges([switches], expected, 120, '[indentation]\nswitch_cases = false\ncase_contents = false\n')

    compact = b'int f(int a,int *p){return a + +a - -a / *p + 0xe + a++ + 1;}'
    token_safe = b'int f(int a, int* p)\n{\n    return a+ +a- -a/ *p+0xe +a+++1;\n}\n'
    converges([compact], token_safe, 120, '[spacing]\naround_binary_operators = false\n')
    uniform = b'int f(int x){if(x)\nreturn 1;else return 3;}'
    readable = b'int f(int x)\n{\n    if (x)\n        return 1;\n    else\n        return 3;\n}\n'
    converges([uniform, b'int f(int x){if(x) return 1;else\n return 3;}'], readable, 120)
    initializer = b'int values[]={1,2,3,4,5,6,7,8};'
    expected = (b'int values[] = {\n    1,\n    2,\n    3,\n    4,\n    5,\n    6,\n'
                b'    7,\n    8\n};\n')
    converges([initializer], expected, 20)

    base = b'int f(int x){if(x){return x;}return 0;}'
    compact_blocks = b'int f(int x) {\n\tif (x) {\n\t\treturn x;\n\t}\n\treturn 0;\n}'
    converges([base], compact_blocks.replace(b'\n', b'\r\n'), 120,
              'use_tabs = true\nline_endings = crlf\nfinal_newline = false\n'
              '[braces]\nfunctions = attach\ncontrol_blocks = attach\n')
    labels = b'namespace N{class C{public:int member;};}'
    layout_labels = b'namespace N {\n    class C {\n        public:\n        int member;\n    };\n}\n'
    converges([labels], layout_labels, 120, '[braces]\nnamespaces = attach\ntypes = attach\n'
              '[indentation]\nnamespaces = true\naccess_modifiers = true\n')
    attached = b'int f(){auto w=[](){return 1;};int a[]={1,2};return w();}'
    alternate_braces = (b'int f()\n{\n    auto w = []()\n    {\n        return 1;\n    };\n'
                        b'    int a[] =\n    {1, 2};\n    return w();\n}\n')
    converges([attached], alternate_braces, 120, '[braces]\nlambdas = break\ninitializers = break\n')
    params = b'int f(int *p,int &r){if(r){return *p;}return get(r,2);}'
    alternate_spacing = (b'int f ( int *p,int &r )\n{\n    if( r )\n    {\n        return *p;\n    }\n'
                         b'    return get ( r,2 );\n}\n')
    converges([params], alternate_spacing, 120,
              '[spacing]\nafter_comma = false\nbefore_control_parentheses = false\n'
              'before_function_parentheses = true\ninside_parentheses = true\n'
              '[declarations]\npointer_alignment = name\nreference_alignment = name\n')
    converges(inputs, wrapped.replace(b'\n    int', b'\n  int'), width - 1,
              '[indentation]\ncontinuation = 2\n')
    converges([adjacent], vertical.replace(b'\n\n', b'\n'), 120,
              '[blank_lines]\nbetween_functions = 0\nbetween_types = 0\n')

    declarations = ('[wrapping]\ntemplate_parameters = always\ntemplate_arguments = when_needed\n'
                    'function_parameters = always\ncall_arguments = when_needed\n')
    combined = b'template<class T,class U> Pair<T,U> combine(T first,U second){return make_pair(first,second);}'
    combined_output = (b'template <\n    class T,\n    class U\n>\nPair<T, U> combine(\n    T first,\n'
                       b'    U second\n)\n{\n    return make_pair(first, second);\n}\n')
    converges([combined, combined.replace(b',', b',\n     ')], combined_output, 120, declarations)
    params = '[wrapping]\nfunction_parameters = always\n'
    calls = '[wrapping]\ncall_arguments = always\n'
    c_source = b'int (*operation)(int a,int b); int f(void); int f(void){return operation(1,2);}'
    c_output = (b'int(* operation)(\n    int a,\n    int b\n);\nint f(\n    void\n);\n'
                b'int f(\n    void\n)\n{\n    return operation(1, 2);\n}\n')
    converges([c_source], c_output, 120, params, 'c')
    cpp = b'struct C{C(int x=call(1,2),int y=0):field(call(x,y)){} int field;};'
    out = layout(cpp, 120, params)
    assert b'C(\n        int x = call(1, 2),\n        int y = 0\n    )' in out, out
    assert b'field(call(x, y))' in out, out
    converges([cpp.replace(b',', b',\n ')], out, 120, params)
    template_args = '[wrapping]\ntemplate_arguments = always\n'
    nested_types = b'Box<Pair<int, long>, Value> object; Pair<Box<int>, Value> other; Box<Box<int>> shared;'
    out = layout(nested_types, 120, template_args)
    assert b'Box<\n    Pair<\n        int,\n        long\n    >,\n    Value\n> object;' in out, out
    assert b'Box<Box<int>> shared;' in out, out
    converges([nested_types.replace(b',', b',\n ')], out, 120, template_args)
    packs = b'template<class... T> void collect(T... values){sink(values...);}'
    out = layout(packs, 120, declarations)
    assert b'    class ... T\n>' in out or b'    class... T\n>' in out, out
    assert b'    T ... values\n)' in out and b'sink(values ...);' in out, out
    converges([packs], out, 120, declarations)
    check_calls = (b'#define MACRO(...) 5\n'
                   b'int f(int x){if(x>1){return (int)pick(1,/*note*/two(),3)+MACRO(1,  2);}'
                   b'return (x>>1)<4;}')
    out = layout(check_calls, 120, calls)
    assert b'int f(int x)' in out and b'if (x > 1)' in out and b'MACRO(1,  2)' in out, out
    assert b'pick(\n' in out and b'two()' in out and b'(x >> 1) < 4' in out, out
    converges([check_calls], out, 120, calls)
    width_source = b'int f(){return call(first,second);}'
    width_flat = b'int f()\n{\n    return call(first, second);\n}\n'
    width_at = len(width_flat.splitlines()[2])
    width_config = '[wrapping]\ncall_arguments = when_needed\n'
    converges([width_source], width_flat, width_at, width_config)
    converges([width_source], width_flat, width_at + 1, width_config)
    width_break = b'int f()\n{\n    return call(\n        first,\n        second\n    );\n}\n'
    converges([width_source], width_break, width_at - 1, width_config)
    counts = ('[wrapping]\nfunction_parameters_max_inline = 2\ncall_arguments_max_inline = 2\n')
    three = b'int f(int a,int b,int c){return pick(a,b,c)+take(a,b);}'
    out = layout(three, 120, counts)
    assert b'f(\n' in out and b'pick(\n' in out and b'take(a, b)' in out, out
    converges([three.replace(b',', b',\n ')], out, 120, counts)

    headers = b'struct Child:Base<int,long>,Other{Child(int x,int y):member(call(x,y)),other(x){} int member;};'
    header_options = '[wrapping]\nbase_classes = always\nconstructor_initializers = always\n'
    header_output = layout(headers, 120, header_options)
    assert b'Child :\n    Base<int, long>,\n    Other\n{' in header_output, header_output
    assert b') :\n        member(call(x, y)),\n        other(x)\n    {' in header_output, header_output
    converges([headers, headers.replace(b',', b',\n ')], header_output, 120, header_options)

    records = b'enum Mode{first=fn(1,2),second,}; int values[]={1,2,3,};'
    enums = '[wrapping]\nenum_members_one_per_line = true\nbraced_initializers = when_needed\n'
    enum_output = layout(records, 120, enums)
    assert b'    first = fn(1, 2),\n    second,\n};' in enum_output, enum_output
    assert b'int values[] = {1, 2, 3,};' in enum_output, enum_output
    converges([records, records.replace(b',', b',\n ')], enum_output, 120, enums)
    arrays = '[wrapping]\nbraced_initializers = always\n'
    array_output = layout(records, 120, arrays)
    assert b'    first = fn(1, 2), second,' in array_output, array_output
    assert b'int values[] = {\n    1,\n    2,\n    3,\n};' in array_output, array_output
    converges([records], array_output, 120, arrays)

    endings = ('[braces]\nelse = attach\ncatch = attach\n'
               '[wrapping]\ncall_arguments = always\nclosing_delimiters = attach\n')
    handlers = (b'int f(){try{if(flag()){return go(1,2);}else{return 0;}}'
                b'catch(...){return go(3,4);}}')
    ending_output = layout(handlers, 120, endings)
    assert b'} else\n' in ending_output and b'} catch (' in ending_output, ending_output
    assert b'            2);' in ending_output, ending_output
    converges([handlers, handlers.replace(b',', b',\n ')], ending_output, 120, endings)
    comment_handler = b'int f(){try{action();}// keep\r\ncatch(...){return 0;}return 1;}'
    out = layout(comment_handler, 120, endings)
    assert b'// keep\r\n    catch' in out, out
    converges([comment_handler], out, 120, endings)

    operations = ('[wrapping]\nboolean_operators = always\nternary_operators = always\n'
                  'call_chains = always\n')
    expression = b'int f(){return a&&(b||c)?choose().left().right():flag?one:two;}'
    expression_output = layout(expression, 120, operations)
    for operator in (b'&&', b'||', b'?', b':', b'.left()', b'.right()'):
        assert b'\n        ' + operator in expression_output, expression_output
    converges([expression, expression.replace(b'?', b'\n?').replace(b'.', b'\n.')],
              expression_output, 120, operations)

    bodies = b'int f(){return 1;} void g(){} auto empty=[](){}; auto one=[](){return 2;};'
    function_bodies = '[braces]\ncompact_empty_functions = true\ncompact_single_statement_functions = true\n'
    out = layout(bodies, 120, function_bodies)
    assert b'f()\n{ return 1; }' in out and b'g()\n{}' in out, out
    assert b'[]() {\n    return 2;\n};' in out, out
    converges([bodies], out, 120, function_bodies)
    lambda_bodies = '[braces]\ncompact_empty_lambdas = true\ncompact_single_statement_lambdas = true\n'
    out = layout(bodies, 120, lambda_bodies)
    assert b'empty = []() {};' in out and b'one = []() { return 2; };' in out, out
    assert b'f()\n{\n    return 1;\n}' in out, out
    converges([bodies], out, 120, lambda_bodies)

    alignment = '[alignment]\nassignments = true\ndeclarations = true\ntrailing_comments = true\n'
    align_input = (b'int f(){int a=1; //first\nlong longer=2; //second\n\n'
                   b'int z=3;\n#ifdef FEATURE\nz=4;\nlong_name=5;\n#endif\nreturn a;}')
    out = layout(align_input, 120, alignment)
    assert b'    int  a      = 1; //first\n    long longer = 2; //second' in out, out
    assert b'//second\n\n    int z = 3;' in out, out
    assert b'#ifdef FEATURE\nz = 4;\n    long_name = 5;\n#endif' in out, out
    converge_inputs = [align_input, align_input.replace(b'a=1', b'a = 1').replace(b'z=3', b'z= 3')]
    converges(converge_inputs, out, 120, alignment)
    assignments = b'int f(){first=1;longer=20;return first;}'
    expected = b'int f()\n{\n    first  = 1;\n    longer = 20;\n    return first;\n}\n'
    converges([assignments], expected, 120, '[alignment]\nassignments = true\n')
    comments = b'int f(){int a=1; //a\nint b=three(); //b\nreturn a;}'
    out = layout(comments, 120, '[alignment]\ntrailing_comments = true\n')
    comment_lines = [line.index(b'//') for line in out.splitlines() if b'//' in line]
    assert comment_lines[0] == comment_lines[1], out

    comparisons = b'bool compare(int A,int b,int c){return A<b>c;}'
    comparison_output = b'bool compare(int A, int b, int c)\n{\n    return A < b > c;\n}\n'
    converges([comparisons], comparison_output, 120, '[wrapping]\ntemplate_arguments = always\n')

    direct_initialization = b'Widget w(1,2);'
    converges([direct_initialization], b'Widget w(1, 2);\n', 120, params)

    switch_braces = b'int f(int x){switch(x){case 1:{int v=2;return v;}default:return 0;}}'
    attached_case = (b'int f(int x) {\n    switch (x) {\n        case 1: {\n'
                     b'                int v = 2;\n                return v;\n            }\n'
                     b'        default:\n            return 0;\n    }\n}\n')
    converges([switch_braces], attached_case, 120,
              '[braces]\nfunctions = attach\ncontrol_blocks = attach\n')
    broken_case = (b'int f(int x)\n{\n    switch (x)\n    {\n        case 1:\n            {\n'
                   b'                int v = 2;\n                return v;\n            }\n'
                   b'        default:\n            return 0;\n    }\n}\n')
    converges([switch_braces], broken_case, 120,
              '[braces]\nfunctions = break\ncontrol_blocks = break\n')
