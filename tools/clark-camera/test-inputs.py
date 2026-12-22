#!/usr/bin/env python3
"""Negative fixtures for verifier paths; no owner data or dummy tuning."""
from pathlib import Path
from tempfile import TemporaryDirectory
from inputs import HEADER, owner_include, source_list


def rejected(call):
    try:
        call()
    except (ValueError, OSError):
        return
    raise AssertionError("unsafe input was accepted")


with TemporaryDirectory() as tmp:
    root = Path(tmp)
    stage = root/"stage"
    module = stage/"module"
    module.mkdir(parents=True)
    (module/"real.c").write_text("/* source-list fixture only */\n")
    (root/"external.c").write_text("/* outside the stage */\n")
    (module/"linked.c").symlink_to(root/"external.c")
    fragment = module/"Android.mk.source"

    def select(token, stems=None):
        fragment.write_text("LOCAL_SRC_FILES := " + token + "\n")
        return source_list(stage, module, "c", 1, set() if stems is None else stems)

    assert select("real.c") == [module/"real.c"]
    rejected(lambda: select("../../external.c"))
    rejected(lambda: select(str(root/"external.c")))
    rejected(lambda: select("linked.c"))
    used = set()
    select("real.c", used)
    rejected(lambda: select("real.c", used))
    owner = root/"owner"
    owner.mkdir()
    rejected(lambda: owner_include(owner))
    (owner/HEADER).symlink_to(root/"external.c")
    rejected(lambda: owner_include(owner))
print("Verified containment, symlink, collision and missing owner-header rejection.")
