import unittest
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from sd_cache import cache_config


class CacheConfigTests(unittest.TestCase):
    def test_toggle_and_preserve(self):
        base = b'# keep\r\nsync_log=1\r\n'
        off = cache_config(base, 'off')
        self.assertEqual(off, base + b'no_internal=false\r\n')
        self.assertEqual(cache_config(off, 'default'), base)
        self.assertEqual(cache_config(off, 'off'), off)
        self.assertEqual(cache_config(off, 'pilot_grid.so'), base + b'no_internal=pilot_grid.so\r\n')

    def test_malformed(self):
        for source in (b'\0', b'no_internal=x\nno_internal=y', b'a'*511, b'a'*512):
            with self.assertRaises(ValueError):
                cache_config(source, 'off')
        for policy in ('', 'pilot_x.so,pilot_x.so', '../pilot_grid.so', 'pilot_x.so\nsync_log=1'):
            with self.assertRaises(ValueError):
                cache_config(b'', policy)
