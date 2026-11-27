#!/usr/bin/env python3
"""Read-only structural verification of the Codex working copy (no hardware claims)."""
import argparse, hashlib, json, pathlib, sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--camera-stream-stability", action="store_true",
                    help="allow the three V01 camera/HTTP files changed on this branch")
parser.add_argument("--local-wifi-secrets", action="store_true",
                    help="allow the V01 project startup and Wi-Fi credential-source changes")
parser.add_argument("--integrated-frame-identity", action="store_true",
                    help="allow the integrated parser registration and identified recording page")
args = parser.parse_args()
overlay = {"main/app_uvc.c", "main/app_uvc.h", "main/app_https.c"} if args.camera_stream_stability else set()
if args.local_wifi_secrets:
    overlay.update({"CMakeLists.txt", "main/app_wifi.c"})
if args.integrated_frame_identity:
    overlay.update({"main/CMakeLists.txt", "spiffs/record.html"})
root=pathlib.Path(__file__).resolve().parents[1]
hashes=json.loads((root/'docs/INCLUDED_SHA256.json').read_text(encoding='utf-8'))
failed=[]
for rel,digest in hashes.items():
    p=root/rel
    if not p.is_file() or (rel not in overlay and hashlib.sha256(p.read_bytes()).hexdigest()!=digest):
        failed.append(rel)
config=(root/'sdkconfig.cloud-example').read_text(encoding='utf-8')
requirements={
 'CONFIG_IDF_TARGET="esp32p4"',
 'CONFIG_SLAVE_IDF_TARGET_ESP32C6=y',
 'CONFIG_ESP_HOSTED_CP_TARGET_ESP32C6=y',
 'CONFIG_ESP_HOSTED_SDIO_BUS_WIDTH=4',
 'CONFIG_ESP_HOSTED_SDIO_CLOCK_FREQ_KHZ=40000',
 'CONFIG_PARTITION_TABLE_OFFSET=0x9000',
 'CONFIG_USB_HOST_CONTROL_TRANSFER_MAX_SIZE=4096',
}
for item in requirements:
    if item not in config.splitlines():failed.append('CONFIG_MISSING: '+item)
for item in ('CONFIG_ESP_WIFI_PASSWORD=','CONFIG_ESP_WIFI_SOFTAP_PASSWORD='):
    matches=[l for l in config.splitlines() if l.startswith(item)]
    if len(matches)!=1 or 'REDACTED_NOT_FOR_DEVICE' not in matches[0]:failed.append('REDACTION_MISSING: '+item)
if (root/'sdkconfig').exists():failed.append('WARNING: sdkconfig exists; verify it contains no live credentials before commit')
if failed:
    print('FAIL: source integrity/config gate',*failed,sep='\n  - ');sys.exit(1)
print(f'PASS: {len(hashes) - len(overlay)} V01 manifest entries unchanged; key P4/C6 configuration and credential redaction verified.')
print('This is not a compiler build, image equivalence test, or hardware validation.')
