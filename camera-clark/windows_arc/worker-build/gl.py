from pathlib import Path
import sys
p=Path(sys.argv[1])
s=p.read_text()
def sub(a,b):
    global s
    assert s.count(a)==1,a
    s=s.replace(a,b)
sub('static int g_load_gl(void){','#include "program_cache.h"\nstatic int g_load_gl(void){')
sub(' GLF(GLLOAD)',''' GLF(GLLOAD)
 if(program_cache){
  *(void**)&driver_string=dlsym(gles,"glGetString");
  *(void**)&program_load=dlsym(gles,"glProgramBinary");
  *(void**)&program_save=dlsym(gles,"glGetProgramBinary");
  *(void**)&program_hint=dlsym(gles,"glProgramParameteri");
  if(!driver_string || !program_load || !program_save || !program_hint)program_cache=0;
 }''')
i=s.index('p_glAttachShader(p,vs->gl)')
j=s.index(' if(!ok)',i)
link=s[i:j].replace('GLint ok=0;','')
s=s[:i]+'''char path[128]; uint64_t key=cache_key(vs,ps,path);
 GLint ok=cache_restore(p,key,path);
 if (!ok) {
  '''+link+'''
  if(ok && key)cache_store(p,key,path);
 }
'''+s[j:]
sub('  d->pending=s->format==DXGI_NV12?2:1;return;', '''  d->pending=s->format==DXGI_NV12?2:1;
  if(pbo_flush && d->pending==2)p_glFlush();
  return;''')
sub('p_glBindBuffer(GL_PIXEL_PACK_BUFFER,0);d->pending=0;', '''p_glBindBuffer(GL_PIXEL_PACK_BUFFER,0);d->pending=0;
 if(shot_time)read_end_us=worker_tick_us();''')
p.write_text(s)
