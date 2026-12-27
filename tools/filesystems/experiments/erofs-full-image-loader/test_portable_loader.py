"""Known-good neutral local image-only probe. No OTA generation or updater."""
import argparse, ast, hashlib, pathlib, os, shutil, subprocess, sys, tempfile, types, zipfile, unittest
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-make', type=pathlib.Path, required=True,
                    help='Exact unmodified build/make source; patch applied only to a temporary copy')
parser.add_argument('--neutral-raw', type=pathlib.Path, required=True)
parser.add_argument('--neutral-sparse', type=pathlib.Path, required=True)
parser.add_argument('--simg2img', type=pathlib.Path, required=True,
                    help='Native libsparse simg2img executable')
parser.add_argument('--synthetic-signed-raw', type=pathlib.Path)
parser.add_argument('--synthetic-signed-sparse', type=pathlib.Path)
parser.add_argument('--synthetic-verity-verifier', type=pathlib.Path)
parser.add_argument('--synthetic-public-key', type=pathlib.Path,
                    help='Synthetic fixture PUBLIC mincrypt key only; never owner keys')
args = parser.parse_args()
stock = args.build_make.resolve() / 'tools/releasetools'
expected_blobs = {
 'common.py':'89ad24744a4b55e28e035a6f1b26d23651568d60',
 'non_ab_ota.py':'8134e249cf43d369ef6b3e5dd9323d926d98dba5',
 'images.py':'a24148ae1b4dc6e85f729deb00fdd11e4f7f2678',
 'sparse_img.py':'524c0f297b82fd3ef68c45f7136065e5cc974644',
 'rangelib.py':'9d6e9fb17653236718077a0505860c5436b627e7',
 'blockimgdiff.py':'d33c2f79d5d243e6244727089d88d74394e36dbc',
}
def git_blob(path):
 data=path.read_bytes()
 return hashlib.sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()
for name,expected in expected_blobs.items():
 if git_blob(stock/name)!=expected:
  raise ValueError('This fixture requires the exact documented source: '+name)
work=tempfile.TemporaryDirectory()
source=pathlib.Path(work.name)/'tools/releasetools'
source.mkdir(parents=True)
for name in expected_blobs:
 shutil.copyfile(stock/name,source/name)
subprocess.run(['patch','--batch','--fuzz=0','-p1','-i',
                str(pathlib.Path(__file__).resolve().with_name('erofs-full-raw-loader-review-v3.patch'))],
               cwd=work.name,check=True)
if git_blob(source/'common.py')!='d3c9292132c710ec9b0fb61d26a5b5e833a08684' or git_blob(source/'non_ab_ota.py')!='c48e26ad8c9fcb21d9d4c0fd0868c4ce836247e3':
 raise ValueError('Review candidate does not match expected source.')
tool = args.simg2img.resolve()
neutral = {kind: getattr(args, 'neutral_'+kind).resolve() for kind in ('raw','sparse')}
neutral_size=neutral['raw'].stat().st_size
assert 8192 <= neutral_size <= 32*1024*1024 and neutral_size % 4096 == 0
assert all(p.is_file() and p.stat().st_size <= 32*1024*1024 for p in neutral.values())
assert tool.is_file()
optional = [args.synthetic_signed_raw,args.synthetic_signed_sparse,
            args.synthetic_verity_verifier,args.synthetic_public_key]
if any(optional) and not all(optional):
 parser.error('All four synthetic signed fixture/verifier/public-key arguments are required together')
sys.path.insert(0,str(source))
import images,sparse_img
def take(path,names,ns):
 parsed=ast.parse(path.read_text())
 selected=[x for x in parsed.body if isinstance(x,ast.FunctionDef) and x.name in names]
 assert len(selected)==len(names)
 exec(compile(ast.Module(body=selected,type_ignores=[]),str(path),"exec"),ns)
