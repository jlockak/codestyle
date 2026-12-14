# Style and syntax support

The checked-in [.cstyle](../.cstyle) uses the JSF preset. Generate built-in
defaults with `cstyle --generate-config`. Sections and keys are case-sensitive.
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
| `[braces]` | `insert_control_braces` | Insert `{ ... }` around eligible unbraced `if`, `else`, `for`, `while`, `do`, and `switch` bodies. Defaults to `true` for JSF and `false` otherwise. Preserves `else if` chains, `cstyle:off` regions, and directive boundaries. |
| `[alignment]` | `assignments`, `declarations`, `trailing_comments` | Align recognized adjacent lines at the same scope and indentation. Blank lines and directives end a group. |
| `[preprocessor]` | `indent`, `indent_size` | Control directive indentation (`preserve`, `none`, `after_hash`, `before_hash`, `code`) and per-level spacing (`indent_size`). |
| `[comments]` | `reflow`, `join_paragraphs` | Reflow standalone `//` and `/* ... */` prose comments to `max_line_length` while protecting `cstyle:off`, lists, tags, rules, URLs, and trailing code comments. |
| `[includes]` | `sort`, `group_angled` | Sort contiguous `#include` blocks (`preserve` or `blocks`) while stopping at blank lines, `#if`/`#define`, standalone comments, and `cstyle:off`; `group_angled` places `"..."` before `<...>`. |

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

## Exclusions (`.cstyleignore`)

`.cstyleignore` files exclude paths independently of `.cstyle` configuration lookup.
Exclusions apply across recursive directory traversal, explicit file paths, and
`--stdin --stdin-filename PATH` (which returns stdin bytes unchanged with exit `0`);
pass `--no-ignore` to disable `.cstyleignore` filtering.

- **Syntax**: UTF-8 lines split on `\n` (trailing `\r` ignored). Blank lines and lines
  beginning with `#` are ignored. Leading `/` anchors to the directory containing that
  `.cstyleignore` (any other unescaped `/` before a trailing `/` also anchors the pattern).
  Trailing `/` matches directories and their descendants; `!` negates earlier rules
  to re-include matching paths; `*` matches non-`/` characters, `?` matches one
  non-`/` character, and standalone `**` matches zero or more path segments.
- **Escaping & case sensitivity**: Prefix `#`, `!`, `*`, `?`, or trailing spaces with `\`
  to match literally. Path matching is case-insensitive on Windows and case-sensitive
  on POSIX. Rules are evaluated in order from ancestor `.cstyleignore` files down to
  nested ones, stopping at the repository `.git` root or the invocation directory
  outside Git. Only tested pattern features above are claimed; full Git ignore parity
  is not claimed. When negation rules exist, ignored directories are not pruned so
  re-included descendants are still visited.

## Automation diagnostics and reporting

- `--jobs N` sets the worker thread count (`N >= 1`, defaulting to `1`, single-worker for `--stdin` or single-file runs) using a bounded work window and deterministic input-order emission so stdout, stderr, JSON output, and exit codes match `--jobs 1`.
- `--verbose` logs discovery counts, ignored paths, active language, resolved config
  source, and per-file outcomes on stderr.
- `--stats` prints disjoint counts (`discovered`, `ignored`, `processed`, `clean`,
  `changed`, `refused`, `failed`, and elapsed time in ms) where
  `processed = clean + changed + refused + failed` and
  `discovered = processed + ignored`.
- `--report=json` emits one versioned (`schema_version = 1`) JSON document to stdout
  in `--check` mode (excluding source bytes; see
  [report-example.json](report-example.json)), preserving exit codes (`0`, `1`, `2`, `3`).
- `--explain` traces the winning formatting rule, setting key, and 1-based source location
  for actual changes across list wrapping, brace placement, spacing, declarations,
  indentation, alignment, include sorting, and comment reflow (or marks edits
  `untraced` if uncategorized), leaving the normal path free of tracing overhead.

## Source safety

Output validation re-lexes the candidate and compares significant token kinds,
spellings, and order, including comments and directives. When range formatting
(`--lines` or `--offset`/`--length`) is used, CStyle analyzes the full file for
context, preserves bytes outside the requested lines verbatim, and validates
both formatted and preserved spans. Line ranges use 1-based inclusive line numbers;
byte ranges use 0-based UTF-8 byte offsets from start of input (expanding to the
overlapping lines), and editors translating UTF-16 positions should pass `--lines`
ranges with trailing column-0 end lines excluded. Source and formatted output
are emitted on stdout in UTF-8 (normalizing formatted gaps to LF while preserving
literal interiors, line-comment terminators, `cstyle:off` spans, and out-of-range
CRLF/LF endings), while all diagnostics go to stderr; editor integrations must
discard stdout whenever the exit code is non-zero. When `[includes] sort = blocks` is enabled,
validation ensures every contiguous `#include` block keeps the exact multiset of
`#include` directives. When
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
