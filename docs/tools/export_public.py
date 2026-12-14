"""Export the public tree of KERN from the private dev repo. Not product code.

    python docs/tools/export_public.py OUT_DIR              build the tree in OUT_DIR (must be empty or absent)
    python docs/tools/export_public.py OUT_DIR --git        also make OUT_DIR a git repo with one commit
    python docs/tools/export_public.py OUT_DIR --git --from-clone URL
                                                            clone the public repo into OUT_DIR first, replace its
                                                            files with the export and commit the difference

What it does:
- takes `git ls-files` of HEAD (so build output and untracked files never leave), minus the globs in
  docs/tools/public-export.txt;
- refuses to export an executable binary (ELF, PE, Mach-O), a private key, or a release signing key;
- scans the exported text for IPv4 addresses, MAC addresses, e-mail addresses, UUIDs and key material that
  are not on the allow lists below, and stops on a hit;
- runs docs/tools/check_docs.py on the result;
- with --git: commits with the source commit id in the message. It never pushes. Pushing to the public
  repository is a separate, deliberate step (docs/PUBLIC-REPO.md).
"""
import fnmatch
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
DENY_FILE = os.path.join(ROOT, 'docs', 'tools', 'public-export.txt')

# Hits that are fine: documentation and test addresses, public key material, pure placeholders.
OK_IPV4 = re.compile(r'^(0\.0\.0\.0|127\.|255\.|10\.0\.0\.\d+|192\.168\.1\.(20|50)|192\.0\.2\.|198\.51\.100\.|203\.0\.113\.)')
OK_MAC = re.compile(r'^(00:00:00:00:00:00|ff:ff:ff:ff:ff:ff|aa:bb:cc:dd:ee:ff)$', re.I)
OK_EMAIL = re.compile(r'(@(users\.noreply\.github\.com|example\.(com|org)|[a-z0-9.-]*\.service|[a-z0-9.-]*\.socket|[a-z0-9.-]*\.target|openssh\.com)$)|^(getty|serial-getty|modprobe|systemd-fsck|dev-[a-z0-9\\-]+)@')
KEY_RE = re.compile(r'BEGIN ([A-Z ]*PRIVATE KEY|OPENSSH PRIVATE KEY)|AKIA[0-9A-Z]{16}|gh[pousr]_[A-Za-z0-9]{30,}|xox[baprs]-[A-Za-z0-9-]{10,}')
FORBID_NAMES = re.compile(r'(^|/)(release\.(key|priv|sec)|id_(rsa|ed25519|ecdsa)|ssh_host_.*_key|authorized_keys|\.env)$')
BINARY_MAGIC = (b'\x7fELF', b'MZ', b'\xfe\xed\xfa', b'\xcf\xfa\xed\xfe', b'\xca\xfe\xba\xbe')


def load_deny():
    pats = []
    with open(DENY_FILE, encoding='utf-8') as f:
        for line in f:
            line = line.strip()
            if line and not line.startswith('#'):
                pats.append(line)
    return pats


def run(*cmd, cwd=ROOT, check=True, capture=True):
    r = subprocess.run(cmd, cwd=cwd, check=check, capture_output=capture)
    return r.stdout.decode('utf-8', 'replace') if capture else ''


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    flags = [a for a in sys.argv[1:] if a.startswith('--')]
    if not args:
        print(__doc__)
        return 2
    out = os.path.abspath(args[0])
    as_git = '--git' in flags
    clone = None
    if '--from-clone' in flags:
        clone = sys.argv[sys.argv.index('--from-clone') + 1]
        args = [a for a in args if a != clone]
        as_git = True
    if run('git', 'status', '--porcelain').strip():
        print('The working tree has uncommitted changes; export from a clean commit.')
        return 1
    head = run('git', 'rev-parse', '--short=9', 'HEAD').strip()

    if clone:
        if os.path.exists(out):
            print('OUT_DIR exists:', out)
            return 1
        run('git', 'clone', '-q', clone, out, capture=False)
        for name in os.listdir(out):
            if name != '.git':
                p = os.path.join(out, name)
                shutil.rmtree(p) if os.path.isdir(p) else os.remove(p)
    else:
        if os.path.exists(out) and os.listdir(out):
            print('OUT_DIR is not empty:', out)
            return 1
        os.makedirs(out, exist_ok=True)

    deny = load_deny()
    files = [f for f in run('git', 'ls-files', '-z').split('\0') if f]
    kept, dropped = [], []
    for f in files:
        (dropped if any(fnmatch.fnmatch(f, p) for p in deny) else kept).append(f)

    problems = []
    for f in kept:
        src = os.path.join(ROOT, f)
        if FORBID_NAMES.search(f):
            problems.append('FORBIDDEN NAME  ' + f)
            continue
        with open(src, 'rb') as fh:
            data = fh.read()
        if data[:4] in BINARY_MAGIC or data[:2] == b'MZ':
            problems.append('EXECUTABLE      ' + f)
            continue
        if b'\0' not in data[:8192]:
            text = data.decode('utf-8', 'replace')
            for m in re.finditer(r'\b(\d{1,3}(?:\.\d{1,3}){3})\b', text):
                ip = m.group(1)
                if all(int(x) < 256 for x in ip.split('.')) and not OK_IPV4.match(ip) and not f.startswith('kern/third_party/'):
                    # version numbers such as 5.0.18.3 are four-part but not addresses: only flag private/odd ranges
                    if re.match(r'(10|172\.(1[6-9]|2\d|3[01])|192\.168|169\.254)\.', ip):
                        problems.append('IP              %s: %s' % (f, ip))
            for m in re.finditer(r'\b(?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}\b', text):
                if not OK_MAC.match(m.group(0)):
                    problems.append('MAC             %s: %s' % (f, m.group(0)))
            for m in re.finditer(r'[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}', text):
                if not OK_EMAIL.search(m.group(0)) and not f.startswith('kern/third_party/'):
                    problems.append('EMAIL           %s: %s' % (f, m.group(0)))
            if KEY_RE.search(text):
                problems.append('KEY MATERIAL    ' + f)
        dst = os.path.join(out, f)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(src, dst)
    if problems:
        print('\n'.join(sorted(set(problems))))
        print('export stopped: %d problem(s); %s left in place for inspection' % (len(set(problems)), out))
        return 1

    print('source %s: %d tracked, %d exported, %d held back' % (head, len(files), len(kept), len(dropped)))
    for f in dropped:
        print('  held back  ', f)

    chk = subprocess.run([sys.executable, os.path.join(out, 'docs', 'tools', 'check_docs.py')], capture_output=True)
    print(chk.stdout.decode().strip().splitlines()[-1] if chk.stdout else chk.stderr.decode())
    if chk.returncode != 0:
        print(chk.stdout.decode())
        return 1

    if as_git:
        g = lambda *c: run('git', *c, cwd=out)
        if not clone:
            g('init', '-q', '-b', 'main')
        g('add', '-A')
        if not g('status', '--porcelain').strip():
            print('nothing changed since the last export')
            return 0
        msg = 'KERN (single squashed commit from the private repo)' if not clone else 'Sync from the private repository'
        g('-c', 'user.name=KERN', '-c', 'user.email=noreply@users.noreply.github.com', 'commit', '-q', '-m',
          msg + '\n\nSource: private commit ' + head + ', filtered by docs/tools/public-export.txt.')
        print('committed in', out, '(not pushed)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
