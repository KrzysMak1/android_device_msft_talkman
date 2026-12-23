/* Neutral local temporary files only; callers/ownership changes are not executed. */
#define _LARGEFILE64_SOURCE 1
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <cassert>
#include <functional>
#include <string>
#include <vector>

enum Mode { Missing, Native, NativeThenMissing, Denied, Invalid, DiskFull, NoPerm, ReadFail, WriteFail, ZeroWrite, ReadShortWriteShort, EOFShort };
static Mode mode;
static int src, dst, copies, reads, writes, own, perms;
static int native_errno=0;
static bool read_interrupted=false, write_interrupted=false;
static std::string err;
static ssize_t test_copy(int in, loff_t* ip, int out, loff_t* op, size_t n, unsigned flags) {
    assert(in==src && out==dst && flags==0); ++copies;
    if (mode==Denied || mode==Invalid || mode==DiskFull || mode==NoPerm) {
        errno = mode==Denied?EACCES:mode==Invalid?EINVAL:mode==NoPerm?EPERM:ENOSPC;
        return -1;
    }
    if (mode==Native || (mode==NativeThenMissing && copies==1)) {
        char buffer[97]; auto count=::pread64(in,buffer,std::min(n,sizeof(buffer)),*ip);
        if (count<=0) return count;
        assert(::pwrite64(out,buffer,count,*op)==count);
        *ip+=count; *op+=count;
        return count;
    }
    errno=ENOSYS; return -1;
}
[[maybe_unused]] static ssize_t test_pread(int fd, void* buf, size_t n, off64_t off) {
    assert(fd==src); ++reads;
    if (mode==ReadFail) { errno=EIO; return -1; }
    if (mode==ReadShortWriteShort && !read_interrupted) { read_interrupted=true;errno=EINTR;return -1; }
    if (mode==ReadShortWriteShort) n=std::min(n,size_t(23));
    return ::pread64(fd,buf,n,off);
}
[[maybe_unused]] static ssize_t test_pwrite(int fd, const void* buf, size_t n, off64_t off) {
    assert(fd==dst); ++writes;
    if (mode==WriteFail) { errno=ENOSPC; return -1; }
    if (mode==ZeroWrite) return 0;
    if (mode==ReadShortWriteShort && !write_interrupted) { write_interrupted=true;errno=EINTR;return -1; }
    if (mode==ReadShortWriteShort) n=std::min(n,size_t(11));
    return ::pwrite64(fd,buf,n,off);
}
static int test_chown(int fd, uid_t uid, gid_t gid) { assert(fd==dst && uid==123 && gid==123); ++own; return 0; }
static int test_chmod(int fd, mode_t m) { assert(fd==dst && m==0640 && own==1); ++perms; return 0; }
#define copy_file_range test_copy
#define pread64 test_pread
#define pwrite64 test_pwrite
#define fchown test_chown
#define fchmod test_chmod
#include "checked_function.inc"
#undef copy_file_range
#undef pread64
#undef pwrite64
#undef fchown
#undef fchmod

static std::string payload;
static void reset(Mode m) {
    mode=m; copies=reads=writes=own=perms=native_errno=0;err.clear();read_interrupted=write_interrupted=false;
    assert(ftruncate(dst,0)==0);
    assert(lseek(src,19,SEEK_SET)==19 && lseek(dst,7,SEEK_SET)==7);
}
static bool run(size_t size) {
    bool ok=copy_simple_file(src,dst,123,123,0100640,size,[](const char* s){err=s;native_errno=errno;});
    assert(lseek(src,0,SEEK_CUR)==19 && lseek(dst,0,SEEK_CUR)==7);
    if(ok) assert(own==1 && perms==1 && err.empty());
    else assert(!own && !perms && !err.empty());
    return ok;
}
int main(int argc,char** argv) {
    assert(argc==2); std::string root=argv[1],in=root+"/input",out=root+"/output";
    int seed=open(in.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);assert(seed>=0);
    for (size_t i=0;i<49159;++i) payload.push_back(static_cast<char>(i*31+7));
    assert(::write(seed,payload.data(),payload.size())==static_cast<ssize_t>(payload.size()));close(seed);
    src=open(in.c_str(),O_RDONLY|O_CLOEXEC);dst=open(out.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);assert(src>=0&&dst>=0);
    // Use a separate ordinary read descriptor solely to inspect output.
    int check=open(out.c_str(),O_RDONLY|O_CLOEXEC);assert(check>=0);
    auto verify=[&](size_t size){struct stat s{};assert(fstat(check,&s)==0&&static_cast<size_t>(s.st_size)==size);std::string b(size,'\0');assert(::pread64(check,b.data(),size,0)==static_cast<ssize_t>(size));assert(b==payload.substr(0,size));};
    reset(Missing);if(!run(payload.size())){puts("ENOSYS: missing buffered copy");return 1;}assert(copies==1 && reads>0 && writes>0);verify(payload.size());
    reset(Native);assert(run(payload.size())&&copies>1&&!reads&&!writes);verify(payload.size());
    reset(ReadShortWriteShort);assert(run(payload.size())&&copies==1&&read_interrupted&&write_interrupted);verify(payload.size());
    reset(Missing);assert(run(0)&&!reads&&!writes&&!copies);verify(0);
    reset(Missing);assert(run(191)&&copies==1);verify(191);
    reset(EOFShort);assert(run(payload.size()+19)&&copies==1);verify(payload.size());
    for(Mode m:{Denied,Invalid,NoPerm,DiskFull}){reset(m);assert(!run(payload.size())&&copies==1&&!reads&&!writes);assert(native_errno==(m==Denied?EACCES:m==Invalid?EINVAL:m==NoPerm?EPERM:ENOSPC));verify(0);}
    reset(NativeThenMissing);assert(!run(payload.size())&&copies==2&&!reads&&!writes&&native_errno==ENOSYS);verify(97);
    reset(ReadFail);assert(!run(payload.size())&&reads==1&&!writes&&native_errno==EIO);verify(0);
    reset(WriteFail);assert(!run(payload.size())&&reads==1&&writes==1&&native_errno==ENOSPC);verify(0);
    reset(ZeroWrite);assert(!run(payload.size())&&reads==1&&writes==1&&native_errno==EIO);verify(0);
    // Existing descriptor-only validation, without touching paths or metadata
    // inside copy_simple_file. Use only our neutral fixture's ordinary fds.
    auto reject = [&](size_t size) {
        mode=Missing;copies=reads=writes=own=perms=0;err.clear();native_errno=0;
        assert(!copy_simple_file(src,dst,123,123,0100640,size,
                                [](const char* msg){err=msg;native_errno=errno;}));
        assert(copies==1&&!reads&&!writes&&!own&&!perms&&native_errno==EINVAL);
    };
    int olddst=dst, oldsrc=src;
    dst=open(in.c_str(),O_WRONLY|O_CLOEXEC);assert(dst>=0);reject(7);close(dst);dst=olddst;
    dst=open(out.c_str(),O_WRONLY|O_APPEND|O_CLOEXEC);assert(dst>=0);reject(7);close(dst);dst=olddst;
    int pipe_ends[2];assert(pipe(pipe_ends)==0);src=pipe_ends[0];reject(7);close(pipe_ends[0]);close(pipe_ends[1]);src=oldsrc;
    if (sizeof(size_t)>4) reject(static_cast<size_t>(UINT64_MAX));
    close(check);close(dst);close(src);return 0;
}
