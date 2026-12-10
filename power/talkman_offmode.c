/* Cooperate with the original Microsoft off-mode charger on RM-1104.
 * Read FAT16 and the BCD hive, find ONE existing global BootFlow value, modify only
 * its bit22 byte in one existing sector. No allocation, NV/GPT/firmware writes,
 * battery values, charging hardware controls or fabricated hardware states.
 * Any unexpected layout/state is a hard refusal before a write.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef HOST_TEST
#include <linux/fs.h>
#include <sys/system_properties.h>
#endif

#define IMAGE_SIZE 33554432U
#define INVALID UINT32_MAX
#define CHARGING_FLAG (1ULL << 22)
static uint8_t *image, *hive;
static uint32_t fat_base, data_base, cluster_bytes, hive_size, hive_map[128], hive_clusters;
static uint16_t rd16(const uint8_t *p) { return p[0] | ((uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | ((uint32_t)rd16(p+2) << 16); }
static uint64_t rd64(const uint8_t *p) { return rd32(p) | ((uint64_t)rd32(p+4) << 32); }
__attribute__((noreturn)) static void fail(const char *why) { fprintf(stderr,"talkman-offmode: refused: %s\n",why); exit(1); }
static void require(int ok,const char *why) { if (!ok) fail(why); }

static int name_equal(const uint8_t *p,unsigned bytes,int ascii,const char *want) {
    size_t n=strlen(want);
    if (bytes!=(ascii?n:2*n)) return 0;
    for (size_t i=0;i<n;i++) {
        if (!ascii && p[2*i+1]) return 0;
        if (tolower((unsigned char)p[ascii?i:2*i])!=tolower((unsigned char)want[i])) return 0;
    }
    return 1;
}

static uint32_t cluster_offset(uint32_t c) {
    require(c>=2 && c<0xfff0 && 2*c+2<=254*512,"invalid FAT16 cluster");
    uint32_t o=data_base+(c-2)*cluster_bytes;
    require(o<=IMAGE_SIZE-cluster_bytes,"cluster outside EFIESP"); return o;
}

static int lookup_dir(const uint8_t *raw,uint32_t bytes,const char name[11],uint8_t entry[32]) {
    for (uint32_t i=0;i+32<=bytes;i+=32) {
        const uint8_t *e=raw+i;
        if (!e[0]) break;
        if (e[0]==0xe5 || e[11]==0x0f || (e[11]&8)) continue;
        if (!memcmp(e,name,11)) { memcpy(entry,e,32); return 1; }
    }
    return 0;
}

static void find_bcd(void) {
    require(!memcmp(image+3,"MSDOS5.0",8) && image[510]==0x55 && image[511]==0xaa,"unexpected FAT signature");
    require(rd16(image+11)==512 && image[13]==1 && rd16(image+14)==4 && image[16]==2 && rd16(image+17)==512 && rd16(image+22)==254,"unexpected FAT geometry");
    fat_base=4*512;cluster_bytes=512;
    require(!memcmp(image+fat_base,image+fat_base+254*512,254*512),"FAT copies differ");
    uint32_t root=(4+2*254)*512;data_base=root+512*32;
    const char names[][12]={"EFI        ","MICROS~1   ","BOOT       ","BCD        "};
    uint8_t e[32]; const uint8_t *dir=image+root;uint32_t dir_size=512*32;
    uint8_t directory[65536];
    for (unsigned depth=0;depth<4;depth++) {
        require(lookup_dir(dir,dir_size,names[depth],e),"BCD path missing");
        uint32_t c=rd16(e+26);
        if (depth==3) {
            require(!(e[11]&0x10),"BCD is a directory");hive_size=rd32(e+28);
            require(hive_size>=8192 && hive_size<=65536 && !(hive_size%4096),"unexpected BCD size");
            hive=malloc(hive_size); require(hive!=NULL,"allocation failure");
            uint32_t done=0;hive_clusters=0;
            while (c<0xfff8 && done<hive_size) {
                uint32_t off=cluster_offset(c);
                for (unsigned i=0;i<hive_clusters;i++) require(hive_map[i]!=off,"BCD FAT cycle");
                require(hive_clusters<128,"BCD too fragmented");hive_map[hive_clusters++]=off;
                memcpy(hive+done,image+off,512);done+=512;c=rd16(image+fat_base+2*c);
            }
            require(done==hive_size && c>=0xfff8,"BCD chain length mismatch");return;
        }
        require(e[11]&0x10,"BCD path component is not directory");
        dir_size=0;
        while (c<0xfff8) {
            require(dir_size+512<=sizeof(directory),"directory chain too long/cyclic");
            memcpy(directory+dir_size,image+cluster_offset(c),512);dir_size+=512;
            c=rd16(image+fat_base+2*c);
        }
        dir=directory;
    }
    fail("BCD not found");
}

/* Offsets in registry lists refer to allocated cells, relative to first HBIN. */
static uint32_t cell(uint32_t relative,uint32_t need) {
    require(relative<=hive_size-4100,"registry cell outside hive");
    uint32_t at=4096+relative;int32_t span=(int32_t)rd32(hive+at);
    require(span<0 && span!=INT32_MIN,"registry cell not allocated");
    uint32_t bytes=(uint32_t)(-span);
    require(bytes>=need+4 && bytes<=hive_size-at && !(bytes%8),"invalid registry cell size");
    return at+4;
}

