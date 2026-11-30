"""Generate a private build header without modifying the local WLAN file."""
import re
import sys
from pathlib import Path

LEGACY = {
    "CONFIG_ESP_WIFI_SSID": "LINA_WIFI_SSID",
    "CONFIG_ESP_WIFI_PASSWORD": "LINA_WIFI_PASSWORD",
    "CONFIG_ESP_WIFI_SOFTAP_SSID": "LINA_WIFI_AP_SSID",
    "CONFIG_ESP_WIFI_SOFTAP_PASSWORD": "LINA_WIFI_AP_PASSWORD",
}
KEYS = tuple(LEGACY.values())
# Accept quoted C strings (including escaped quotes and backslashes), not code.
STRING = r'"(?:[^"\\\x00-\x1f\x7f]|\\["\\?abfnrtv]|\\[0-7]{1,3}|\\x[0-9A-Fa-f]+)*"'
ASSIGN = re.compile(r'([A-Z_]+)\s*=\s*(' + STRING + r')')
DEFINE = re.compile(r'#\s*define\s+([A-Z_]+)\s+(' + STRING + r')')
C_COMMENTS = re.compile(r'"(?:\\.|[^"\\])*"|/\*.*?\*/|//[^\n]*', re.S)


def convert(text):
    legacy = any(re.match(r'\s*CONFIG_ESP_WIFI_[A-Z_]+\s*=', line)
                 for line in text.splitlines())
    if not legacy:
        text = C_COMMENTS.sub(lambda m: m[0] if m[0].startswith('"') else '\n' * m[0].count('\n') + ' ', text)
    values = {}
    for number, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line:
            continue
        if legacy and line.startswith('#') and not re.match(r'#\s*(define|pragma|include|if|else|endif|undef)\b', line):
            continue
        if not legacy and line == '#pragma once':
            continue
        match = (ASSIGN if legacy else DEFINE).fullmatch(line)
        if not match:
            raise ValueError(f"unsupported syntax on line {number}")
        key, value = match.groups()
        key = LEGACY.get(key) if legacy else key
        if key not in KEYS or key in values:
            raise ValueError(f"unknown or duplicate field on line {number}")
        values[key] = value
    for a, b in (KEYS[:2], KEYS[2:]):
        if (a in values) != (b in values):
            raise ValueError(f"incomplete pair: {a} / {b}")
    if not values or (legacy and len(values) != len(KEYS)):
        raise ValueError("missing WLAN fields")
    return '#pragma once\n' + ''.join(f'#define {k} {values[k]}\n' for k in KEYS if k in values)


def main():
    source, target = map(Path, sys.argv[1:])
    try:
        if source.resolve() == target.resolve():
            raise ValueError("source and output must be different")
        data = convert(source.read_text(encoding='utf-8-sig')).encode('utf-8')
        target.parent.mkdir(parents=True, exist_ok=True)
        if not target.exists() or target.read_bytes() != data:
            target.write_bytes(data)
    except (OSError, UnicodeError, ValueError) as exc:
        # Never print source lines or credentials, even when parsing fails.
        detail = str(exc) if type(exc) is ValueError else 'file access or encoding error'
        print(f'Local WLAN configuration: {detail}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
