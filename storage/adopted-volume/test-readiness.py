#!/usr/bin/env python3
"""Extract actual PrivateVolume::doMount and check only an in-RAM call-order contract.
Never link or invoke Android vold, mount, directory operations or SELinux tools.
"""
from pathlib import Path
import subprocess,sys,tempfile
src=Path(sys.argv[1]).read_text(); start=src.index('status_t PrivateVolume::doMount()'); end=src.index('\nvoid PrivateVolume::doPostMount()',start); actual=src[start:end]
fixture=r'''
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
#include <iostream>
using std::string; using status_t=int;
constexpr int OK=0, AID_ROOT=0,AID_SYSTEM=1000,AID_MEDIA_RW=1023, AID_SHELL=2000, FS_CASEFOLD_FL=0x40;
struct Log{ template<class T> Log& operator<<(const T&){return *this;} }; #define LOG(x) Log()
#define PLOG(x) Log()
#define TEMP_FAILURE_RETRY(x) (x)
static const string real="/mnt/expand/TEST"; static const string tmp="/mnt/vold_check_TESTXX";
static std::vector<string> events; static int meta, check, tprep, cleanup, rprep,mountres,mkfail; static string type;
static string StringPrintf(const char* fmt,const char* s){char buf[200];snprintf(buf,sizeof(buf),fmt,s);return buf;}
static int PrepareDir(const string&p,int mode,int uid,int gid,int attrs=0){(void)attrs; if(p==real||p==tmp){if(mode!=0700||uid!=AID_ROOT||gid!=AID_ROOT)abort();events.push_back("prep:"+p);return p==real?rprep:tprep;}events.push_back("subdir:"+p);return 0;}
[[maybe_unused]] static char* fake_mkdtemp(char* p){events.push_back("make:unique-temp");if(mkfail)return nullptr;std::memcpy(p,tmp.c_str(),tmp.size()+1);return p;}
#define mkdtemp fake_mkdtemp
[[maybe_unused]] static int fake_rmdir(const char*p){events.push_back("remove:"+string(p));return p==tmp?cleanup:0;}
#define rmdir fake_rmdir
namespace ext4{int Check(const string&s,const string&p,bool trusted){if(s!="/fake/dm"||!trusted)abort();events.push_back("ext4-check:"+p);return check;}int Mount(const string&s,const string&p,bool ro,bool remount,bool exec,const string&opts,bool trusted){if(s!="/fake/dm"||p!=real||ro||remount||!exec||!opts.empty()||!trusted)abort();events.push_back("ext4-mount");return mountres;}}
namespace f2fs{int Check(const string&s,bool trusted){if(s!="/fake/dm"||!trusted)abort();events.push_back("f2fs-check");return check;}int Mount(const string&s,const string&p,const string&opts,bool trusted){if(s!="/fake/dm"||p!=real||!opts.empty()||!trusted)abort();events.push_back("f2fs-mount");return mountres;}}
static void RestoreconRecursive(const string&p){if(p!=real)abort();events.push_back("restore");} static bool IsSdcardfsUsed(){return false;}
struct PrivateVolume{string mPath,mFsUuid="TEST",mFsType,mDmDevPath="/fake/dm";int readMetadata(){events.push_back("metadata");mFsType=type;return meta;}void setPath(const string&p){if(p!=real)abort();events.push_back("setpath");}string getId(){return "id";}status_t doMount();};
@ACTUAL@
static int tests,failed;
static bool prefix(const std::vector<string>&expected){return events.size()>=expected.size() && std::equal(expected.begin(),expected.end(),events.begin());}
static void test(const char*name,string fs,int m,int ck,int tp,int cl,int rp,int mo,int ret,std::vector<string> order,bool sub=false,int mf=0){events.clear();type=fs;mkfail=mf;meta=m;check=ck;tprep=tp;cleanup=cl;rprep=rp;mountres=mo;PrivateVolume vol;int result=vol.doMount();bool good=result==ret && prefix(order) && (sub?events.size()>order.size():events.size()==order.size());++tests;if(!good){++failed;std::cout<<"FAIL "<<name<<" got="<<result<<" events=";for(auto& x:events)std::cout<<x<<",";std::cout<<"\n";}else std::cout<<"PASS "<<name<<"\n";}
int main(){const string pr="prep:"+real,pt="prep:"+tmp,rm="remove:"+tmp,rr="remove:"+real,ec="ext4-check:"+tmp; const string h="metadata",p="setpath",mk="make:unique-temp";
 test("ext4_success", "ext4",0,0,0,0,0,0,0,{h,p,mk,pt,ec,rm,pr,"ext4-mount","restore"},true);
 test("ext4_repaired", "ext4",0,1,0,0,0,0,0,{h,p,mk,pt,ec,rm,pr,"ext4-mount","restore"},true);
 test("ext4_check_error_no_exposure", "ext4",0,2,0,0,0,0,-EIO,{h,p,mk,pt,ec,rm});
 test("ext4_unique_temp_failure", "ext4",0,0,0,0,0,0,-EIO,{h,p,mk},false,1);
 test("ext4_temp_prepare_failure", "ext4",0,0,-1,0,0,0,-EIO,{h,p,mk,pt,rm});
 test("ext4_temp_cleanup_failure", "ext4",0,0,0,-1,0,0,-EIO,{h,p,mk,pt,ec,rm});
 test("ext4_real_prepare_failure", "ext4",0,0,0,0,-1,0,-EIO,{h,p,mk,pt,ec,rm,pr});
 test("ext4_real_mount_failure", "ext4",0,0,0,0,0,-1,-EIO,{h,p,mk,pt,ec,rm,pr,"ext4-mount",rr});
 test("f2fs_success", "f2fs",0,0,0,0,0,0,0,{h,p,"f2fs-check",pr,"f2fs-mount","restore"},true);
 test("f2fs_check_failure", "f2fs",0,2,0,0,0,0,-EIO,{h,p,"f2fs-check"});
 test("f2fs_real_prepare_failure", "f2fs",0,0,0,0,-1,0,-EIO,{h,p,"f2fs-check",pr});
 test("f2fs_real_mount_failure", "f2fs",0,0,0,0,0,-1,-EIO,{h,p,"f2fs-check",pr,"f2fs-mount",rr});
 test("unsupported_no_exposure", "unknown",0,0,0,0,0,0,-EIO,{h,p});
 test("metadata_failure", "ext4",1,0,0,0,0,0,-EIO,{h});
 std::cout<<"TOTAL "<<tests-failed<<"/"<<tests<<"\n";return failed?1:0;}
'''.replace('; #define LOG', ';\n#define LOG').replace('@ACTUAL@',actual)
with tempfile.TemporaryDirectory() as td:
 p=Path(td)/'test.cpp';p.write_text(fixture);exe=Path(td)/'test';subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=undefined',str(p),'-o',str(exe)],check=True);sys.exit(subprocess.run([str(exe)]).returncode)
