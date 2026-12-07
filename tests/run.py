"""Build and run the existing rename and native boundary checks."""
from pathlib import Path
import argparse
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
parser = argparse.ArgumentParser()
parser.add_argument('--sdk', type=Path, default=ROOT / 'sdk/include')
args = parser.parse_args()
sdk = args.sdk.resolve()
subprocess.run([sys.executable, str(ROOT / 'build.py'), '--sdk', str(sdk)], check=True)
subprocess.run([sys.executable, str(ROOT / 'tests/check_rename.py')], check=True)
gcc = shutil.which('gcc')
assert gcc, 'Installed MinGW gcc not found'
output = ROOT / 'out/tests/check_native.exe'
output.parent.mkdir(parents=True, exist_ok=True)
subprocess.run([gcc, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-I', str(sdk),
                str(ROOT / 'tests/check_native.c'), '-o', str(output), '-lkernel32', '-lm'], check=True)
subprocess.run([str(output)], check=True)
print('PASS NameChanger build, Lua request flow, native input, UI intents and lifecycle')
