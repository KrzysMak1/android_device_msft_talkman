"""Public compiler settings selected by the pinned Lineage Make/Soong sources."""
import hashlib
from pathlib import Path
import re


def exact_source(path, digest):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"{path.name}: not the reviewed Lineage 24 compiler configuration")
    return data.decode()


def tokens(body):
    return [flag for line in body.splitlines() for flag in re.findall(r'"([^"\\]+)"', line.split("//", 1)[0])]


def array(source, name):
    item = re.search(r"^\s*"+name+r"\s*= \[\]string\{(.*?)\n\s*\}", source, re.M | re.S)
    if not item:
        raise ValueError(f"missing compiler flag array: {name}")
    return tokens(item[1])


def variant(source, table, name):
    item = re.search(r"^\s*"+table+r"\s*= map\[string\]\[\]string\{(.*?)\n\t\}", source, re.M | re.S)
    entry = re.search(r'^\s*"'+name+r'": \[\]string\{(.*?)\n\s*\}', item[1], re.M | re.S) if item else None
    if not entry:
        raise ValueError(f"missing {table} compiler flags for {name}")
    return tokens(entry[1])


def lineage_cp2a(android: Path):
    # All four modules are sourced from device/, not external/, hardware/ or
    # vendor/. Keep Make's order: platform C/CPP, arch/mode, module, no-override.
    config = android / "build/soong/cc/config"
    glo = exact_source(config/"global.go", "dbfd7e8750584e6ba7183f838cbd4ead78ace22de6e6469b391f8b599d8d3d5a")
    arm = exact_source(config/"arm_device.go", "28bb1ec2d15e5c7ed075bf1764d209001a47c9ae05c6489f44ee01c519324995")
    common = array(glo, "commonGlobalCflags") + array(glo, "deviceGlobalCflags") + array(arm, "armCflags")
    cpp = array(glo, "commonGlobalCppflags") + array(glo, "deviceGlobalCppflags") + array(arm, "armCppflags")
    target = (array(arm, "armToolchainCflags") + variant(arm, "armArchVariantCflags", "armv8-a") +
              variant(arm, "armCpuVariantCflags", "cortex-a53") + array(arm, "armThumbCflags"))
    return common, cpp, target, array(glo, "noOverrideGlobalCflags")
