from pathlib import Path
import subprocess
import sys
import tempfile

cli = sys.argv[1]


def run_cstyle(source, config_text, lang='cpp', expected=0):
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
        cfg = Path(directory) / 'comments.cstyle'
        cfg.write_text(config_text, encoding='utf-8')
        proc = subprocess.run(
            [cli, '--stdin', '--language', lang, '--config', str(cfg)],
            input=source, capture_output=True,
        )
        assert proc.returncode == expected, (proc.returncode, proc.stderr, proc.stdout)
        return proc.stdout


# Default reflow = false leaves comments verbatim
long_line = b'// This comment exceeds forty characters easily and stays untouched by default.\nint x = 1;\n'
assert run_cstyle(long_line, '[general]\nmax_line_length = 40\n') == long_line

# Boundary check around max_line_length for standalone // line
exact = b'// Exact length line of 36 chars\n'
assert len(exact.rstrip(b'\n')) == 32
cfg_32 = '[general]\nmax_line_length = 32\n[comments]\nreflow = true\n'
cfg_31 = '[general]\nmax_line_length = 31\n[comments]\nreflow = true\n'
assert run_cstyle(exact, cfg_32) == exact
wrapped_31 = run_cstyle(exact, cfg_31)
assert wrapped_31 == b'// Exact length line of 36\n// chars\n', wrapped_31
assert run_cstyle(wrapped_31, cfg_31) == wrapped_31

# Doc prefixes /// and //! preserved across wrapped lines, and join_paragraphs behavior
doc_src = (
    b'/// First short sentence.\n'
    b'/// Second short sentence.\n'
    b'///\n'
    b'/// - bullet list item that stays on a single line even when very long\n'
    b'/// @param value stays intact as a structural tag line\n'
    b'void f();\n'
)
out_no_join = run_cstyle(doc_src, '[general]\nmax_line_length = 40\n[comments]\nreflow = true\njoin_paragraphs = false\n')
assert out_no_join == doc_src, out_no_join

out_join = run_cstyle(doc_src, '[general]\nmax_line_length = 60\n[comments]\nreflow = true\njoin_paragraphs = true\n')
expected_join = (
    b'/// First short sentence. Second short sentence.\n'
    b'///\n'
    b'/// - bullet list item that stays on a single line even when very long\n'
    b'/// @param value stays intact as a structural tag line\n'
    b'void f();\n'
)
assert out_join == expected_join, out_join
assert run_cstyle(out_join, '[general]\nmax_line_length = 60\n[comments]\nreflow = true\njoin_paragraphs = true\n') == expected_join

# Single-line and multi-line /* ... */ and /** ... */ block comments
block_src = (
    b'/* Single line block comment that needs wrapping cleanly across forty columns. */\n'
    b'/**\n'
    b' * First line of doc.\n'
    b' * Second line of doc that is much longer than forty columns.\n'
    b' *\n'
    b' *   indented_code_inside_comment();\n'
    b' */\n'
    b'void g();\n'
)
out_block = run_cstyle(
    block_src,
    '[general]\nmax_line_length = 40\n[comments]\nreflow = true\njoin_paragraphs = true\n',
)
expected_block = (
    b'/*\n'
    b' * Single line block comment that needs\n'
    b' * wrapping cleanly across forty\n'
    b' * columns.\n'
    b' */\n'
    b'/**\n'
    b' * First line of doc. Second line of doc\n'
    b' * that is much longer than forty\n'
    b' * columns.\n'
    b' *\n'
    b' *   indented_code_inside_comment();\n'
    b' */\n'
    b'void g();\n'
)
assert out_block == expected_block, out_block
assert run_cstyle(out_block, '[general]\nmax_line_length = 40\n[comments]\nreflow = true\njoin_paragraphs = true\n') == out_block

# Protected regions, trailing comments + alignment, CRLF, tabs, URLs, and spliced comments
complex_src = (
    b'// cstyle:off\r\n'
    b'// This frozen comment is way longer than thirty columns and must stay unchanged.\r\n'
    b'// cstyle:on\r\n'
    b'void h()\r\n'
    b'{\r\n'
    b'    // https://example.com/a/very/long/unbreakable/url\r\n'
    b'    // NOLINTNEXTLINE(some-very-long-check-name-that-must-not-wrap)\r\n'
    b'    // clang-format off\r\n'
    b'    // This prose comment inside indented block exceeds forty columns and should wrap.\r\n'
    b'    int a = 1; // trailing comment stays on code line\r\n'
    b'    int longer = 2; // aligned trailing comment\r\n'
    b'    int c = 3; // cstyle:off does not freeze from trailing position\r\n'
    b'    // After trailing cstyle:off text this prose comment still wraps cleanly.\r\n'
    b'}\r\n'
)
cfg_complex = (
    '[general]\n'
    'use_tabs = true\n'
    'max_line_length = 40\n'
    'line_endings = crlf\n'
    '[alignment]\n'
    'trailing_comments = true\n'
    '[comments]\n'
    'reflow = true\n'
)
out_complex = run_cstyle(complex_src, cfg_complex)
assert b'// This frozen comment is way longer than thirty columns and must stay unchanged.\r\n' in out_complex
assert b'\t// https://example.com/a/very/long/unbreakable/url\r\n' in out_complex
assert b'\t// NOLINTNEXTLINE(some-very-long-check-name-that-must-not-wrap)\r\n' in out_complex
assert b'\t// This prose comment inside\r\n\t// indented block exceeds forty\r\n\t// columns and should wrap.\r\n' in out_complex
assert b'\t// After trailing cstyle:off text\r\n\t// this prose comment still wraps\r\n\t// cleanly.\r\n' in out_complex
assert run_cstyle(out_complex, cfg_complex) == out_complex

# Combined preprocessor indentation + comment reflow
combined_src = (
    b'#if FOO\n'
    b'#ifdef BAR\n'
    b'// Standalone comment inside nested conditional that wraps cleanly at thirty-five.\n'
    b'#define X 1\n'
    b'#endif\n'
    b'#endif\n'
)
cfg_combined = (
    '[general]\nmax_line_length = 35\n'
    '[preprocessor]\nindent = after_hash\nindent_size = 2\n'
    '[comments]\nreflow = true\n'
)
out_combined = run_cstyle(combined_src, cfg_combined)
assert out_combined.startswith(b'#if FOO\n#  ifdef BAR\n// Standalone comment inside nested\n')
assert b'\n#    define X 1\n#  endif\n#endif\n' in out_combined
assert run_cstyle(out_combined, cfg_combined) == out_combined
