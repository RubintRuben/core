"""Makes the files of a release from what stands in bin/:  python tools/release.py [folder, usually dist]

  CoreSetup.exe   installs everything            update.zip   for the update button: all but the big libraries of others
  files.json      size and SHA-256 of every file; the engine compares it with its own files and downloads only when something differs
.github/workflows/release.yml runs this for every new version number that is pushed (kEngineVersionString in engine/base/base.h).
"""
import hashlib, json, os, re, struct, subprocess, sys, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = Path(sys.argv[1] if len(sys.argv) > 1 else ROOT / 'dist').resolve()
BIG = ('bin/nvngx', 'bin/amd_', 'bin/dxcompiler', 'bin/dxil', 'bin/D3D12/')  # when one of these changes the update button loads the whole setup
version = re.search(r'kEngineVersionString = "([\d.]+)"', (ROOT / 'engine/base/base.h').read_text('utf8')).group(1)
OUT.mkdir(parents=True, exist_ok=True)

files = {f'bin/{n}': ROOT / 'bin' / n for n in ('CoreEditor.exe', 'CorePlayer.exe', 'core-cli.exe', 'CoreEngine.dll', 'dxcompiler.dll', 'dxil.dll', 'nvngx_dlss.dll', 'nvngx_dlssd.dll', 'amd_fidelityfx_loader_dx12.dll', 'amd_fidelityfx_upscaler_dx12.dll', 'D3D12/D3D12Core.dll', 'lib/CoreEngine.lib')}
# The C++ runtime may be missing on the computer. It has to be as new as the compiler, so it comes from there
vs = subprocess.run([os.environ['ProgramFiles(x86)'] + '/Microsoft Visual Studio/Installer/vswhere.exe', '-latest', '-prerelease', '-all', '-products', '*', '-property', 'installationPath'], capture_output=True, text=True).stdout.split('\n')[0].strip()
crt = sorted(Path(vs).glob('VC/Redist/MSVC/*/x64/Microsoft.VC*.CRT'), key=lambda p: [int(x) for x in re.findall(r'\d+', p.parts[-3])]) if vs else []
for n in ('msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll'):
    files[f'bin/{n}'] = (crt[-1] if crt else Path(os.environ['SystemRoot']) / 'System32') / n
for pattern in ('shaders/**/*.hlsl', 'shaders/**/*.h', 'engine/**/*.h', 'docs/*.md', 'templates/**/*.*'):
    files.update({p.relative_to(ROOT).as_posix(): p for p in ROOT.glob(pattern)})
for n in ('CLAUDE.md', 'README.md', 'core.cmd', 'tools/core.ps1', 'tools/game_module.cpp', 'third_party/ninja/ninja.exe'):
    files[n] = ROOT / n
subprocess.run([str(ROOT / 'bin/core-cli.exe'), 'licenses', str(OUT / 'licenses.txt')], check=True)
files['third_party/licenses.txt'] = OUT / 'licenses.txt'
data = {k: v.read_bytes() for k, v in sorted(files.items())}

listed = {k: {'size': len(d), 'sha256': hashlib.sha256(d).hexdigest(), **({'big': True} if k.startswith(BIG) else {})} for k, d in data.items()}
text = '{\n"version": "%s",\n"files": {\n%s\n}\n}\n' % (version, ',\n'.join(f'{json.dumps(k)}: {json.dumps(v)}' for k, v in listed.items()))
(OUT / 'files.json').write_text(text, 'utf8', newline='\n')


def pack(path, names, extra=()):
    with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for n in names:
            z.writestr(n, data[n])
        for n, d in extra:
            z.writestr(n, d)


pack(OUT / 'update.zip', [k for k in data if not k.startswith(BIG)])
pack(OUT / 'full.zip', data, [('installed.json', text)])
setup = (ROOT / 'build/release/CoreSetup.exe').read_bytes()
(OUT / 'CoreSetup.exe').write_bytes(setup + (OUT / 'full.zip').read_bytes() + struct.pack('<Q', len(setup)) + b'COREZIP1')
(OUT / 'full.zip').unlink()
(OUT / 'licenses.txt').unlink()
print(f'version {version}: ' + ', '.join(f'{p.name} {p.stat().st_size / 1e6:.1f} MB' for p in sorted(OUT.iterdir()) if p.is_file()))