static uint32_t key(uint32_t rel) {
    uint32_t at=cell(rel,0x4c);require(!memcmp(hive+at,"nk",2),"expected registry key");return at;
}

static uint32_t sublist(uint32_t rel,const char *wanted,unsigned depth) {
    require(depth<8,"registry subkey list recursion");
    uint32_t at=cell(rel,4),n=rd16(hive+at+2);require(n<=512,"too many registry subkeys");
    const uint8_t *list=hive+at;unsigned stride;
    if (!memcmp(list,"ri",2)) stride=4;
    else if (!memcmp(list,"li",2)) stride=4;
    else if (!memcmp(list,"lf",2)||!memcmp(list,"lh",2)) stride=8;
    else fail("unexpected subkey list type");
    cell(rel,4+n*stride);
    uint32_t found=INVALID;
    for (unsigned i=0;i<n;i++) {
        uint32_t child=rd32(list+4+i*stride),match=INVALID;
        if (!memcmp(list,"ri",2)) match=sublist(child,wanted,depth+1);
        else {
            uint32_t k=key(child),len=rd16(hive+k+0x48);
            cell(child,0x4c+len);
            if (name_equal(hive+k+0x4c,len,!!(rd16(hive+k+2)&0x20),wanted)) match=child;
        }
        if (match!=INVALID) { require(found==INVALID,"duplicate registry key");found=match; }
    }
    return found;
}

static uint32_t child(uint32_t parent,const char *name) {
    uint32_t k=key(parent);require(rd32(hive+k+0x14)>0,"registry path missing");
    uint32_t rel=sublist(rd32(hive+k+0x1c),name,0);require(rel!=INVALID,"registry subkey missing");return rel;
}

static uint32_t charging_value(void) {
    require(!memcmp(hive,"regf",4),"invalid registry header");
    require(rd32(hive+4)==rd32(hive+8),"dirty registry hive");
    require(rd32(hive+0x28)==hive_size-4096,"registry HBIN length mismatch");
    uint32_t crc=0;for (unsigned i=0;i<0x1fc;i+=4) crc^=rd32(hive+i);
    if (crc==UINT32_MAX) crc=UINT32_MAX-1; else if (!crc) crc=1;
    require(crc==rd32(hive+0x1fc),"registry header checksum mismatch");
    uint32_t k=rd32(hive+0x24);
    const char *parts[]={"Objects","{7ea2e1ac-2e61-4728-aaa3-896d9d0a9f0e}","Elements","25000aaa"};
    for (unsigned i=0;i<4;i++) k=child(k,parts[i]);
    uint32_t at=key(k),count=rd32(hive+at+0x24);
    require(count>0 && count<=16,"unexpected value count");
    uint32_t list=cell(rd32(hive+at+0x28),4*count),result=INVALID;
    for (unsigned i=0;i<count;i++) {
        uint32_t rel=rd32(hive+list+4*i),v=cell(rel,0x14),len=rd16(hive+v+2);
        require(!memcmp(hive+v,"vk",2),"invalid value record");cell(rel,0x14+len);
        if (!name_equal(hive+v+0x14,len,!!(rd16(hive+v+0x10)&1),"Element")) continue;
        require(result==INVALID && rd32(hive+v+4)==8 && rd32(hive+v+0xc)==3,"unexpected BootFlow value");
        result=cell(rd32(hive+v+8),8);
    }
    require(result!=INVALID,"BootFlow Element missing");
    require(rd64(hive+result)==0 || rd64(hive+result)==CHARGING_FLAG,"refuse unrelated BootFlow bits");
    return result;
}

