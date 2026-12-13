import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile

cli, standard = (Path(item).resolve() for item in sys.argv[1:])
source = b'int f(int x){return x+1;}'
formatted = b'int f(int x)\n{\n    return x + 1;\n}\n'

with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
    cwd = Path(directory)
    outer = cwd / '.cstyle'
    outer.write_text('[general]\nindent_size = 8\n')
    sub = cwd / 'folder with spaces'
    sub.mkdir()
    config = sub / '.cstyle'
    config.write_text('[general]\nindent_size = 2\n')
    messy = sub / 'a file.cpp'
    messy.write_bytes(source)
    clean = sub / 'b.cpp'
    clean.write_bytes(formatted.replace(b'    ', b'  '))

    def run(*args, expected=0, data=None, at=cwd):
        process = subprocess.run([str(cli), *map(str, args)], input=data,
                                 stdout=subprocess.PIPE, stderr=subprocess.PIPE, cwd=at)
        assert process.returncode == expected, (args, process.returncode, process.stdout, process.stderr)
        return process

    all_styles = (
        'allman', 'kr', 'compact', 'stroustrup', 'gnu', 'linux',
        'google', 'llvm', 'microsoft', 'webkit', 'jsf',
    )
    styles = standard.parent / 'styles'
    help_output = run('--help').stdout
    assert b'Usage: cstyle' in help_output and b'--generate-config' in help_output
    assert run('--version').stdout == b'CStyle 1.0.0\n'
    assert run('--help', '--version', expected=2).returncode == 2
    assert run('--generate-config').stdout == (styles / 'allman.cstyle').read_bytes()
    assert run('--list-styles').stdout == ('\n'.join(all_styles) + '\n').encode()
    run('--style', 'missing', '--stdin', expected=2)
    run('--style', 'allman', '--config', outer, messy, expected=2)
    run('--strict', '--style', 'allman', messy, expected=2)
    run('--list-styles', '--style', 'allman', expected=2)
    for invalid in ('[wrapping]\nfunction_parameters = sometimes\n',
                    '[wrapping]\ncall_arguments_max_inline = -1\n'):
        invalid_config = cwd / 'invalid.cstyle'
        invalid_config.write_text(invalid)
        run('--config', invalid_config, messy, expected=2)
    with tempfile.TemporaryDirectory() as unrelated:
        outside = Path(unrelated)
        (outside / '.cstyle').write_text('invalid configuration')
        for style in all_styles:
            generated = run('--style', style, '--generate-config', at=outside).stdout
            assert generated == (styles / f'{style}.cstyle').read_bytes()
            config_copy = outside / f'{style}.cstyle'
            config_copy.write_bytes(generated)
            samples = [
                ('c', b'int f(int*p){if(*p){return read(p);}return 0;}'),
                ('cpp', b'int f(const int&r){auto fn=[&](){return r;};if(r){return fn();}return 0;}'),
            ]
            for language, example in samples:
                args = ('--stdin', '--language', language)
                direct = run('--style', style, *args, data=example, at=outside).stdout
                from_file = run('--config', config_copy, *args, data=example, at=outside).stdout
                assert direct == from_file
                assert run('--style', style, '--check', *args, data=direct, at=outside).returncode == 0
                assert run('--config', config_copy, '--check', *args, data=direct, at=outside).returncode == 0

        control = b'int f(int x){if(x) return 1; return 0;}'
        allman = run('--style', 'allman', '--stdin', '--language', 'c', data=control, at=outside).stdout
        jsf = run('--style', 'jsf', '--stdin', '--language', 'c', data=control, at=outside).stdout
        assert b'    if (x)\n        return 1;\n' in allman
        assert b'    if (x)\n    {\n        return 1;\n    }\n' in jsf

        webkit = run('--style', 'webkit', '--stdin', '--language', 'cpp', at=outside,
                     data=b'struct S{int x;}; int f(int x){if(x){return 1;} return 0;}').stdout
        assert b'struct S {\n' in webkit
        assert b'int f(int x)\n{\n    if (x) {\n' in webkit

    inherited = cwd / 'inherited.cstyle'
    expanded = cwd / 'expanded.cstyle'
    for base_name in ('compact', 'jsf', 'google'):
        inherited.write_text(f'[wrapping]\nfunction_parameters = always\n'
                             f'[general]\nmax_line_length = 90\nbased_on = {base_name}\n')
        flattened = run('--generate-config', '--config', inherited).stdout
        assert b'based_on' not in flattened and b'max_line_length = 90\n' in flattened
        assert b'function_parameters = always\n' in flattened
        expanded.write_bytes(flattened)
        assert run('--generate-config', '--config', expanded).stdout == flattened
        samples = [('c', source), ('cpp', b'int f(const int&r){auto fn=[&](){return r;};if(r){return fn();}return 0;}')]
        for lang, example in samples:
            direct = run('--config', inherited, '--stdin', '--language', lang, data=example).stdout
            assert run('--config', expanded, '--stdin', '--language', lang, data=example).stdout == direct
            run('--check', '--config', expanded, '--stdin', '--language', lang, data=direct)
    for contents in ('[general]\nbased_on = unknown\n',
                     '[general]\nbased_on = kr\nbased_on = allman\n',
                     '[general]\nmax_line_length = 90\nbased_on = kr\nmax_line_length = 100\n'):
        inherited.write_text(contents)
        assert not run('--config', inherited, '--generate-config', expected=2).stdout
    run('--style', 'kr', '--config', expanded, '--generate-config', expected=2)

    assert run(messy).stdout == clean.read_bytes()
    assert b'\n        return' in run('--config', outer, messy).stdout
    assert b'\n        return' in run('--stdin', '--strict', data=source).stdout
    assert run('--stdin', '--strict', data=source, at=sub).stdout == clean.read_bytes()
    changes = run('--check', '--strict', '--recursive', sub, expected=1)
    assert b'a file.cpp' in changes.stderr and b'b.cpp' not in changes.stderr
    patch = run('--diff', messy, expected=1).stdout
    assert patch.startswith(b'--- a/') and b'@@ -1,1 +1,4 @@' in patch
    assert b'\\ No newline at end of file\n' in patch
    assert messy.read_bytes() == source

    odd = sub / 'source.data'
    odd.write_bytes(source)
    assert run('--language', 'c', odd).stdout == clean.read_bytes()
    run('--language', 'c', '--check', '--recursive', sub, expected=1)

    bad = sub / 'invalid.cpp'
    bad.write_bytes(b'int f(){')
    run('--check', '--recursive', sub, expected=3)
    run('--in-place', bad, expected=3)
    assert bad.read_bytes() == b'int f(){'
    bad.unlink()

    for invalid in ('[general]\nindent_size = 1\nindent_size = 2\n',
                    '[general]\nwrong = 1\n', '[general]\nindent_size = 0\n'):
        config.write_text(invalid)
        run('--in-place', clean, messy, expected=2)
        assert messy.read_bytes() == source
    config.write_text('[general]\nindent_size = 2\n')
    run('--check', '--in-place', messy, expected=2)
    run('--config', sub / 'absent', '--in-place', messy, expected=2)

    before = clean.stat().st_mtime_ns
    messy.chmod(stat.S_IREAD)
    run('--in-place', messy, expected=3)
    assert messy.read_bytes() == source
    messy.chmod(stat.S_IREAD | stat.S_IWRITE)
    if os.name == 'nt':
        import ctypes
        from ctypes import wintypes
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        kernel.CreateFileW.restype = wintypes.HANDLE
        kernel.CreateFileW.argtypes = (wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                       wintypes.LPVOID, wintypes.DWORD, wintypes.DWORD,
                                       wintypes.HANDLE)
        kernel.CloseHandle.argtypes = (wintypes.HANDLE,)
        handle = kernel.CreateFileW(str(messy), 0x80000000, 3, None, 3, 0, None)
        assert handle != wintypes.HANDLE(-1).value
        try:
            assert b'cannot replace' in run('--in-place', messy, expected=3).stderr
        finally:
            kernel.CloseHandle(handle)
        assert messy.read_bytes() == source
        assert not list(sub.glob('.cstyle-*.tmp'))

    run('--in-place', '--recursive', sub)
    assert messy.read_bytes() == clean.read_bytes()
    assert clean.stat().st_mtime_ns == before
    run('--check', '--recursive', sub)

    if os.name != 'nt':
        link = sub / 'link.cpp'
        link.symlink_to(messy)
        run('--in-place', link, expected=3)
        assert link.is_symlink()

    # Lookup beyond the test directory must not find a project config.
    outer.unlink()
    config.unlink()
    run('--strict', '--config', cwd / 'missing', messy, expected=2)
    if not any((parent / '.cstyle').exists() for parent in cwd.parents):
        run('--strict', '--stdin', data=source, expected=2)

    # Work item 02: shared stdin contract (--stdin-filename PATH).
    run('--stdin-filename', 'foo.cpp', 'foo.cpp', expected=2)
    contract_root = cwd / 'contract root' / 'café_α'
    contract_nested = contract_root / 'nested'
    contract_nested.mkdir(parents=True)
    (contract_root / '.cstyle').write_text('[general]\nindent_size = 2\n')
    (contract_nested / '.cstyle').write_text('[general]\nindent_size = 4\n')

    # Unsaved stdin differs from disk: disk hash and mtime stay unchanged.
    disk_file = contract_nested / 'on disk.cpp'
    disk_bytes = b'// keep disk intact\nint on_disk(){return 1;}\n'
    disk_file.write_bytes(disk_bytes)
    disk_mtime = disk_file.stat().st_mtime_ns
    unsaved_input = '// café α 😀 prefix\r\nint fn()\r\n{\nint a=1;\nint b=2;\r\n}\r\n'.encode('utf-8')
    out = run('--stdin', '--stdin-filename', disk_file, '--strict', data=unsaved_input).stdout
    assert b'    int a = 1;\n    int b = 2;\n' in out
    assert disk_file.read_bytes() == disk_bytes
    assert disk_file.stat().st_mtime_ns == disk_mtime
    crlf_out = run('--stdin', '--stdin-filename', disk_file, '--strict',
                   data=b'// crlf comment\r\nint fn()\r\n{\r\nint a=1;\r\n}\r\n').stdout
    assert crlf_out == b'// crlf comment\r\nint fn()\n{\n    int a = 1;\n}\n'

    # Non-ASCII prefix before range selection (--lines and UTF-8 --offset/--length).
    ranged_line = run('--stdin', '--stdin-filename', disk_file, '--strict', '--lines', '4:4', data=unsaved_input).stdout
    assert ranged_line == '// café α 😀 prefix\r\nint fn()\r\n{\n    int a = 1;\nint b=2;\r\n}\r\n'.encode('utf-8')
    utf8_offset = unsaved_input.index(b'int b=2;')
    ranged_bytes = run('--stdin', '--stdin-filename', disk_file, '--strict',
                       '--offset', str(utf8_offset), '--length', '7', data=unsaved_input).stdout
    assert ranged_bytes == '// café α 😀 prefix\r\nint fn()\r\n{\nint a=1;\n    int b = 2;\r\n}\r\n'.encode('utf-8')

    # Missing logical file and nonexistent logical subdirectory inherit nearest ancestor config.
    missing_rel = Path('contract root') / 'café_α' / 'does_not_exist' / 'new_file.cpp'
    missing_out = run('--stdin', '--stdin-filename', missing_rel, '--strict', data=b'int f(){return 1;}\n').stdout
    assert missing_out == b'int f()\n{\n  return 1;\n}\n'
    assert not (cwd / missing_rel).exists()

    # Ambiguous header: defaults to C++ unless --language c overrides it.
    header_file = contract_nested / 'ambig.h'
    cpp_hdr = b'template<typename T> T id(T x){return x;}\n'
    assert b'template <typename T>' in run('--stdin', '--stdin-filename', header_file, data=cpp_hdr).stdout
    assert b'template < typename T >' in run('--stdin', '--stdin-filename', header_file, '--language', 'c', data=cpp_hdr).stdout

    # Unknown extension requires --language.
    run('--stdin', '--stdin-filename', contract_nested / 'notes.txt', data=b'int x=1;\n', expected=3)

    # Refusal preserves disk file and emits filename-located diagnostic on stderr.
    refused = run('--stdin', '--stdin-filename', disk_file, '--strict', data=b'int bad(){return 1+;}\n', expected=3)
    assert b'on disk.cpp:1:' in refused.stderr
    assert disk_file.read_bytes() == disk_bytes
    assert disk_file.stat().st_mtime_ns == disk_mtime
