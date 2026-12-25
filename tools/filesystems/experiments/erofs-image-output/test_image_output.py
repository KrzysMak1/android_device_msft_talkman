"""Compile exact add_img_to_target_files functions in isolation.
Only BuildImage, BuildInfo, and ZipWrite boundaries are replaced.
EROfs branch uses a genuine local, neutral mkfs.erofs binary (no Android
metadata or signing keys); ext4 branch uses an explicit synthetic recorder.
No ROM/OTA generation, mounts, device operations, or signed-image claim.
"""
import argparse
import ast
import hashlib
import pathlib
import tempfile
import uuid
import logging
import os
import shlex
import shutil
import subprocess
import sys
import types
import unittest
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--build-make", required=True, type=pathlib.Path)
parser.add_argument("--mkfs", required=True, type=pathlib.Path)
parser.add_argument("--baseline", action="store_true", help="Run unmodified source (expected red)")
args = parser.parse_args()
sys.argv = [sys.argv[0]]
STOCK = args.build_make.resolve() / "tools/releasetools/add_img_to_target_files.py"
BUILDER = args.build_make.resolve() / "tools/releasetools/build_image.py"
MKFS = args.mkfs.resolve()

def blob(path):
    data = path.read_bytes()
    return hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()

if blob(STOCK) != "babfc7dcad202cfcf51ab1512db1acbb87d0c5d0" or blob(BUILDER) != "5099eccaf0abd8136bebdccf07b1854f8f5fba4e":
    raise ValueError("This isolated source probe requires the exact documented 19.1 base.")
if not MKFS.is_file():
    raise ValueError("Supply the local mkfs.erofs executable for neutral fixtures.")
SOURCE = STOCK
temporary_source = None
if not args.baseline:
    temporary_source = tempfile.TemporaryDirectory()
    work = pathlib.Path(temporary_source.name)
    SOURCE = work / "tools/releasetools/add_img_to_target_files.py"
    SOURCE.parent.mkdir(parents=True)
    shutil.copyfile(STOCK, SOURCE)
    subprocess.run(["patch","--batch","--fuzz=0","-p1","-i",
                    str(HERE / "erofs-image-output-only.patch")],
                   cwd=work,check=True)
    if blob(SOURCE) != "1b4e3e4510eeccb52888661b868538ecb27e312d":
        raise ValueError("Candidate source blob mismatch after patch.")

def take(path,names,ns):
    parsed=ast.parse(path.read_text())
    selected=[x for x in parsed.body if isinstance(x,(ast.FunctionDef,ast.ClassDef)) and x.name in names]
    assert len(selected)==len(names)
    exec(compile(ast.Module(body=selected,type_ignores=[]),str(path),"exec"),ns)

