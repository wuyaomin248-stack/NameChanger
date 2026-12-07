"""Build the independent NameChanger package with the installed MinGW compiler."""
from pathlib import Path
import argparse
import ctypes
import hashlib
import json
import re
import shutil
import subprocess
import pefile

ROOT = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--sdk', type=Path, default=ROOT / 'sdk/include')
    args = parser.parse_args()
    assert (args.sdk / 'cabbird/sdk/cabbird_sdk.h').is_file(), 'Provide --sdk with public headers'
    gcc = shutil.which('gcc')
    assert gcc, 'Installed MinGW gcc not found'
    source = (ROOT / 'plugin.c').read_text(encoding='utf-8')
    manifest = json.loads((ROOT / 'manifest.json').read_text(encoding='utf-8'))
    assert manifest['id'] == 'local.name-changer' and manifest['version'] == '0.1.1'
    assert 'sv("0.1.1")' in source
    catalog = json.loads((ROOT / 'locales/zh-CN.json').read_text(encoding='utf-8'))
    assert catalog['schemaVersion'] == 1 and catalog['locale'] == 'zh-CN'
    messages = catalog['messages']
    keys = re.findall(r'"([^"]+)"', re.search(r'keys\[WORDS\]=\{(.*?)\};', source, re.S)[1])
    fallbacks = re.findall(r'"([^"]+)"', re.search(r'fallbacks\[WORDS\]=\{(.*?)\};', source, re.S)[1])
    assert len(keys) == len(fallbacks)
    for key, english in zip(keys, fallbacks):
        assert key in messages, key
        assert set(re.findall(r'\{[0-7]\}', english)) == set(re.findall(r'\{[0-7]\}', messages[key])), key
    for key, value in messages.items():
        assert re.fullmatch(r'[a-z0-9_.-]{1,255}', key) and isinstance(value, str) and value and '。' not in value, key
        assert not re.search(r'(?<!\{)\{(?![0-7]\}|\{)|(?<![0-7{])\}(?!\})', value), key
    assert not re.search(r'[\u4e00-\u9fff]', source)
    script = (ROOT / 'rename.lua').read_text(encoding='utf-8')
    (ROOT / 'rename_script.h').write_text('/* Generated from rename.lua. */\nstatic const char rename_script[]=\n' +
        '\n'.join(json.dumps(line) for line in script.splitlines(keepends=True)) + ';\n', encoding='utf-8', newline='\n')
    inputs = {str(p): hashlib.sha256(p.read_bytes()).hexdigest()
              for p in [ROOT / name for name in ('plugin.c', 'lua_bridge.h', 'rename.lua', 'rename_script.h', 'manifest.json', 'locales/zh-CN.json')]}
    out = ROOT / 'out/NameChanger'
    out.mkdir(parents=True, exist_ok=True)
    subprocess.run([gcc, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-shared', '-nostartfiles',
        '-Wl,--entry,0,--no-insert-timestamp,--image-base,0x1d1000000', '-static-libgcc',
        '-I', str(args.sdk), str(ROOT / 'plugin.c'), '-o', str(out / 'plugin.dll'),
        '-lkernel32', '-lmsvcrt', '-lm'], check=True)
    with pefile.PE(str(out / 'plugin.dll')) as pe:
        assert pe.FILE_HEADER.Machine == 0x8664
        assert pe.OPTIONAL_HEADER.AddressOfEntryPoint == 0
        assert pe.OPTIONAL_HEADER.DATA_DIRECTORY[9].VirtualAddress == 0
        assert [symbol.name for symbol in pe.DIRECTORY_ENTRY_EXPORT.symbols] == [b'CabbirdPluginEntryV1']
        for imp in pe.DIRECTORY_ENTRY_IMPORT:
            name = imp.dll.decode()
            assert name.lower() in {'kernel32.dll', 'msvcrt.dll'} or name.lower().startswith('api-ms-win-crt-'), name
            dll = ctypes.WinDLL(name, winmode=0x800)
            for symbol in imp.imports:
                assert symbol.name
                getattr(dll, symbol.name.decode())
    shutil.copyfile(ROOT / 'manifest.json', out / 'manifest.json')
    shutil.copytree(ROOT / 'locales', out / 'locales', dirs_exist_ok=True)
    for name, digest in inputs.items():
        assert hashlib.sha256(Path(name).read_bytes()).hexdigest() == digest, name
    result = {'version': manifest['version'], 'package': str(out), 'strict_compile': 'passed',
              'pe_imports_exports': 'passed', 'localization': 'passed', 'inputs': inputs,
              'dll_bytes': (out / 'plugin.dll').stat().st_size,
              'dll_sha256': hashlib.sha256((out / 'plugin.dll').read_bytes()).hexdigest()}
    (ROOT / 'out/build-result.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    print(json.dumps({k: v for k, v in result.items() if k != 'inputs'}, indent=2))


if __name__ == '__main__':
    main()