class Test(unittest.TestCase):
 def setUp(self):
  self.temp=tempfile.TemporaryDirectory()
  self.root=pathlib.Path(self.temp.name)
  (self.root/'IMAGES').mkdir()
  self.path=self.root/'IMAGES/system.img'
  self.map=self.root/'IMAGES/system.map'
  self.ns={'os':os,'images':images,'sparse_img':sparse_img,'MakeTempFile':self.make_temp,'RunAndCheckOutput':self.run_tool}
  self.calls=[]
  take(source/'common.py',{'GetDeclaredErofsPartitions','GetErofsFullImage'},self.ns)
  self.info={'system_fs_type':'erofs','fstab':{'/system':types.SimpleNamespace(fs_type='erofs',mount_point='/system',slotselect=False,device='/dev/block/platform/soc.0/f9824900.sdhci/by-name/system')},'system_size':neutral_size}
 def tearDown(self):
  self.temp.cleanup()
 def make_temp(self,**kwargs):
  fd,p=tempfile.mkstemp(dir=self.root,**kwargs);os.close(fd);return p
 def run_tool(self,cmd):
  assert cmd[0]=='simg2img'
  self.calls.append(cmd)
  return subprocess.run([str(tool),*cmd[1:]],check=True,capture_output=True).stdout
 def make_archive(self,kind,map_member=False):
  p=self.root/'target.zip'
  shutil.copyfile(neutral[kind],self.path)
  with zipfile.ZipFile(p,'w') as archive:
   archive.write(self.path,'IMAGES/system.img')
   if map_member: archive.writestr('IMAGES/system.map','stale map')
  return zipfile.ZipFile(p,'r')
 def load(self,z):
  return self.ns['GetErofsFullImage']('system',str(self.root),z,self.info)
 def verify_img(self,img):
  raw=neutral['raw'].read_bytes()
  assert img.care_map.size()==img.total_blocks==neutral_size//4096
  assert b''.join(img.ReadRangeSet(img.care_map))==raw
 def test_raw(self):
  with self.make_archive('raw') as z: self.verify_img(self.load(z))
  self.assertEqual(self.calls,[])
 def test_sparse(self):
  with self.make_archive('sparse') as z: self.verify_img(self.load(z))
  self.assertEqual(len(self.calls),1)
 def test_stale_map(self):
  with self.make_archive('raw') as z:
   self.map.write_text('stale map')
   with self.assertRaises(ValueError): self.load(z)
   self.assertEqual(self.map.read_text(),'stale map')
 def test_archive_stale_map(self):
  with self.make_archive('raw',map_member=True) as z:
   with self.assertRaises(ValueError): self.load(z)
 def test_mismatch(self):
  with self.make_archive('raw') as z:
   self.info['fstab']['/system'].fs_type='ext4'
   with self.assertRaises(ValueError): self.load(z)
 def test_extract_identity(self):
  with self.make_archive('raw') as z:
   # Different valid neutral fixture form, no malformed image passed to tools.
   shutil.copyfile(neutral['sparse'],self.path)
   with self.assertRaises(ValueError): self.load(z)
 def test_capacity(self):
  with self.make_archive('sparse') as z:
   self.info['system_size']=neutral_size-4096
   with self.assertRaises(ValueError): self.load(z)
   self.assertEqual(self.calls,[])
 def test_verity_extent(self):
  with self.make_archive('raw') as z:
   self.info['system_size']=neutral_size+4096
   self.info['verity']='true'
   self.info['system_verity_block_device']=self.info['fstab']['/system'].device
   with self.assertRaises(ValueError): self.load(z)
 def test_default_no_erofs(self):
  self.info['system_fs_type']='ext4';self.info['fstab']['/system'].fs_type='ext4'
  self.assertEqual(self.ns['GetDeclaredErofsPartitions'](self.info),set())
