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
