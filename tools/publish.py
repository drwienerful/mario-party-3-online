"""Make the two public GitHub repos from this (private) working repo, history included.

python -I publish.py [OUT=D:\\Projects\\publish] [--only online|mods]

Each public repo = this repo's history with some paths left out, rewritten by `git filter-branch`:
- mario-party-3-online: online play (netplay mod, launcher) + the test tools and test helper mods they use.
- mario-party-3-mods:   the other mods (costume swap, Unlock All, quick start, test helpers) + their tools.
Left out of both: CLAUDE.md (our private working notes). publish/<repo>/ (README, LICENSE ...) is moved to that
repo's top folder. Commits show GitHub's no-reply email instead of the private one.
The rewrite is deterministic: running it again after new commits gives the same old commits plus the new ones, so
pushing is a normal fast-forward. Nothing here talks to GitHub: OUT\\<repo> is a local repo to check, then push.
"""
import os, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
NAME, EMAIL = 'drwien', '113379521+drwienerful@users.noreply.github.com'
PRIVATE_EMAIL_DOMAIN = '@gmail.com'

COMMON_OUT = ['CLAUDE.md']
COSTUME_TOOLS = ['tools/' + f for f in (
    'new_costume.py', 'graft.py', 'graft_test.c', 'charmodels.py', 'formskel.py', 'formtex.py', 'framesheet.py',
    'modelshot.py', 'mtnx_stick.py', 'portrait_test.c', 'retarget_test.c', 'preview_lib.c', 'lender_test.c',
    'banner_test.c', 'animgif.py')]
LEAVE_OUT = {
    'mario-party-3-online': COMMON_OUT + COSTUME_TOOLS + [
        'mods/costume_swap', 'mods/unlock_all', 'mods/quick_start', 'native/mp3_costume_swap',
        'docs/adding-a-character.md'],
    'mario-party-3-mods': COMMON_OUT + [
        'mods/netplay', 'native/mp3_netplay', 'native/mp3_online', 'tools/np_package.py', 'tools/np_test.py',
        'tools/np_launcher_pack.py', 'tools/np_launcher_test.py', 'tools/rdiff.py', 'tools/digest_cmp.py',
        'tools/publish.py', 'docs/netplay-design.md', 'docs/netplay-phase2.md', 'docs/netplay-phase3.md',
        'docs/netplay-phase4.md'],
}
SHORT = {'online': 'mario-party-3-online', 'mods': 'mario-party-3-mods'}


def tree_filter(name):
    """Run by filter-branch in each commit's checked-out tree (the current folder)."""
    for p in LEAVE_OUT[name]:
        if os.path.isdir(p):
            shutil.rmtree(p)
        elif os.path.exists(p):
            os.remove(p)
    overlay = os.path.join('publish', name)
    if os.path.isdir(overlay):
        for root, _, files in os.walk(overlay):
            for f in files:
                src = os.path.join(root, f)
                dst = os.path.relpath(src, overlay)
                if os.path.dirname(dst):
                    os.makedirs(os.path.dirname(dst), exist_ok=True)
                shutil.copy2(src, dst)
    if os.path.isdir('publish'):
        shutil.rmtree('publish')


def run(cmd, cwd, env=None):
    r = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, text=True)
    if r.returncode:
        raise SystemExit('failed: %s\n%s%s' % (' '.join(cmd), r.stdout[-2000:], r.stderr[-2000:]))
    return r.stdout


def make(name, out):
    dst = os.path.join(out, name)
    if os.path.exists(dst):
        shutil.rmtree(dst, onerror=lambda f, p, e: (os.chmod(p, 0o666), f(p)))
    run(['git', 'clone', '--no-local', '--quiet', REPO, dst], out)
    run(['git', 'remote', 'remove', 'origin'], dst)
    env = dict(os.environ, FILTER_BRANCH_SQUELCH_WARNING='1')
    me = sys.executable.replace('\\', '/')
    script = os.path.abspath(__file__).replace('\\', '/')
    env_filter = ('case "$GIT_AUTHOR_EMAIL" in *%s) export GIT_AUTHOR_NAME="%s" GIT_AUTHOR_EMAIL="%s";; esac; '
                  'case "$GIT_COMMITTER_EMAIL" in *%s) export GIT_COMMITTER_NAME="%s" GIT_COMMITTER_EMAIL="%s";; esac'
                  % (PRIVATE_EMAIL_DOMAIN, NAME, EMAIL, PRIVATE_EMAIL_DOMAIN, NAME, EMAIL))
    run(['git', 'filter-branch', '--prune-empty', '--env-filter', env_filter,
         '--tree-filter', '"%s" -I "%s" --tree-filter %s' % (me, script, name), '--', '--all'], dst, env)
    for ref in run(['git', 'for-each-ref', '--format=%(refname)', 'refs/original'], dst).split():
        run(['git', 'update-ref', '-d', ref], dst)
    run(['git', 'reflog', 'expire', '--expire=now', '--all'], dst)
    run(['git', 'gc', '--prune=now', '--quiet'], dst)
    n = run(['git', 'rev-list', '--count', 'HEAD'], dst).strip()
    files = run(['git', 'ls-files'], dst).split('\n')
    print('%s: %s commits, %d files -> %s' % (name, n, len([f for f in files if f]), dst))


def main():
    args = sys.argv[1:]
    if args[:1] == ['--tree-filter']:
        tree_filter(args[1])
        return
    only = args[args.index('--only') + 1] if '--only' in args else None
    pos = [a for a in args if not a.startswith('--') and a not in SHORT]
    out = os.path.abspath(pos[0] if pos else r'D:\Projects\publish')
    os.makedirs(out, exist_ok=True)
    for key, name in SHORT.items():
        if only in (None, key):
            make(name, out)


if __name__ == '__main__':
    main()
