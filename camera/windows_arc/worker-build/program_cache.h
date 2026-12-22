/* Included only by the staged worker bridge, on the serialized EGL thread. */
static const unsigned char *(*driver_string)(GLenum);
static void (*program_hint)(GLuint,GLenum,GLint);
static void (*program_load)(GLuint,GLenum,const void *,GLsizei);
static void (*program_save)(GLuint,GLsizei,GLsizei *,GLenum *,void *);

static uint64_t cache_hash(uint64_t h,const void *data,size_t n)
{
    const unsigned char *p=data;
    while (n--) h=(h ^ *p++)*1099511628211ULL;
    return h;
}
static uint64_t cache_string(uint64_t h,const char *s)
{
    return cache_hash(h,s,strlen(s)+1);
}
static uint64_t cache_environment(void)
{
    int fd=open("/proc/self/exe",O_RDONLY|O_CLOEXEC);
    if (fd<0) return 0;
    uint64_t h=14695981039346656037ULL;
    unsigned char buf[8192];
    ssize_t n;
    while ((n=read(fd,buf,sizeof buf))>0) h=cache_hash(h,buf,(size_t)n);
    close(fd);
    if (n<0) return 0;
    for (unsigned i=0x1f00;i<=0x1f02;i++) {
        const char *s=(const char *)driver_string(i);
        if (!s || !*s) return 0;
        h=cache_string(h,s);
    }
    return h;
}
struct binary_header {uint64_t key,checksum; uint32_t size,format;};
enum { BINARY_LIMIT=4*1024*1024 };
static uint64_t cache_key(struct gobj *vs,struct gobj *ps,char *path)
{
    static uint64_t base;
    if (!program_cache || !vs || !ps) return 0;
    if (!base) base=cache_environment();
    if (!base) { program_cache=0; return 0; }
    uint64_t pair=cache_string(cache_string(14695981039346656037ULL,vs->shader->sha),ps->shader->sha);
    snprintf(path,128,"/data/vendor/camera/arc-gl-%08x%08x.bin",(unsigned)(pair>>32),(unsigned)pair);
    return cache_string(cache_string(base^pair,vs->shader->glsl),ps->shader->glsl);
}
static int cache_restore(GLuint p,uint64_t key,const char *path)
{
    if (!key) return 0;
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    struct binary_header h;
    GLint ok=0;
    if (fd>=0) {
        if (read(fd,&h,sizeof h)==sizeof h && h.key==key && h.size && h.size<=BINARY_LIMIT) {
            void *data=malloc(h.size);
            if (data && read(fd,data,h.size)==(ssize_t)h.size &&
                cache_hash(key^h.format,data,h.size)==h.checksum) {
                program_load(p,h.format,data,h.size);
                p_glGetProgramiv(p,GL_LINK_STATUS,&ok);
                if (p_glGetError()) ok=0;
            }
            free(data);
        }
        close(fd);
    }
    if (!ok) program_hint(p,0x8257,1); /* GL_PROGRAM_BINARY_RETRIEVABLE_HINT */
    return ok;
}
static void cache_store(GLuint p,uint64_t key,const char *path)
{
    GLint n=0;
    p_glGetProgramiv(p,0x8741,&n);
    if (n<=0 || n>BINARY_LIMIT) return;
    void *data=malloc(n);
    if (!data) return;
    GLsizei used=0;
    GLenum fmt=0;
    program_save(p,n,&used,&fmt,data);
    if (!p_glGetError() && used>0 && used<=n) {
        struct binary_header h={key,cache_hash(key^fmt,data,used),(unsigned)used,fmt};
        char tmp[160];
        snprintf(tmp,sizeof tmp,"%s.tmp",path);
        unlink(tmp);
        int fd=open(tmp,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
        if (fd>=0) {
            int good=write(fd,&h,sizeof h)==sizeof h && write(fd,data,used)==used;
            if (close(fd) || !good || rename(tmp,path)) unlink(tmp);
        }
    }
    free(data);
}