static void io_read(int fd,void *data,size_t bytes,off_t off) {
    size_t done=0;while (done<bytes) { ssize_t n=pread(fd,(uint8_t*)data+done,bytes-done,off+done);require(n>0,"short storage read");done+=(size_t)n; }
}

int main(int argc,char **argv) {
    const char *path="/dev/block/mmcblk0p35";int target=-1;
#ifdef HOST_TEST
    require(argc==4 && !strcmp(argv[1],"--image"),"host syntax: --image FILE status|arm|disarm");
    path=argv[2];if (!strcmp(argv[3],"arm")) target=1;else if (!strcmp(argv[3],"disarm")) target=0;else require(!strcmp(argv[3],"status"),"invalid host action");
#else
    require(argc==2,"expected --status, --boot or --shutdown");
    char model[PROP_VALUE_MAX]={0},powerctl[PROP_VALUE_MAX]={0};
    __system_property_get("ro.product.device",model);require(!strcmp(model,"talkman"),"wrong handset");
    if (!strcmp(argv[1],"--boot")) target=0;
    else if (!strcmp(argv[1],"--shutdown")) {
        __system_property_get("sys.powerctl",powerctl);
        if (!strncmp(powerctl,"shutdown",8) && (!powerctl[8]||powerctl[8]==',')) target=1;
        else if (!strncmp(powerctl,"reboot",6) && (!powerctl[6]||powerctl[6]==',')) target=0;
        else fail("no recognized shutdown/reboot request");
    } else require(!strcmp(argv[1],"--status"),"invalid handset action");
    FILE *mounts=fopen("/proc/mounts","re");require(mounts!=NULL,"cannot inspect mounts");
    char line[1024];while (fgets(line,sizeof(line),mounts)) require(!strstr(line,"mmcblk0p35 ")&&!strstr(line,"EFIESP "),"EFIESP mounted");fclose(mounts);
#endif
    int fd=open(path,(target<0?O_RDONLY:O_RDWR)|O_CLOEXEC);require(fd>=0,"cannot open EFIESP");
    require(flock(fd,LOCK_EX|LOCK_NB)==0,"another EFI writer holds lock");
    struct stat st;require(fstat(fd,&st)==0,"cannot stat EFIESP");
#ifdef HOST_TEST
    require(S_ISREG(st.st_mode) && st.st_size==IMAGE_SIZE,"wrong image file size/type");
#else
    uint64_t size=0;require(S_ISBLK(st.st_mode) && ioctl(fd,BLKGETSIZE64,&size)==0 && size==IMAGE_SIZE,"wrong block size/type");
#endif
    image=malloc(IMAGE_SIZE);require(image!=NULL,"allocation failed");io_read(fd,image,IMAGE_SIZE,0);
    find_bcd();uint32_t pos=charging_value();int old=rd64(hive+pos)!=0;
    if (target>=0 && old!=target) {
        uint32_t byte=pos+2;require(byte/512<hive_clusters,"value mapping outside file");
        uint32_t sector=hive_map[byte/512],within=byte%512;
        uint8_t before[512],after[512],check[512];io_read(fd,before,512,sector);
        require(!memcmp(before,image+sector,512),"storage changed during validation");
        require(before[within]==(old?0x40:0),"value byte changed");memcpy(after,before,512);after[within]=target?0x40:0;
        require(pwrite(fd,after,512,sector)==512,"short sector write");require(fsync(fd)==0,"sector flush failed");
        io_read(fd,check,512,sector);require(!memcmp(after,check,512),"sector readback differs");
    }
    close(fd);free(hive);free(image);
    const char *state=(target<0?old:target)?"armed":"disarmed";
    printf("talkman-offmode: native charging policy %s%s\n",state,target<0?" (read only)":"; sector verified");
#ifndef HOST_TEST
    if (target>=0) {
        __system_property_set("sys.talkman.offmode_policy",state);
        int logfd=open("/dev/kmsg",O_WRONLY|O_CLOEXEC);
        if (logfd>=0) { dprintf(logfd,"talkman-offmode: %s %s; verified BCD policy only\n",argv[1],state);close(logfd); }
    }
#endif
    return 0;
}
