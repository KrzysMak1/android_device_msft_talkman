#!/usr/bin/env python3
"""Public-only regressions for sensor source selection and owner input rejection."""
import argparse
import importlib.util
from pathlib import Path
import subprocess as sp
from tempfile import TemporaryDirectory

p=argparse.ArgumentParser(description=__doc__)
p.add_argument("repo",type=Path)
opts=p.parse_args()
spec=importlib.util.spec_from_file_location("qualify_sensors",Path(__file__).with_name("qualify-sensors.py"))
sensor=importlib.util.module_from_spec(spec)
spec.loader.exec_module(sensor)


def blob(rev,name):
    return sp.check_output(["git","--no-replace-objects","-C",opts.repo,"cat-file","blob",rev+":"+name])


def rejected(func):
    try: func()
    except (ValueError,OSError): return
    raise AssertionError("unreviewed input accepted")


jobs=sensor.selected_jobs(blob)
assert len(jobs)==6 and [k for _,_,k in jobs].count("rear")==2 and [k for _,_,k in jobs].count("front")==1
for path,flags,_ in jobs:
    assert "-Werror" in flags and "/rom/" not in path and "libactuator_talkman_bu24210_camera.c" not in path
    if "ducati_lib.c" in path: assert "-std=c11" in flags
def changed(rev,name):
    data=blob(rev,name)
    if name=="BoardConfig.mk":
        return data.replace(b"TALKMAN_PDAF_SENSOR_LAB := true",b"TALKMAN_PDAF_SENSOR_LAB := false")
    return data
rejected(lambda:sensor.selected_jobs(changed))
with TemporaryDirectory() as tmp:
    root=Path(tmp)
    for kind,(name,size,_) in sensor.HEADERS.items():
        path=root/name
        rejected(lambda:sensor.validate_header(path,kind))
        marker=root/(kind+".invalid");marker.write_bytes(b"X"*size)
        path.symlink_to(marker)
        rejected(lambda:sensor.validate_header(path,kind))
        path.unlink();path.write_bytes(marker.read_bytes())
        rejected(lambda:sensor.validate_header(path,kind))
print("Verified exact six source jobs, prebuilt exclusion, source selection and wrong/symlinked input rejection.")
