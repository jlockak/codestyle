from pathlib import Path
import subprocess
import sys
import tempfile

cli = sys.argv[1]


def run_cstyle(source, config_text, lang='cpp', extra=(), expected=0):
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
        cfg = Path(directory) / 'includes.cstyle'
        cfg.write_text(config_text, encoding='utf-8')
        proc = subprocess.run(
            [cli, '--stdin', '--language', lang, '--config', str(cfg), *extra],
            input=source, capture_output=True,
        )
        assert proc.returncode == expected, (proc.returncode, proc.stderr, proc.stdout)
        return proc.stdout


src = (
    b'#include "zeta.h" // keep comment\n'
    b'#include <vector>\n'
    b'#include "Alpha.h"\n'
    b'#include <algorithm>\n'
    b'\n'
    b'#include <string>\n'
    b'#include <cstdio>\n'
    b'\n'
    b'#define FLAG 1\n'
    b'#include <memory>\n'
    b'#include <array>\n'
    b'#include MY_MACRO_HEADER\n'
    b'int main(){return 0;}\n'
)

# Default sort = preserve leaves include order untouched
assert run_cstyle(src, '[includes]\nsort = preserve\n') == run_cstyle(src, '')

# sort = blocks with group_angled = true (quoted before angled, case-insensitive within each block)
out_grouped = run_cstyle(src, '[includes]\nsort = blocks\ngroup_angled = true\n')
expected_grouped = (
    b'#include "Alpha.h"\n'
    b'#include "zeta.h" // keep comment\n'
    b'#include <algorithm>\n'
    b'#include <vector>\n'
    b'\n'
    b'#include <cstdio>\n'
    b'#include <string>\n'
    b'\n'
    b'#define FLAG 1\n'
    b'#include <array>\n'
    b'#include <memory>\n'
    b'#include MY_MACRO_HEADER\n'
    b'int main()\n{\n    return 0;\n}\n'
)
assert out_grouped == expected_grouped, out_grouped
assert run_cstyle(out_grouped, '[includes]\nsort = blocks\ngroup_angled = true\n') == expected_grouped

# group_angled = false sorts quoted and angled together alphabetically
out_flat = run_cstyle(src, '[includes]\nsort = blocks\ngroup_angled = false\n')
expected_flat = (
    b'#include <algorithm>\n'
    b'#include "Alpha.h"\n'
    b'#include <vector>\n'
    b'#include "zeta.h" // keep comment\n'
    b'\n'
    b'#include <cstdio>\n'
    b'#include <string>\n'
    b'\n'
    b'#define FLAG 1\n'
    b'#include <array>\n'
    b'#include <memory>\n'
    b'#include MY_MACRO_HEADER\n'
    b'int main()\n{\n    return 0;\n}\n'
)
assert out_flat == expected_flat, out_flat
assert run_cstyle(out_flat, '[includes]\nsort = blocks\ngroup_angled = false\n') == expected_flat

# Combined with preprocessor after_hash, comment reflow, cstyle:off, and --lines
combo = (
    b'#if USE_STD\n'
    b'#include <vector>\n'
    b'#include <algorithm>\n'
    b'#endif\n'
    b'// cstyle:off\n'
    b'#include "b.h"\n'
    b'#include "a.h"\n'
    b'// cstyle:on\n'
    b'// A long standalone comment that should wrap at thirty-five columns.\n'
    b'#include "z.h"\n'
    b'#include "m.h"\n'
)
combo_cfg = (
    '[general]\nmax_line_length = 35\n'
    '[preprocessor]\nindent = after_hash\nindent_size = 2\n'
    '[comments]\nreflow = true\n'
    '[includes]\nsort = blocks\n'
)
out_combo = run_cstyle(combo, combo_cfg)
assert b'#if USE_STD\n#  include <algorithm>\n#  include <vector>\n#endif\n' in out_combo, out_combo
assert b'// cstyle:off\n#include "b.h"\n#include "a.h"\n// cstyle:on\n' in out_combo, out_combo
assert b'\n#include "m.h"\n#include "z.h"\n' in out_combo, out_combo
assert run_cstyle(out_combo, combo_cfg) == out_combo

# Range formatting only sorts includes inside --lines
ranged = run_cstyle(
    b'#include "b.h"\n#include "a.h"\n\n#include "d.h"\n#include "c.h"\n',
    '[includes]\nsort = blocks\n',
    extra=('--lines', '4:5'),
)
assert ranged == b'#include "b.h"\n#include "a.h"\n\n#include "c.h"\n#include "d.h"\n', ranged

# Invalid value rejected
run_cstyle(src, '[includes]\nsort = invalid\n', expected=2)
