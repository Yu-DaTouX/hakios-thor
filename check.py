#!/usr/bin/env python3
"""Check thor's defconfig and any active .config, without contacting a phone."""
import importlib.util
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("hakios_config", ROOT / "tools/hakios-config.py")
hc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(hc)


def check_config(config, label):
    problems, args = hc.check(config)
    conditions = [
        (not problems, str(problems)),
        (hc.typed("DEVICE", config.get("DEVICE", '""')) == "thor", "DEVICE must be thor"),
        (hc.typed("SOC", config.get("SOC", '""')) == "sm8475", "SOC must be sm8475"),
        (hc.typed("FIRMWARE", config.get("FIRMWARE", '"device"')) == "none", "firmware must be disabled"),
        (args == ["cpus=1"], "unexpected boot arguments: " + repr(args)),
        (not any(hc.drivers_built(config).values()), "optional drivers must be disabled"),
    ]
    for passed, reason in conditions:
        if not passed:
            raise SystemExit(label + ": " + reason)
    print(label + ": configuration valid; one core; no optional drivers, firmware or storage boot arguments")


def main():
    check_config(hc.overlay({}, hc.resolve(str(ROOT), ["thor"])), "thor defconfig")
    active = ROOT / ".config"
    if active.exists():
        check_config(hc.load(str(active)), "active .config")
    print("Configuration only: does NOT check runners, image addresses, compilation, bootability or hardware safety.")


if __name__ == "__main__":
    main()
