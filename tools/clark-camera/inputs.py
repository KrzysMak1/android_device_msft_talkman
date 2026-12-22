"""Local input checks for the isolated camera object verifier."""
import hashlib
from pathlib import Path
import re

HEADER = "talkman_yboost_curve.h"
HEADER_SHA256 = "42631be8b82485032820d78ea893b854dbc48ac89782f2a3513dca4e4982f924"


def verify_stage(stage):
    """Do not compile modified #include directives or fingerprint unknown files."""
    entries = sorted(stage.rglob("*"))
    if any(p.is_symlink() or not (p.is_dir() or p.is_file()) for p in entries):
        raise ValueError("unreviewed filesystem entry in stage")
    files = [p for p in entries if p.is_file()]
    names = [p.relative_to(stage).as_posix().encode() + b"\0" for p in files]
    if hashlib.sha256(b"".join(names)).hexdigest() != "f5f1bfffda77f6cf09c646df64344b57be9810cb80e2627e3e1d21f61a1a08f1":
        raise ValueError("unexpected staged file inventory; rerun prepare.py into a fresh directory")
    digest = hashlib.sha256()
    for path, name in zip(files, names):
        digest.update(name + hashlib.sha256(path.read_bytes()).digest())
    if digest.hexdigest() != "063c22a6433736446236b212faba852971c68174ff4f7b8d42609e712a6ed732":
        raise ValueError("staged public sources do not match the reviewed pin and compatibility patch")


def owner_include(directory):
    """Only accept the exact published baseline header, isolated from other includes."""
    directory = Path(directory).absolute()
    if directory.resolve(strict=True) != directory or not directory.is_dir():
        raise ValueError("use a real, dedicated owner include directory")
    path = directory / HEADER
    if path.is_symlink() or not path.is_file() or path.stat().st_size != 381:
        raise ValueError("missing or invalid owner-generated tuning header")
    if any(entry.name != HEADER for entry in directory.iterdir()):
        raise ValueError("the owner include directory must contain only the required tuning header")
    if hashlib.sha256(path.read_bytes()).hexdigest() != HEADER_SHA256:
        raise ValueError("owner tuning does not match the baseline public manifest")
    return directory


def contained_file(root, relative):
    relative = Path(relative)
    if relative.is_absolute() or ".." in relative.parts:
        raise ValueError("invalid path in staged source list")
    path = root / relative
    resolved = path.resolve(strict=True)
    if not resolved.is_relative_to(root) or resolved != path or not resolved.is_file():
        raise ValueError("symlink or non-regular file in staged source path")
    return resolved


def source_list(stage, directory, kind, expected_count, used_stems):
    prefix = directory.relative_to(stage)
    fragment = contained_file(stage, prefix / "Android.mk.source")
    lines = re.findall(r"^LOCAL_SRC_FILES\s*(?:\+|:)=([^\n]*)", fragment.read_text().replace("\\\n", " "), re.M)
    tokens = [s for line in lines for s in line.split() if s.endswith("." + kind)]
    if len(tokens) != expected_count or len(set(tokens)) != expected_count:
        raise ValueError(f"unexpected source list in {prefix}")
    files = []
    for token in tokens:
        # Check the literal token before adding the expected module prefix.
        if Path(token).is_absolute() or ".." in Path(token).parts:
            raise ValueError("absolute or parent-traversing path in source list")
        src = contained_file(stage, prefix / token)
        if src.stem in used_stems:
            raise ValueError(f"object basename collision: {src.stem}")
        used_stems.add(src.stem)
        files.append(src)
    return files
