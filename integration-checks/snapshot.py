import json
import os
import subprocess
import sys
from pathlib import Path

base = Path(__file__).resolve().parent.parent
os.environ['GIT_OPTIONAL_LOCKS'] = '0'

def git(repo, *args):
    return subprocess.check_output(['git', '-C', str(repo), *args])

def inventory(path):
    paths = [path]
    if path.is_dir():
        paths += sorted(x for x in path.rglob('*') if x.is_file())
    return {str(x.relative_to(base)): [s.st_size, s.st_mtime_ns] for x in paths if x.exists() for s in [x.stat()]}

stage = sys.argv[1]
result = {}
for repo_name in ('atrium-desktop', 'notify-work'):
    repo = base / repo_name
    idx = repo / git(repo, 'rev-parse', '--git-path', 'index').decode().strip()
    result[repo_name + ' index'] = inventory(idx)
    (base / 'integration-checks' / f'{repo_name}.{stage}.index').write_bytes(idx.read_bytes())
    if repo_name == 'notify-work':
        for path in git(repo, 'status', '--porcelain=v1', '-z').decode().split('\0'):
            if path:
                result.update(inventory(repo / path[3:]))
        (base / 'integration-checks' / f'notify-work.{stage}.diff').write_bytes(git(repo, 'diff', '--binary', '--no-ext-diff', '--no-color'))
for pat in ('dist/Atrium', 'dist/*.zip', 'native/build/win-x64'):
    for path in (base / 'atrium-desktop').glob(pat):
        result.update(inventory(path))
(base / 'integration-checks' / f'protected.{stage}.json').write_text(json.dumps(result, indent=1, sort_keys=True) + '\n', encoding='utf-8')
print(f'{stage}: {len(result)} protected entries')
