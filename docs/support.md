# Style and syntax support

The checked-in [.cstyle](../.cstyle) uses the Allman defaults. Generate all
current settings with `cstyle --generate-config`. Sections and keys are case-sensitive.
Blank lines and whole-line comments beginning with `#` or `;` are accepted.
Duplicate sections, duplicate keys, unknown settings, and invalid values stop
the command before writes.

The defaults use four spaces and Allman braces for functions, types,
namespaces, and control blocks. Lambda and initializer braces attach.
`else` and `catch` start on their own lines. Namespace bodies and access
labels align with the surrounding declaration. Members, switch labels, and
case contents each increase indentation at their corresponding level.
Pointer and reference alignment requires recognizable declaration context.

For supported groups the formatter ignores existing optional breaks. The line
limit is soft and uses byte columns, with tabs advancing to the next configured
indent stop. Wide lists with reliable delimiter and item boundaries use one
item per line and align the closing delimiter with the owning line. Selected
binary operators provide deterministic breaks in long expressions. Multiline
tokens, comments, directive boundaries, and expressions with insufficient
layout context can leave lines over the limit. Blank lines between adjacent
functions or between adjacent record/enum definitions use the configured
counts, capped by `max_consecutive`.

| Area | Exercised coverage | Boundaries |
| --- | --- | --- |
| C17 | Definitions, pointers, function pointers, calls, arithmetic, controls, record/union/enum definitions, designated initializers, compound literals, and `_Generic` | Scope recognition uses lightweight declaration evidence. Typedef-dependent ambiguity, universal character names, trigraphs, and extensions have limited coverage. |
| C++20 | References, namespaces, access labels, nested templates, constructors with initializer lists, lambdas, attributes, operator overloads, structured bindings, concepts, and simple and compound requirements | Template recognition uses qualified names, known types, and other syntactic evidence. Macro-generated scopes and complex dependent declarations can be refused. Paired conditional C linkage wrappers are supported in C and C++ mode. |
| Preprocessing | Logical lines, continuations, local macro calls, stringification, token pasting, and conditional regions that keep the incoming delimiter stack | Each branch starts from the same stack. When branches leave a different stack or require multiple mates for a delimiter, the file is refused. Alternate delimiters, raw literals in directives, and ambiguous escaped-newline cases are refused. |
| Comments and exclusions | Comment placement relative to adjacent tokens, line-comment terminators, multiline interiors, and standalone `// cstyle:off` / `// cstyle:on` | Exclusions must begin and end at a recognizable statement boundary with the same enclosing delimiters. Invalid tokens or unreliable scope inside a region can cause a refusal. |

## Opt-in controls

List policies under `[wrapping]` accept `legacy`, `when_needed`, and
`always`. The four primary list keys are `function_parameters`,
`call_arguments`, `template_parameters`, and `template_arguments`. A
nonempty vertical list uses one continuation line per item. Separate
`function_parameters_max_inline` and `call_arguments_max_inline` counts
force a break above the configured count. Zero leaves the count unlimited.
A group sharing a `>>` token keeps that closer intact and skips independent
vertical wrapping. Ambiguous declarators and protected macro calls keep
their conservative layout.

