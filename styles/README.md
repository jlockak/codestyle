# CStyle starter guides

Use one configuration for the whole team. These are project conventions inspired by familiar brace styles. Each file contains the complete CStyle configuration.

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
| [WebKit](webkit.cstyle) | 4 spaces | 120 | Next line | Attached | Own line / Attached\* | `int* p` / `int& r` |
| [JSF (F-35)](jsf.cstyle) | 4 spaces | 120 | Next line | Next line | Own line | `int* p` / `int& r` |

Allman matches the repository default. All presets leave namespace bodies unindented, leave access modifiers unindented, and use `legacy` wrapping unless overridden. WebKit attaches `else` and `catch` after closing braces while breaking function and type braces onto new lines.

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

The function and call settings also accept a maximum inline item count. A zero value uses width alone. Nested lists have independent layout decisions. Shared \`>>\` closers and protected macro arguments keep their lexical boundaries.

## Examples

These guides format this C input differently.

\`\`\`c
int f(int*p){if(*p){return read(p);}return 0;}
\`\`\`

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

## Approximations for named conventions

CStyle expresses explicit spacing, indentation, brace placement, and wrapping policies without rewriting tokens or reflowing comments. The eight additional presets approximate their upstream guides within those limits:

- **Stroustrup (`stroustrup`)**: Matches 4-space indentation, 80-column soft limit, Allman function braces, attached control/type/namespace braces, `else`/`catch` on new lines, `switch_cases = false`, and type-aligned pointers/references.
- **GNU (`gnu`)**: Uses 2-space indentation, 79-column soft limit, space before function parentheses (`foo (x)`), name-aligned pointers/references, and `switch_cases = false`. *Approximation:* CStyle aligns control braces with their statement instead of GNU's 2-space half-indent on `{`, and keeps return types on the function header line.
- **Linux (`linux`)**: Uses 8-column tabs (`use_tabs = true`), 80-column soft limit, K&R brace placement with attached `} else {`, `switch_cases = false`, and name-aligned pointers/references.
- **Google (`google`)**: Uses 2-space indentation, 4-space continuations, 80-column soft limit, attached braces, `} else {`, compact empty functions/lambdas, indented `case` labels, and type-aligned pointers/references. *Approximation:* CStyle's boolean `access_modifiers = false` keeps `public:`/`private:` at column 0 instead of Google's `+1` space; header-guard/include sorting and comment reflow are out of scope.
- **LLVM (`llvm`)**: Uses 2-space indentation, 80-column soft limit, attached braces, `} else {`, `switch_cases = false`, and name-aligned pointers/references. *Approximation:* `#include` sorting and closing namespace comments are not synthesized.
- **Microsoft (`microsoft`)**: Uses 4-space indentation, 120-column soft limit, Allman braces, type-aligned pointers/references, and `switch_cases = false`.
- **WebKit (`webkit`)**: Uses 4-space indentation, 120-column soft limit, new-line braces for functions and types, attached braces for namespaces and control blocks with `} else {`, `switch_cases = false`, and type-aligned pointers/references. *Approximation:* Constructor initializer colons follow CStyle's `constructor_initializers` wrapping policy rather than WebKit's standalone colon line.
- **JSF AV C++ (`jsf`)**: Models F-35 Joint Strike Fighter Air Vehicle C++ rules for 120-column line limits (AV Rule 41), spaces without tabs (AV Rule 43), 4-space indentation (AV Rule 44), Allman braces on separate lines including lambdas (`lambdas = break`, AV Rule 60), no compact single-statement/empty bodies, and type-aligned pointers/references. *Approximation:* CStyle does not synthesize missing braces on unbraced statements (AV Rule 59) or enforce naming, comment, or semantic rules.
