import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from prepare_wifi_secrets import convert, LEGACY, KEYS

VALUES = ('"Lab;Net"', r'"p\"ass\\word"', '"LocalAP"', '"testpass"')
LEGACY_TEXT = '# Secrets — test\n' + '\n'.join(f'{k}={v}' for k, v in zip(LEGACY, VALUES))
HEADER = '#pragma once\n/* comment */\n' + '\n'.join(f'#define {k} {v}' for k, v in zip(KEYS, VALUES))


class SecretsTests(unittest.TestCase):
    def test_legacy_and_header_equivalent(self):
        self.assertEqual(convert(LEGACY_TEXT), convert(HEADER))
        self.assertIn(VALUES[1], convert(LEGACY_TEXT))

    def test_empty_router(self):
        text = HEADER.replace(VALUES[0], '""').replace(VALUES[1], '""')
        self.assertIn('#define LINA_WIFI_SSID ""', convert(text))

    def test_missing_field(self):
        with self.assertRaises(ValueError):
            convert(LEGACY_TEXT.rsplit('\n', 1)[0])

    def test_duplicate_field(self):
        with self.assertRaises(ValueError):
            convert(LEGACY_TEXT + '\n' + LEGACY_TEXT.splitlines()[1])

    def test_mixed_format(self):
        with self.assertRaises(ValueError):
            convert(LEGACY_TEXT + '\n#define LINA_WIFI_SSID "other"')

    def test_bad_line_redacted(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'secrets.h'
            out = Path(tmp) / 'build' / 'generated.h'
            secret = 'DO_NOT_PRINT_TEST'
            original = (LEGACY_TEXT + '\n' + secret).encode('utf-8')
            source.write_bytes(original)
            result = subprocess.run([sys.executable, str(Path(__file__).with_name('prepare_wifi_secrets.py')), str(source), str(out)], capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertNotIn(secret.encode(), result.stderr + result.stdout)
            self.assertEqual(source.read_bytes(), original)
            self.assertFalse(out.exists())

    def test_bom_crlf_and_unchanged_source(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'secrets.h'
            out = Path(tmp) / 'build' / 'generated.h'
            original = LEGACY_TEXT.replace('\n', '\r\n').encode('utf-8-sig')
            source.write_bytes(original)
            subprocess.run([sys.executable, str(Path(__file__).with_name('prepare_wifi_secrets.py')), str(source), str(out)], check=True)
            self.assertEqual(source.read_bytes(), original)
            self.assertEqual(out.read_text(), convert(HEADER))

    def test_comments_in_strings(self):
        self.assertIn('"a//b/*c*/"', convert(HEADER.replace(VALUES[0], '"a//b/*c*/"')))

    def test_modern_pair_only(self):
        self.assertEqual(convert('#define LINA_WIFI_SSID "A"\n#define LINA_WIFI_PASSWORD "B"'), '#pragma once\n#define LINA_WIFI_SSID "A"\n#define LINA_WIFI_PASSWORD "B"\n')


if __name__ == '__main__':
    unittest.main()
