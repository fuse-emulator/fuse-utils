#!/usr/bin/env python3
"""Exercise DLL staging without a Windows toolchain."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

SCRIPT = Path(__file__).resolve().parents[2] / 'compat/win32/check_win32_dll_deps.sh'


class DllStagingTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        base = Path(self.temp.name)
        self.root = base / 'dist'
        self.root.mkdir()
        self.libs = base / 'libs'
        self.libs.mkdir()
        tools = base / 'tools'
        tools.mkdir()
        objdump = tools / 'objdump'
        objdump.write_text('#!/bin/sh\ncat "$2"\n')
        objdump.chmod(0o755)
        self.env = dict(os.environ, PATH=f'{tools}:{os.environ["PATH"]}',
                        WIN32_DLL_SEARCH_DIRS=str(self.libs),
                        WIN32_DLL_EXPECT_FORMAT='pei-x86-64')

    def run_staging(self):
        return subprocess.run(['bash', str(SCRIPT), str(self.root)],
                              env=self.env, capture_output=True, text=True)

    def test_transitive_dependencies_and_ucrt(self):
        (self.root / 'utils.exe').write_text('file format pei-x86-64\nDLL Name: first.dll\n')
        (self.libs / 'first.dll').write_text('file format pei-x86-64\nDLL Name: second.dll\n')
        (self.libs / 'second.dll').write_text('file format pei-x86-64\nDLL Name: ucrtbase.dll\n')
        result = self.run_staging()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue((self.root / 'second.dll').exists())

    def test_wrong_architecture(self):
        (self.root / 'utils.exe').write_text('file format pei-i386\n')
        self.assertNotEqual(self.run_staging().returncode, 0)

    def test_missing_dependency(self):
        (self.root / 'utils.exe').write_text('file format pei-x86-64\nDLL Name: missing.dll\n')
        self.assertNotEqual(self.run_staging().returncode, 0)

    def test_large_import_table(self):
        (self.root / 'utils.exe').write_text('file format pei-x86-64\n' + 'padding\n' * 10000)
        result = self.run_staging()
        self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == '__main__':
    unittest.main()