class TestRouting(unittest.TestCase):
 def setUp(self):
  self.ns={'os':os}
  take(source/'common.py',{'GetDeclaredErofsPartitions'},self.ns)
  self.calls=[]
  def ordinary(*a,**kw):
   self.calls.append(('ordinary',a,kw));return 'ordinary-image'
  def erofs(*a,**kw):
   self.calls.append(('erofs',a,kw));return 'erofs-image'
  calls=self.calls
  class FakeDifference:
   def __init__(self,partition,tgt,**kw):
    self.partition=partition;calls.append(('diff',partition,tgt,kw))
  self.diff=FakeDifference
  self.ns.update({'collections':__import__('collections'),'logger':__import__('logging').getLogger('routing'),
                  'common':types.SimpleNamespace(GetDeclaredErofsPartitions=self.ns['GetDeclaredErofsPartitions'],
                     GetUserImage=ordinary,GetErofsFullImage=erofs,BlockDifference=FakeDifference),
                  'OPTIONS':types.SimpleNamespace(backuptool=False,no_signing=False,verify=True,input_tmp='fixture-only'),
                  'HasPartition':lambda z,name:name in z})
  take(source/'non_ab_ota.py',{'GetBlockDifferences'},self.ns)
  self.device=types.SimpleNamespace(FullOTA_GetBlockDifferences=lambda:None)
  self.info={'system_fs_type':'erofs','verity':'true','system_verity_block_device':'/dev/block/platform/soc.0/f9824900.sdhci/by-name/system','fstab':{'/system':types.SimpleNamespace(fs_type='erofs',mount_point='/system',slotselect=False,device='/dev/block/platform/soc.0/f9824900.sdhci/by-name/system')}}
 def invoke(self,source=None,source_info=None,target=('system',)):
  return self.ns['GetBlockDifferences'](target,source,self.info,source_info,self.device)
 def test_ordinary_branch_unchanged(self):
  self.info['system_fs_type']='ext4';self.info['fstab']['/system'].fs_type='ext4'
  self.invoke()
  self.assertEqual(self.calls[0][0],'ordinary')
  self.assertEqual(self.calls[0][2],{'info_dict':self.info,'reset_file_map':True})
  self.assertEqual(self.calls[1][3],{'src':None})
 def test_erofs_full_branch(self):
  self.invoke()
  self.assertEqual(self.calls[0][0],'erofs')
  self.assertEqual(self.calls[1][3],{'src':None,'disable_imgdiff':True})
 def test_incremental_rejected(self):
  with self.assertRaises(RuntimeError): self.invoke(source=('system',),source_info=self.info)
  self.assertEqual(self.calls,[])
 def test_backuptool_rejected(self):
  self.ns['OPTIONS'].backuptool=True
  with self.assertRaises(RuntimeError): self.invoke()
  self.assertEqual(self.calls,[])
 def test_unsigned_rejected(self):
  self.ns['OPTIONS'].no_signing=True
  with self.assertRaises(RuntimeError): self.invoke()
  self.assertEqual(self.calls,[])
 def test_missing_verify_rejected(self):
  self.ns['OPTIONS'].verify=False
  with self.assertRaises(RuntimeError): self.invoke()
  self.assertEqual(self.calls,[])
 def test_missing_verity_rejected(self):
  del self.info['verity']
  with self.assertRaises(RuntimeError): self.invoke()
  self.assertEqual(self.calls,[])
 def test_false_verity_rejected(self):
  self.info['verity']='false'
  with self.assertRaises(RuntimeError): self.invoke()
  self.assertEqual(self.calls,[])
 def test_missing_verity_device_rejected(self):
  del self.info['system_verity_block_device']
  with self.assertRaises(RuntimeError): self.invoke()
  self.assertEqual(self.calls,[])
 def test_empty_verity_device_rejected(self):
  self.info['system_verity_block_device']=''
  with self.assertRaises(RuntimeError): self.invoke()
  self.assertEqual(self.calls,[])
 def test_mismatch_verity_device_rejected(self):
  self.info['system_verity_block_device']='/dev/block/by-name/vendor'
  with self.assertRaises(ValueError): self.invoke()
  self.assertEqual(self.calls,[])
 def test_unverified_vendor_rejected(self):
  self.info['vendor_fs_type']='erofs'
  self.info['fstab']['/vendor']=types.SimpleNamespace(
      fs_type='erofs',mount_point='/vendor',slotselect=False,
      device='/dev/block/platform/soc.0/f9824900.sdhci/by-name/vendor')
  with self.assertRaises(RuntimeError): self.invoke(target=('system','vendor'))
  self.assertEqual(self.calls,[])
 def test_missing_partition_rejected(self):
  with self.assertRaises(RuntimeError): self.invoke(target=())
  self.assertEqual(self.calls,[])
 def test_override_rejected(self):
  self.device.FullOTA_GetBlockDifferences=lambda:[self.diff('system','different',src=None)]
  with self.assertRaises(RuntimeError): self.invoke()
