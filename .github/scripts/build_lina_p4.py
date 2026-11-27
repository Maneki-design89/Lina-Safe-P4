"""Build the V01 ESP32-P4 baseline and verify its generated configuration."""

import difflib
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
PROJECT = ROOT / "firmware" / "p4"
OUTPUT = ROOT / "p4-test-output"
BUILD = PROJECT / "build"
IDF = Path(os.environ["IDF_PATH"])
APP = "lina_p4_basis.bin"

# Git cannot track these two pointers from the component registry archive.
PROTOBUF_POINTERS = (
    "common/protobuf-c/.git",
    "slave/main/common/protobuf-c/.git",
)
CONFIG_KEYS = (
    "IDF_TARGET",
    "SLAVE_IDF_TARGET_ESP32C6",
    "ESP_HOSTED_CP_TARGET_ESP32C6",
    "ESP_HOSTED_SDIO_HOST_INTERFACE",
    "ESP_HOSTED_SDIO_SLOT",
    "ESP_HOSTED_SDIO_BUS_WIDTH",
    "ESP_HOSTED_SDIO_CLOCK_FREQ_KHZ",
    "ESP_HOSTED_SDIO_GPIO_RESET_SLAVE",
    "ESP_HOSTED_SDIO_RESET_ACTIVE_HIGH",
    "ESP_HOSTED_SDIO_PIN_CMD",
    "ESP_HOSTED_SDIO_PIN_CLK",
    "ESP_HOSTED_SDIO_PIN_D0",
    "ESP_HOSTED_SDIO_PIN_D1",
    "ESP_HOSTED_SDIO_PIN_D2",
    "ESP_HOSTED_SDIO_PIN_D3",
    "PARTITION_TABLE_OFFSET",
    "USB_HOST_CONTROL_TRANSFER_MAX_SIZE",
    "ESP_WIFI_SSID",
    "ESP_WIFI_PASSWORD",
    "ESP_WIFI_SOFTAP_SSID",
    "ESP_WIFI_SOFTAP_PASSWORD",
)
FLASH_FILES = {
    "bootloader.bin": 0x2000,
    "partition-table.bin": 0x9000,
    APP: 0x20000,
    "storage.bin": 0x197000,
}
PARTITIONS = {
    "nvs": (0xA000, 0x6000),
    "phy_init": (0x10000, 0x1000),
    "factory": (0x20000, 0x177000),
    "storage": (0x197000, 0x7D000),
}
PARTITION_ENTRY = struct.Struct("<HBBII16sI")


def config_values(lines):
    return dict(line.split("=", 1) for line in lines if line.startswith("CONFIG_") and "=" in line)


def check_generated_config(example, actual):
    expected = example.read_text(encoding="utf-8").splitlines()
    generated = actual.read_text(encoding="utf-8").splitlines()
    diff = difflib.unified_diff(expected, generated, fromfile=example.name, tofile=actual.name)
    (OUTPUT / "sdkconfig.diff").write_text("\n".join(diff) + "\n", encoding="utf-8")
    values = config_values(generated)
    reference = config_values(expected)
    changed = [key for key in CONFIG_KEYS if reference["CONFIG_" + key] != values.get("CONFIG_" + key)]
    if changed:
        raise RuntimeError("Generated sdkconfig differs on protected keys: " + ", ".join(changed))


def check_flash_layout():
    args = json.loads((BUILD / "flasher_args.json").read_text(encoding="utf-8"))
    offsets = {Path(name).name: int(offset, 0) for offset, name in args["flash_files"].items()}
    if any(offsets.get(name) != offset for name, offset in FLASH_FILES.items()):
        raise RuntimeError(f"Generated flash offsets differ from V01: {offsets}")

    data = (BUILD / "partition_table" / "partition-table.bin").read_bytes()
    partitions = {}
    for magic, _, _, offset, size, label, _ in PARTITION_ENTRY.iter_unpack(data):
        if magic != 0x50AA:
            break
        partitions[label.rstrip(b"\0").decode("ascii")] = (offset, size)
    if partitions != PARTITIONS:
        raise RuntimeError(f"Generated partition layout differs from V01: {partitions}")
    return partitions


def log_command(command):
    with subprocess.Popen(
        command, cwd=PROJECT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        text=True, encoding="utf-8", errors="replace",
    ) as process, (OUTPUT / "build.log").open("a", encoding="utf-8") as log:
        for line in process.stdout:
            print(line, end="", flush=True)
            log.write(line)
        return process.wait()


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    OUTPUT.mkdir(exist_ok=True)
    esp_hosted = PROJECT / "managed_components" / "espressif__esp_hosted"
    for name in PROTOBUF_POINTERS:
        (esp_hosted / name).write_bytes(b"gitdir: ../../.git/modules/esp_hosted_fg/common/protobuf-c\n")

    idf = [sys.executable, str(IDF / "tools" / "idf.py")]
    report = {
        "status": "failed",
        "use": "Compilation test only. Do not flash.",
        "source_commit": subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip(),
    }
    try:
        if (PROJECT / "main" / "secrets.h").exists():
            raise RuntimeError("Cloud test build requires a checkout without main/secrets.h")
        if log_command([sys.executable, "tools/verify_baseline.py",
                        "--camera-stream-stability", "--local-wifi-secrets", "--integrated-frame-identity"]):
            raise RuntimeError("Source integrity check failed")
        sdkconfig = PROJECT / "sdkconfig"
        example = PROJECT / "sdkconfig.cloud-example"
        shutil.copyfile(example, sdkconfig)
        lock = PROJECT / "dependencies.lock"
        lock_digest = sha256(lock)
        report["idf"] = subprocess.check_output([*idf, "--version"], text=True).strip()
        report["compiler"] = subprocess.check_output(
            ["riscv32-esp-elf-gcc", "--version"], text=True
        ).splitlines()[0]
        status = log_command([*idf, "build"])
        if sdkconfig.exists():
            check_generated_config(example, sdkconfig)
        (OUTPUT / lock.name).write_bytes(lock.read_bytes())
        if status:
            raise RuntimeError(f"idf.py build exited with status {status}; see build.log")
        if sha256(lock) != lock_digest:
            raise RuntimeError("Build changed the dependency lock file")
        report["partitions"] = check_flash_layout()
        for name, offset in FLASH_FILES.items():
            print(f"{name}: flash offset {offset:#x}")
        report["flash_offsets"] = {name: f"{offset:#x}" for name, offset in FLASH_FILES.items()}
        report["image_sizes_bytes"] = {
            path.name: path.stat().st_size for path in (
                BUILD / APP,
                BUILD / "storage.bin",
                BUILD / "bootloader" / "bootloader.bin",
                BUILD / "partition_table" / "partition-table.bin",
            )
        }
        report["app_sha256"] = sha256(BUILD / APP)
        shutil.copyfile(BUILD / APP, OUTPUT / APP)
        report["status"] = "passed"
    except (OSError, RuntimeError, subprocess.CalledProcessError) as exc:
        report["error"] = str(exc)
        print(f"Phase 1 failed: {exc}", file=sys.stderr)
    finally:
        log = OUTPUT / "build.log"
        if log.exists():
            warnings = [line for line in log.read_text(encoding="utf-8").splitlines()
                        if re.search(r"\bwarning\b", line, re.IGNORECASE)]
            (OUTPUT / "warnings.txt").write_text("\n".join(warnings) + "\n", encoding="utf-8")
        (OUTPUT / "build-report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return 0 if report["status"] == "passed" else 1


if __name__ == "__main__":
    sys.exit(main())
