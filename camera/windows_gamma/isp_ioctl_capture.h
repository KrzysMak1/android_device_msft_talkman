#ifndef TALKMAN_ISP_IOCTL_CAPTURE_H
#define TALKMAN_ISP_IOCTL_CAPTURE_H
#include <stdint.h>
#include <string.h>
#include <sys/uio.h>
#include <unistd.h>
/* Exact ARM32 native + kernel compat layouts. No arbitrary register access. */
struct vfe_cfg32 {uint16_t num_cfg,cmd_len;uint32_t data,commands;};
struct vfe_list32 {struct vfe_cfg32 cfg;uint32_t next,next_size;};
struct vfe_reg32 {uint32_t offset,data_offset,length,type;};
struct vfe_demux_packet {uint32_t registers[7],node_index;};
_Static_assert(sizeof(struct vfe_cfg32)==12,"pinned native cfg ABI");
_Static_assert(sizeof(struct vfe_list32)==20,"pinned native linked-list ABI");
_Static_assert(sizeof(struct vfe_reg32)==16,"pinned native register ABI");
static int vfe_copy_memory(void *to,const void *from,size_t bytes){
 if(!to||!from||!bytes)return 1;
 struct iovec local={to,bytes},remote={(void*)from,bytes};
 return process_vm_readv(getpid(),&local,1,&remote,1,0)!=(ssize_t)bytes;
}
static int vfe_extract_demux(const void *head,struct vfe_demux_packet *out){
 if(!out)return 1;memset(out,0,sizeof(*out));if(!head)return 1;
 uint32_t seen[100];uintptr_t current=(uintptr_t)head;unsigned matches=0;
 struct vfe_demux_packet result={0};
 for(unsigned index=0;index<100;index++){
  for(unsigned previous=0;previous<index;previous++)if(seen[previous]==current)return 1;
  seen[index]=current;struct vfe_list32 node;
  if(vfe_copy_memory(&node,(const void*)current,sizeof(node)))return 1;
  if(node.cfg.num_cfg==1&&node.cfg.cmd_len==28){
   struct vfe_reg32 reg;
   if(vfe_copy_memory(&reg,(const void*)(uintptr_t)node.cfg.commands,sizeof(reg)))return 1;
   if(reg.offset==0x424&&reg.data_offset==0&&reg.length==28&&reg.type==0){
    if(++matches!=1||vfe_copy_memory(result.registers,(const void*)(uintptr_t)node.cfg.data,28))return 1;
    result.node_index=index;
   }
  }
  if(!node.next){if(matches!=1)return 1;*out=result;return 0;}
  if(node.next_size!=20)return 1;current=node.next;
 }
 return 1;
}
#endif
