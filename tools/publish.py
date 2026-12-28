"""New version of the engine:  core.cmd publish 0.3.0 "What is new" ["more" ...]      without a version: uploads the sources only

Writes the version and the changelog, copies the sources to the clone of the repository, commits and pushes. GitHub builds the release from it.
"""
import filecmp, os, re, shutil, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
REPO = Path(os.environ.get('CORE_REPOSITORY', Path.home() / 'Documents/GitHub/core'))
WHAT = ['.github', '.gitignore', 'CHANGELOG.md', 'CLAUDE.md', 'CMakeLists.txt', 'README.md', 'cmake', 'core.cmd', 'docs', 'editor', 'engine', 'runtime', 'samples', 'shaders', 'templates', 'tests', 'tools']
SKIP = {'.core', '__pycache__', 'build', 'shots'}


def git(*a, **k):
    return subprocess.run(['git', '-C', str(REPO), '-c', 'core.safecrlf=false', *a], check=True, text=True, encoding='utf8', **k)


def sources(base):
    for w in WHAT:
        p = base / w
        for f in ([p] if p.is_file() else p.rglob('*') if p.is_dir() else []):
            r = f.relative_to(base)
            if f.is_file() and not SKIP & set(r.parts) and f.suffix not in ('.pdb', '.ilk', '.pyc'):
                yield r


def main():
    version, news = (sys.argv[1], sys.argv[2:]) if len(sys.argv) > 1 else ('', [])
    if not (REPO / '.git').exists():
        sys.exit(f'no repository in {REPO}; set CORE_REPOSITORY')
    if version:
        if not re.fullmatch(r'\d+\.\d+\.\d+', version):
            sys.exit('the version looks like 0.3.0')
        f = ROOT / 'engine/base/base.h'
        f.write_bytes(re.sub(rb'(kEngineVersionString = ")[\d.]+', lambda m: m.group(1) + version.encode(), f.read_bytes()))
        log = ROOT / 'CHANGELOG.md'
        t = log.read_text('utf8')
        if f'## {version}\n' not in t:
            log.write_text(t.replace('# Changes\n', f'# Changes\n\n## {version}\n\n' + '\n'.join(f'- {n}' for n in news or ['Improvements']) + '\n', 1), 'utf8', newline='\n')
    git('pull', '--ff-only')
    mine = set(sources(ROOT))
    for r in set(sources(REPO)) - mine:
        (REPO / r).unlink()
    for r in mine:
        a, b = ROOT / r, REPO / r
        if a.stat().st_size > 95e6:
            sys.exit(f'{r} is too big for GitHub')
        if not b.exists() or not filecmp.cmp(a, b, False):
            b.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(a, b)
    git('add', '-A')
    if not git('status', '--porcelain', capture_output=True).stdout:
        print('nothing has changed')
    else:
        git('commit', '-q', '-m', f'Core Engine {version}' if version else news[0] if news else 'Work on the engine', *(['-m', os.environ['CORE_COMMIT_TRAILER']] if os.environ.get('CORE_COMMIT_TRAILER') else []))
    if '--local' not in sys.argv and not os.environ.get('CORE_NO_PUSH'):
        git('push', 'origin', 'HEAD')
        print('uploaded' + (', GitHub builds the release now: a few minutes' if version else ''))


main()
