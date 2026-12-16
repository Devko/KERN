"""Handwritten pretend files only. Run on a disposable host directory."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

PROBE = Path(__file__).with_name("probe.sh")


class Probe(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / "OWNER SECRET"
        self.root.mkdir()
        self.prog = self.root / "private kit.XpM"
        self.prog.write_text("""<?xml version="1.0"?>
<Program type="private type"><Instruments>
<Instrument number="72"><Layers><Layer number="1">
<SampleFile>folder/PRIVATE.wav</SampleFile>
<Volume>0.123456</Volume><Pan>-0.56</Pan><VelocityStart>12</VelocityStart>
<PrivateField>private value</PrivateField>
</Layer></Layers></Instrument></Instruments></Program>""")

    def probe(self, *args):
        before = {p: p.lstat().st_mtime_ns for p in self.root.rglob('*')}
        r = subprocess.run(['sh', str(PROBE), *args], text=True, capture_output=True, timeout=5)
        self.assertEqual(before, {p: p.lstat().st_mtime_ns for p in self.root.rglob('*')})
        self.assertEqual(r.stderr, '')
        for value in ('private', 'secret', '123456', str(self.root.parent), '0.56', '.wav'):
            self.assertNotIn(value, r.stdout.lower())
        return r.stdout

    def test_powershell_transport(self):
        # Get-Content -Raw sends the LF script followed by a Windows newline.
        result = subprocess.run(['sh', '-s', '--', 'plain', str(self.prog)],
                                input=PROBE.read_bytes() + b'\r\n', capture_output=True, timeout=5)
        self.assertIn(b'SM32 plain schema', result.stdout)
        self.assertEqual(result.returncode, 0)

    def test_inventory(self):
        (self.root / 'PRIVATE.WAV').touch()
        (self.root / 'PRIVATE.xpj').touch()
        (self.root / 'private.xpm').symlink_to(self.prog)
        (self.root / 'private.dir').symlink_to(self.root)
        os.mkfifo(self.root / 'pipe.xpm')
        self.assertIn('xpm=1 wav=1', self.probe('inventory', self.root))
        self.assertIn('not supported', self.probe('plain', self.root / 'private.xpm'))
        self.assertIn('not supported', self.probe('plain', self.root / 'private.dir' / self.prog.name))
        self.assertIn('not supported', self.probe('plain', self.root / 'pipe.xpm'))
        self.assertIn('not supported', self.probe('plain', self.root / 'PRIVATE.xpj'))
        self.assertIn('not supported', self.probe('unsupported', self.prog))

    def test_shape(self):
        out = self.probe('plain', self.prog)
        self.assertIn('/Program/Instruments/Instrument/Layers/Layer/SampleFile relative-wav', out)
        self.assertIn('/Instrument/@number integer', out)
        self.assertIn('/VelocityStart integer', out)
        self.assertIn('/Volume decimal', out)
        self.assertIn('/Pan decimal', out)

    def test_invalid(self):
        for text in ('', 'bad', '<!DOCTYPE private><Program/>', '<Program><Layer></Program>',
                     '<Program><SampleFile>private', '<Program>' + 'x'*1100000 + '</Program>'):
            self.prog.write_text(text)
            self.assertEqual('SM32 not supported', self.probe('plain', self.prog).strip())


if __name__ == '__main__':
    unittest.main()
