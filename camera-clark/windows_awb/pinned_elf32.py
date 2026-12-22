"""Small stdlib ELF32-LE reader for the hash-pinned ARM hook builder only."""
import struct
class Section(dict):
 def __init__(self,elf,values):
  super().__init__(zip(['sh_name','sh_type','sh_flags','sh_addr','sh_offset','sh_size','sh_link','sh_info','sh_addralign','sh_entsize'],values));self.elf=elf
 def data(self):return self.elf.raw[self['sh_offset']:self['sh_offset']+self['sh_size']]
 def iter_symbols(self):
  assert self['sh_type']in(2,11)and self['sh_entsize']==16
  strings=self.elf.sections[self['sh_link']].data()
  for off in range(0,self['sh_size'],16):
   name,value,size,info,other,index=struct.unpack_from('<IIIBBH',self.data(),off)
   result=Symbol(st_value=value);result.name=strings[name:strings.index(b'\0',name)].decode();yield result
 def get_symbol(self,index):return list(self.iter_symbols())[index]
 def iter_relocations(self):
  assert self['sh_type']==9 and self['sh_entsize']==8
  for off in range(0,self['sh_size'],8):
   address,info=struct.unpack_from('<II',self.data(),off);yield dict(r_offset=address,r_info_sym=info>>8)
class Symbol(dict):pass
class ELFFile(dict):
 def __init__(self,file):
  self.raw=file.read();assert self.raw[:7]==b'\x7fELF\x01\x01\x01'and struct.unpack_from('<H',self.raw,18)[0]==40
  phoff,shoff=struct.unpack_from('<II',self.raw,28);phsize,phnum,shsize,shnum,shstrings=struct.unpack_from('<5H',self.raw,42)
  super().__init__(e_machine='EM_ARM',e_phoff=phoff,e_phentsize=phsize);self.elfclass=32
  self.segments=[]
  for i in range(phnum):
   assert phsize==32
   v=list(struct.unpack_from('<8I',self.raw,phoff+i*phsize));v[0]='PT_LOAD'if v[0]==1 else v[0]
   self.segments.append(dict(zip(['p_type','p_offset','p_vaddr','p_paddr','p_filesz','p_memsz','p_flags','p_align'],v)))
  assert shsize==40
  self.sections=[Section(self,struct.unpack_from('<10I',self.raw,shoff+i*shsize))for i in range(shnum)]
  strings=self.sections[shstrings].data();self.names={strings[s['sh_name']:strings.index(b'\0',s['sh_name'])].decode():s for s in self.sections}
 def iter_segments(self):return iter(self.segments)
 def get_section_by_name(self,name):return self.names.get(name)
