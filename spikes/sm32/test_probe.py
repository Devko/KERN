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

    def test_runtime_volume(self):
        usb = self.root / 'Samples/USB'
        pack = usb / 'secret volume/Expansions'
        pack.mkdir(parents=True)
        (usb / 'alias').symlink_to(pack.parent)
        (usb / 'other').mkdir()
        (usb / 'other/Expansions').symlink_to(pack)
        script = PROBE.read_text().replace('/run/kern/card/KERN-DATA', str(self.root))
        script = script.replace('/media/* /mnt/* /data', '/nonexistent-sm32')
        r = subprocess.run(['sh', '-s', '--', 'discover'], input=script, text=True,
                           capture_output=True, timeout=5, check=True)
        self.assertEqual(r.stdout, 'candidate KERN-DATA/Samples/USB/<volume>/Expansions\n')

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

    def test_drum_fields(self):
        self.prog.write_text("""<MPCVObject><Program type="Drum">
<Instruments><Instrument number="3"><Layers><Layer number="2">
<TuneCoarse>-3</TuneCoarse><TuneFine>7</TuneFine>
<VelStart>42</VelStart><VelEnd>90</VelEnd>
<SampleName>PRIVATE</SampleName><SampleFile/>
</Layer></Layers></Instrument></Instruments></Program></MPCVObject>""")
        out = self.probe('plain', self.prog)
        path = '/MPCVObject/Program/Instruments/Instrument/Layers/Layer/'
        for field in ('TuneCoarse integer', 'TuneFine integer', 'VelStart integer',
                      'VelEnd integer', 'SampleName text', 'SampleFile empty'):
            self.assertIn(path + field + ' 1', out)

    def test_large_program(self):
        # Plenty of tiny fields can fit inside the byte cap.
        self.prog.write_text('\ufeff<Music><Version><File_Version>1.5</File_Version></Version>'
                             + '<PadNote><Note>1</Note></PadNote>' * 13000 + '</Music>')
        out = self.probe('plain', self.prog)
        self.assertIn('File_Version decimal 1', out)
        self.assertIn('PadNote/Note integer 13000', out)

    def test_invalid(self):
        for text in ('', 'bad', '<Program><Signature/></Program>', '<!DOCTYPE private><Program/>', '<Program><Layer></Program>',
                     '<Program><SampleFile>private', '<Program>' + 'x'*1100000 + '</Program>'):
            self.prog.write_text(text)
            self.assertEqual('SM32 not supported', self.probe('plain', self.prog).strip())


if __name__ == '__main__':
    unittest.main()