def synthetic_signed_probe():
 """Only explicitly supplied synthetic signed fixture, never owner keys.
 Device metadata is simulated; do not infer actual signed-table path agreement.
 """
 import hashlib
 raw_path=args.synthetic_signed_raw.resolve()
 sparse_path=args.synthetic_signed_sparse.resolve()
 assert all(p.is_file() and 0 < p.stat().st_size <= 32*1024*1024
            for p in (raw_path,sparse_path))
 raw=raw_path.read_bytes()
 size=len(raw)
 assert size>=4096 and size%4096==0
 verifier=args.synthetic_verity_verifier.resolve()
 pub=args.synthetic_public_key.resolve()
 assert verifier.is_file() and pub.is_file() and pub.stat().st_size==524
 def verify(path):
  out=subprocess.run([str(verifier),str(path),'-mincrypt',str(pub)],
      check=True,capture_output=True,text=True)
  assert any(line.strip()=='VERIFIED' for line in (out.stdout+'\n'+out.stderr).splitlines())
  print(path.name,'native synthetic signature verifier VERIFIED')
 def unexpected(*a,**kw): raise AssertionError("Unexpected diff/source-dependent helper")
 sys.modules['common']=types.SimpleNamespace(OPTIONS=types.SimpleNamespace(
     cache_size=64*1024*1024,stash_threshold=0.8),MakeTempFile=unexpected,Run=unexpected)
 from blockimgdiff import BlockImageDiff
 for kind,path in [('raw',args.synthetic_signed_raw.resolve()),
                   ('sparse',args.synthetic_signed_sparse.resolve())]:
  verify(path)
  with tempfile.TemporaryDirectory() as folder:
   root=pathlib.Path(folder)
   (root/'IMAGES').mkdir()
   image=root/'IMAGES/system.img'
   shutil.copyfile(path,image)
   archive=root/'target.zip'
   with zipfile.ZipFile(archive,'w') as z: z.write(image,'IMAGES/system.img')
   def make_temp(**kwargs):
    fd,p=tempfile.mkstemp(dir=root,**kwargs);os.close(fd);return p
   def run_tool(cmd):
    assert cmd[0]=='simg2img'
    return subprocess.run([str(tool),*cmd[1:]],check=True,capture_output=True).stdout
   ns={'os':os,'images':images,'sparse_img':sparse_img,'MakeTempFile':make_temp,
       'RunAndCheckOutput':run_tool}
   take(source/'common.py',{'GetDeclaredErofsPartitions','GetErofsFullImage'},ns)
   simulated='/dev/block/platform/soc.0/f9824900.sdhci/by-name/system'
   info={'system_fs_type':'erofs','verity':'true','verity_fec':'true',
         'system_verity_block_device':simulated,'system_size':size,
         'fstab':{'/system':types.SimpleNamespace(fs_type='erofs',mount_point='/system',
             slotselect=False,device=simulated)}}
   with zipfile.ZipFile(archive,'r') as z: img=ns['GetErofsFullImage']('system',str(root),z,info)
   assert img.total_blocks==img.care_map.size()==size//4096
   assert b''.join(img.ReadRangeSet(img.care_map))==raw
   prefix=str(root/'transfer')
   bd=BlockImageDiff(img,src=None,threads=1,version=4,disable_imgdiff=True)
   bd.Compute(prefix)
   lines=pathlib.Path(prefix+'.transfer.list').read_text().splitlines()
   data=pathlib.Path(prefix+'.new.dat').read_bytes()
   assert lines[:4]==['4',str(size//4096),'0','0']
   result=bytearray(b'?'*size);written=set();offset=0
   for line in lines[4:]:
    op,raw_ranges=line.split();assert op in ('new','zero')
    ranges=[int(i) for i in raw_ranges.split(',')]
    assert ranges[0]==len(ranges)-1 and ranges[0]%2==0
    for start,end in zip(ranges[1::2],ranges[2::2]):
     assert 0<=start<end<=size//4096
     for block in range(start,end):
      assert block not in written;written.add(block)
     extent=(end-start)*4096
     if op=='new':
      assert offset+extent<=len(data)
      result[start*4096:end*4096]=data[offset:offset+extent];offset+=extent
     else: result[start*4096:end*4096]=b'\0'*extent
   assert len(written)==size//4096 and offset==len(data)
   assert result==raw and pathlib.Path(prefix+'.patch.dat').stat().st_size==0
   recovered=root/'reconstructed.raw.img';recovered.write_bytes(result)
   verify(recovered)
   print(kind,'synthetic signed ALL blocks reproduced',size//4096,'SHA256',hashlib.sha256(result).hexdigest())
if __name__=='__main__':
 result=unittest.main(argv=[sys.argv[0]],verbosity=2,exit=False)
 if not result.result.wasSuccessful(): sys.exit(1)
 if all(optional): synthetic_signed_probe()