| Section | Keys | Effect |
| --- | --- | --- |
| `[wrapping]` | `constructor_initializers`, `base_classes`, `braced_initializers` | Apply list policies to the recognized groups independently. Commas inside nested expressions stay with their items. |
| `[wrapping]` | `constructor_initializer_colon` | Place the `:` `after` (default) or `before` the line break when `constructor_initializers` wraps. |
| `[wrapping]` | `enum_members_one_per_line` | Put each enumerator on a separate line. Trailing commas remain. |
| `[wrapping]` | `closing_delimiters` | Choose `own_line` or `attach` for wrapped lists. Line comments keep their terminators. |
| `[wrapping]` | `boolean_operators`, `ternary_operators`, `call_chains` | Apply list policy names to breaks before these operators. The call-chain rule applies to member calls. |
| `[declarations]` | `pointer_alignment`, `reference_alignment` | Align `*` and `&`/`&&` with `type` (`int* p`), `name` (`int *p`), or `middle` (`int * p`). |
| `[spacing]` | `inside_brackets`, `inside_angles`, `inside_braced_initializers` | Control spaces inside non-empty `[...]`, `<...>`, and braced initializers `{...}`. |
| `[spacing]` | `after_cast`, `after_unary_operators`, `after_template_keyword`, `before_template_brackets`, `before_inheritance_colon` | Fine-grained spacing for casts `(int) x`, prefix unary operators (`! x`), `template<...>` / `Box <int>`, and base-class `:` headers. |
| `[braces]` | `else`, `catch` | Choose `own_line` or `attach` after a closing brace. |
| `[braces]` | `compact_empty_functions`, `compact_empty_lambdas`, `compact_single_statement_functions`, `compact_single_statement_lambdas` | Compact eligible bodies independently while respecting the brace style and soft width. |
| `[alignment]` | `assignments`, `declarations`, `trailing_comments` | Align recognized adjacent lines at the same scope and indentation. Blank lines and directives end a group. |
| `[preprocessor]` | `indent`, `indent_size` | Control directive indentation (`preserve`, `none`, `after_hash`, `before_hash`, `code`) and per-level spacing (`indent_size`). |
| `[comments]` | `reflow`, `join_paragraphs` | Reflow standalone `//` and `/* ... */` prose comments to `max_line_length` while protecting `cstyle:off`, lists, tags, rules, URLs, and trailing code comments. |

An optional `[general] based_on` selects any built-in style (`allman`, `kr`,
`compact`, `stroustrup`, `gnu`, `linux`, `google`, `llvm`, `microsoft`,
`webkit`, or `jsf`).
Explicit keys take precedence regardless of where the base is declared.
Use `cstyle --generate-config --config team.cstyle` to export the effective
settings without a preset reference. The [starter guides](../styles/README.md)
have examples and documented approximations for all built-in styles.

### Layout examples

- `base_classes = always` and `constructor_initializers = always` wrap
  `struct Child : Base<int, long>, Other` and
  `Child() : member(make(1, 2)), other(3)` at their outer commas.
- `enum_members_one_per_line = true` puts `first,` and `second,` on
  separate lines. `braced_initializers = when_needed` can still keep
  `int values[] = {1, 2, 3,};` compact.
- `closing_delimiters = attach` can leave `second);` on the final argument
  line. `else = attach` and `catch = attach` allow `} else` and `} catch (...)`.
- `boolean_operators = always`, `ternary_operators = always`, and
  `call_chains = always` break before the marked parts of
  `ready && valid ? make().left().right() : fallback()`.
- `compact_single_statement_functions = true` allows
  `{ return 1; }` on the function's brace line. The lambda options
  separately control bodies such as `[]() {}`.
- `[alignment] assignments = true` lets adjacent compatible lines align
  their equal signs.

```cpp
first  = 1;
longer = 20;
```

## Source safety

Output validation re-lexes the candidate and compares significant token kinds,
spellings, and order, including comments and directives. When range formatting
(`--lines` or `--offset`/`--length`) is used, CStyle analyzes the full file for
context, preserves bytes outside the requested lines verbatim, and validates
both formatted and preserved spans. When
`[preprocessor] indent` is enabled, validation ensures directive structure
and normalized directive text are preserved. When `[comments] reflow = true`,
validation requires exact 1:1 non-comment/frozen token parity and exact
word-for-word comment text parity between code anchors. Exclusion bytes and
directive boundaries take precedence over regular spacing. Line comments keep
their physical terminators, including at EOF. Literal interiors and their
original line endings stay byte-identical.

The formatter keeps argument bytes for locally recognized macro invocations.
It refuses changes to files with detected line-sensitive preprocessing
constructs such as `__LINE__` and `#line`. Macro definitions in other files,
macro expansions that synthesize line-sensitive constructs, compiler
extensions, and semantic errors require separate project validation.
A lightweight structural analyzer can detect delimiter mismatches and some
incomplete statements. Use a compiler for full grammar and semantic checks.

In-place edits use a sibling temporary file, preserve ordinary permission
bits on POSIX and use Windows replacement metadata handling, verify original
contents and timestamps immediately before replacement, and skip unchanged
files. Regular path replacement has an interval between verification and
replacement. A concurrent writer outside CStyle can modify the source during
that interval. Use check or diff mode on actively edited directories. Writes
are per file and may succeed for earlier files in a batch that later reports
an error.
