"""Integration checks for GNU Make's incremental build and parallel test runner."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class BuildTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="kern-make-")
        self.addCleanup(tmp.cleanup)
        self.out = Path(tmp.name)
        self.bin = self.out / "probe"
        self.bin.write_text("#!/bin/sh\nexit 0\n")
        self.bin.chmod(0o755)

    def make(self, *args, success=True, **env):
        run = subprocess.run(["make", "-s", "BUILD=" + str(self.out), *args], cwd=ROOT,
                             env={**os.environ, "MAKEFLAGS": "", "MFLAGS": "", **env},
                             text=True, capture_output=True, timeout=60)
        self.assertEqual(run.returncode == 0, success, run.stdout + run.stderr)
        return run.stdout

    def suite(self, *args, **kw):
        return self.make("-o", "test-update", "-o", "guide-test", "test", "TEST_JOBS=1",
                         "TEST_BINS=" + str(self.bin), *args, **kw)

    def test_bad_launch_after_success(self):
        self.assertIn("all 1 test binaries passed", self.suite())
        self.suite("TEST_JOBS=bad", "TEST_RUNNER=false", success=False)

    def test_missing_status_and_failed_shard(self):
        self.suite("TEST_SHARDS=probe=2")
        fake = self.out / "xargs"
        fake.write_text("#!/bin/sh\ncat >/dev/null\nexit 0\n")
        fake.chmod(0o755)
        self.suite("TEST_SHARDS=probe=2", PATH=str(self.out) + ":" + os.environ["PATH"], success=False)
        self.bin.write_text("#!/bin/sh\ntest \"$KERN_TEST_SHARD\" = 0/2\n")
        self.suite("TEST_SHARDS=probe=2", success=False)
        self.bin.write_text("#!/bin/sh\nexit 0\n")
        self.suite("TEST_SHARDS=probe=2")
        self.suite("TEST_SHARDS=probe=0", success=False)

    def test_compiler_flags(self):
        obj = self.out / "obj/engine/core/project_samples.cpp.o"

        def build(*flags):
            self.make(str(obj), *flags)
            return obj.stat().st_mtime_ns

        first = build("ENGINE_OPT=-O0")
        self.assertEqual(first, build("ENGINE_OPT=-O0"))
        second = build("ENGINE_OPT=-O3")
        self.assertNotEqual(first, second)
        self.assertNotEqual(second, build("ENGINE_OPT=-O0"))
        self.assertNotEqual(second, build("ENGINE_OPT=-O3", "BENCH_DEFS=-DKERN_TEST_DEFINE=1"))


if __name__ == "__main__":
    unittest.main()
