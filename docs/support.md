# Style and syntax support

The default schema is the checked-in [.cstyle](../.cstyle). Generate a fresh
copy with `cstyle --generate-config`. Sections and keys are case-sensitive.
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
| C++20 | References, namespaces, access labels, nested templates, constructors with initializer lists, lambdas, attributes, operator overloads, structured bindings, concepts, and simple and compound requirements | Template recognition uses qualified names, known types, and other syntactic evidence. Macro-generated declarations, dependent syntax, complex declarators, and linkage blocks can be refused or receive limited layout. |
| Preprocessing | Logical lines, continuations, local macro calls, stringification, token pasting, and conditional regions that keep the incoming delimiter stack | Each branch starts from the same stack. When branches leave a different stack or require multiple mates for a delimiter, the file is refused. Alternate delimiters, raw literals in directives, and ambiguous escaped-newline cases are refused. |
| Comments and exclusions | Comment placement relative to adjacent tokens, line-comment terminators, multiline interiors, and standalone `// cstyle:off` / `// cstyle:on` | Exclusions must begin and end at a recognizable statement boundary with the same enclosing delimiters. Invalid tokens or unreliable scope inside a region can cause a refusal. |

## Source safety

Output validation re-lexes the candidate and compares significant token kinds,
spellings, and order, including comments and directives. Exclusion bytes and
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
