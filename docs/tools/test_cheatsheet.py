"""Exercise the build gate on a disposable copy of the published guide."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


class SheetBuild(unittest.TestCase):
    def test_build_and_stale_outputs(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as tmp:
            repo = Path(tmp)
            for name in ('docs/tools/cheatsheet.py', 'kern/vsurface/panel.cpp',
                         'kern/ui/assets/fonts/Inter-Medium.ttf', 'kern/ui/assets/fonts/Inter-Bold.ttf'):
                (repo / name).parent.mkdir(parents=True, exist_ok=True)
                shutil.copy(root / name, repo / name)
            source = repo / 'docs/cheatsheet'
            shutil.copytree(root / 'docs/cheatsheet', source)

            def run(*args):
                return subprocess.run([sys.executable, 'docs/tools/cheatsheet.py', *args],
                                      cwd=repo, capture_output=True, text=True)

            out = repo / 'build/guide'
            result = run('--build', str(out))
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for name in ('bindings.md', 'kern-cheatsheet-1-panel.svg', 'kern-cheatsheet.pdf'):
                path = source / name
                original = path.read_bytes()
                if name.endswith('.pdf'):
                    self.assertEqual((out / name).read_bytes(), original)
                else:
                    self.assertEqual((out / name).read_text(encoding='utf-8'), path.read_text(encoding='utf-8'))
                path.write_bytes(original + b'stale')
                self.assertNotEqual(run('--check').returncode, 0)
                self.assertEqual(path.read_bytes(), original + b'stale')
                path.write_bytes(original)
            (source / 'kern-cheatsheet.pdf').unlink()
            self.assertNotEqual(run('--build', str(out)).returncode, 0)


if __name__ == '__main__':
    unittest.main()
