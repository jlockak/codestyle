# CStyle starter guides

Each preset is a complete CStyle configuration. The table shows the formatter's settings. The notes below describe how they map to the published guides.

| Guide | Indent | Soft width | Function braces | Control braces | `else` / `catch` | Pointer / Reference |
| --- | --- | --- | --- | --- | --- | --- |
| [Allman](allman.cstyle) | 4 spaces | 120 | Next line | Next line | Own line | `int* p` / `int& r` |
| [K&R-inspired](kr.cstyle) | 4 spaces | 100 | Next line | Attached | Own line | `int *p` / `int& r` |
| [Compact](compact.cstyle) | 2 spaces | 100 | Attached | Attached | Own line | `int* p` / `int& r` |
| [Stroustrup](stroustrup.cstyle) | 4 spaces | 80 | Next line | Attached | Own line | `int* p` / `int& r` |
| [GNU](gnu.cstyle) | 2 spaces | 79 | Next line | Next line | Own line | `int *p` / `int &r` |
| [Linux](linux.cstyle) | 8-col tabs | 80 | Next line | Attached | Attached | `int *p` / `int &r` |
| [Google](google.cstyle) | 2 spaces | 80 | Attached | Attached | Attached | `int* p` / `int& r` |
| [LLVM](llvm.cstyle) | 2 spaces | 80 | Attached | Attached | Attached | `int *p` / `int &r` |
| [Microsoft](microsoft.cstyle) | 4 spaces | 120 | Next line | Next line | Own line | `int* p` / `int& r` |
| [WebKit](webkit.cstyle) | 4 spaces | 120 | Next line | Attached | Attached | `int* p` / `int& r` |
| [JSF (F-35)](jsf.cstyle) | 4 spaces | 120 | Next line | Next line | Own line | `int* p` / `int& r` |

Allman matches the built-in default when no configuration file is loaded, while this repository's checked-in `.cstyle` uses JSF. The **Control braces** column shows where opening braces go when a control body has braces. The separate `[braces] insert_control_braces` setting adds missing braces. JSF enables insertion by default. Allman and the other presets preserve unbraced bodies by default.

List the built-in guides, then preview a guide from the repository root.

```sh
cstyle --list-styles
cstyle --style kr --diff --recursive src include
```

Review the diff before adopting a guide. Generate the selected settings into the project's tracked configuration and use the same explicit file in CI.

```sh
cstyle --style kr --generate-config > .cstyle
cstyle --check --strict --config .cstyle --recursive src include
```

## Independent list wrapping

The presets use legacy wrapping. Set individual list policies in the project configuration to opt in.

```ini
[wrapping]
template_parameters = always
template_arguments = when_needed
function_parameters = always
call_arguments = when_needed
```

Use `always` to break a nonempty list after its opener, put one item on each continuation line, and put the closer on its own line. Use `when_needed` to keep a list together if it fits. Keep empty lists together. Preserve the existing break between the template head and its declaration.

```cpp
template <
    class T,
    class U
>
auto combine(
    T first,
    U second
)
{
    return make_pair(first, second);
}
```

The function and call settings also accept a maximum inline item count. A zero value uses width alone. Nested lists have independent layout decisions. Shared `>>` closers and protected macro arguments keep their lexical boundaries.

## Examples

These guides format this C input differently.

```c
int f(int*p){if(*p){return read(p);}return 0;}
```

### Allman

```c
int f(int* p)
{
    if (*p)
    {
        return read(p);
    }
    return 0;
}
```

### K&R-inspired

```c
int f(int *p)
{
    if (*p) {
        return read(p);
    }
    return 0;
}
```

### Compact

```c
int f(int* p) {
  if (*p) {
    return read(p);
  }
  return 0;
}
```

## Scope of the presets

The presets apply the formatting rules CStyle can express. Project conventions such as naming, header guards, and semantic rules require separate checks.

- **Allman (`allman`)** puts braces for functions, types, namespaces, and control blocks on separate lines. CStyle supplies the indentation and soft width defaults. Set `insert_control_braces = true` in the `[braces]` section to add missing braces to eligible control bodies. [Artistic Style brace options](https://astyle.sourceforge.net/astyle.html)
- **K&R-inspired (`kr`)** uses the K&R split between function and control braces. The four-space indent, 100-column soft width, and `else` on its own line are CStyle choices. **Compact (`compact`)** is a CStyle preset.
- **Stroustrup (`stroustrup`)** uses the placement for function, class, and control braces shown in Stroustrup's FAQ, along with type-aligned pointers. The 80-column soft width is a CStyle choice. [Stroustrup's C++ Style and Technique FAQ](https://stroustrup.com/bs_faq2.html#layout)
- **GNU (`gnu`)** uses a 79-column soft width, two-space indent, and a space before function parentheses. CStyle aligns control braces with the control statement and keeps the return type on the function header. GNU calls for a two-space indent on nested braces and places the return type of a function definition on its own line. [GNU Coding Standards](https://www.gnu.org/prep/standards/standards.pdf#page=37)
- **Linux (`linux`)** uses eight-column tabs, an 80-column soft width, and `case` labels aligned with `switch`. Linux calls for simple single-statement bodies to omit braces, with an exception for mixed-length branches. CStyle preserves existing braces and unbraced bodies. [Linux kernel coding style](https://www.kernel.org/doc/html/latest/process/coding-style.html)
- **Google (`google`)** uses two-space indentation, four-space continuations, an 80-column soft width, attached braces, and indented `case` labels. Google permits some short unbraced bodies and requires braces in other cases. CStyle preserves both forms and aligns access labels with the class declaration. Google's access labels use a one-space indent. [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html#Formatting)
- **LLVM (`llvm`)** uses two-space indentation, an 80-column soft width, attached braces, and unindented namespace bodies. LLVM calls for omitting braces in simple single-statement bodies under specific conditions. CStyle preserves existing braces and unbraced bodies. [LLVM Coding Standards](https://llvm.org/docs/CodingStandards.html)
- **Microsoft (`microsoft`)** approximates the Microsoft preset in clang-format with four-space indentation, a 120-column soft width, and Allman brace placement for functions, types, namespaces, and control blocks. CStyle uses type-aligned pointers and references. [clang-format preset definitions](https://github.com/llvm/llvm-project/blob/main/clang/lib/Format/Format.cpp)
- **WebKit (`webkit`)** breaks function braces onto their own lines and attaches type, namespace, and control braces. CStyle applies WebKit's C++ pointer alignment in both language modes. The 120-column soft width is a CStyle choice. CStyle preserves existing control braces, while WebKit omits them for simple one-line bodies and requires them in some cases. [WebKit Code Style Guidelines](https://webkit.org/code-style-guidelines/#braces)
- **JSF AV C++ (`jsf`)** enables control-brace insertion for AV Rule 59 and places block braces on separate lines for AV Rule 60. Insertion applies when CStyle can safely determine the body boundaries. The four-space indent satisfies AV Rule 44, which requires a consistent indent of at least two spaces. CStyle treats the 120-column limit in AV Rule 41 as a soft width. [JSF AV C++ Coding Standards](https://abougouffa.github.io/awesome-coding-standards/jsf-av-cpp-2015.pdf)