class Probe(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.root=pathlib.Path(self.temp.name)
        for d in ("SYSTEM","VENDOR","META","IMAGES"):
            (self.root/d).mkdir()
        (self.root/"SYSTEM/neutral.txt").write_bytes(b"ordinary neutral image fixture\n"*1024)
        (self.root/"VENDOR/neutral.txt").write_bytes(b"ordinary vendor fixture\n"*800)
        self.calls=[]
        self.prop={}
        self.build_image=types.SimpleNamespace()
        take(BUILDER,{"ImagePropFromGlobalDict"},self.build_image.__dict__)
        self.build_image.BuildImage=self.build_image_fn
        self.common=types.SimpleNamespace(
            BuildInfo=lambda *_a,**_k: types.SimpleNamespace(GetPartitionFingerprint=lambda what:"neutral/"+what),
            ZipWrite=lambda z,name,entry:z.write(name,entry))
        self.ns={"os":os,"uuid":uuid,"shlex":shlex,"logger":logging.getLogger("probe"),
                 "FIXED_FILE_TIMESTAMP":1230768000,"common":self.common,
                 "build_image":self.build_image}
        take(SOURCE,{"OutputFile","CreateImage"},self.ns)
    def tearDown(self):
        self.temp.cleanup()
    def build_image_fn(self,indir,props,out):
        self.calls.append(dict(props))
        if props["fs_type"]=="erofs":
            subprocess.run([str(MKFS),"-zlz4hc","-T1609459200",out,indir],
                           check=True,capture_output=True)
            # If verity is requested, record only mocked size propagation;
            # this neutral image remains unsigned.
            if props.get("verity") == "true":
                props["image_size"] = str(pathlib.Path(out).stat().st_size)
            return
        pathlib.Path(out).write_bytes(b"synthetic ext4 test record")
        pathlib.Path(props["block_list"]).write_text("synthetic ext4 block list\n")
    def perform(self,what,info,stale=False,dir_mode=False):
        target=self.root/"output.zip"
        mapname=self.root/"IMAGES"/(what+".map")
        if stale == "dangling":
            mapname.symlink_to("missing-map-target")
        elif stale:
            mapname.write_text("preexisting map; must not modify\n")
        if dir_mode:
            cls=self.ns["OutputFile"]
            img=cls(None,str(self.root),"IMAGES",what+".img")
            mapping=cls(None,str(self.root),"IMAGES",what+".map")
            self.ns["CreateImage"](str(self.root),info,what,img,mapping)
            return
        with zipfile.ZipFile(target,"w") as archive:
            cls=self.ns["OutputFile"]
            img=cls(archive,str(self.root),"IMAGES",what+".img")
            mapping=cls(archive,str(self.root),"IMAGES",what+".map")
            self.ns["CreateImage"](str(self.root),info,what,img,mapping)
        return zipfile.ZipFile(target,"r")
    def test_erofs_system_is_mapless(self):
        with self.perform("system",{"fs_type":"ext4","system_fs_type":"erofs"}) as z:
            self.assertEqual(z.namelist(),["IMAGES/system.img"])
            self.assertGreater(len(z.read("IMAGES/system.img")),4096)
        self.assertNotIn("block_list",self.calls[0])
    def test_erofs_vendor_is_mapless(self):
        with self.perform("vendor",{"vendor_fs_type":"erofs"}) as z:
            self.assertEqual(z.namelist(),["IMAGES/vendor.img"])
        self.assertNotIn("block_list",self.calls[0])
    def test_erofs_stale_map_fails_before_build(self):
        with self.assertRaises(ValueError):
            self.perform("system",{"system_fs_type":"erofs"},stale=True)
        self.assertEqual(self.calls,[])
        self.assertEqual((self.root/"IMAGES/system.map").read_text(),
                         "preexisting map; must not modify\n")
    def test_erofs_dangling_map_fails_before_build(self):
        with self.assertRaises(ValueError):
            self.perform("system",{"system_fs_type":"erofs"},stale="dangling")
        self.assertEqual(self.calls,[])
        self.assertTrue((self.root/"IMAGES/system.map").is_symlink())
    def test_erofs_directory_mode(self):
        self.perform("system",{"system_fs_type":"erofs"},dir_mode=True)
        self.assertTrue((self.root/"IMAGES/system.img").is_file())
        self.assertFalse((self.root/"IMAGES/system.map").exists())
        self.assertNotIn("block_list",self.calls[0])
    def test_verity_properties_forwarded_without_claiming_signature(self):
        fc=self.root/"META/filesystem_config.txt"
        fc.write_text("neutral test metadata only\n")
        info={"system_fs_type":"erofs","verity":"true","verity_fec":"true",
              "verity_key":"synthetic-key-placeholder",
              "system_verity_block_device":"/dev/neutral-test",
              "system_selinux_fc":"synthetic-context-placeholder"}
        with self.perform("system",info) as z:
            self.assertEqual(z.namelist(),["IMAGES/system.img"])
        props=self.calls[0]
        self.assertEqual(props["verity"],"true")
        self.assertEqual(props["verity_fec"],"true")
        self.assertEqual(props["verity_key"],"synthetic-key-placeholder")
        self.assertEqual(props["verity_block_device"],"/dev/neutral-test")
        self.assertEqual(props["selinux_fc"],"synthetic-context-placeholder")
        self.assertEqual(props["fs_config"],str(fc))
        self.assertEqual(info["system_image_size"],(self.root/"IMAGES/system.img").stat().st_size)
    def test_ext4_contract_unchanged(self):
        with self.perform("system",{"system_fs_type":"ext4"}) as z:
            self.assertEqual(z.namelist(),["IMAGES/system.img","IMAGES/system.map"])
            self.assertEqual(z.read("IMAGES/system.map"),b"synthetic ext4 block list\n")
        self.assertTrue(self.calls[0]["block_list"].endswith("IMAGES/system.map"))

if __name__=="__main__": unittest.main(verbosity=2)
