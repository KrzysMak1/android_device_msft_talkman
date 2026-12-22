#ifndef TALKMAN_VFE_FRAME_EVENT_CORE_H
#define TALKMAN_VFE_FRAME_EVENT_CORE_H
/* PRIVATE read-only observation of the pinned native event/compat ABI.
 * No ioctl, device open, input write, replay, lock or applied-frame inference.
 * Exact PIX notification below is emitted at EPOCH0, not sensor start. */
#include "isp_ioctl_observer_core.h"
#include <stddef.h>
#define VFE_EVENT_DEQUEUE_REQUEST 0x80805659u
#define VFE_REGISTER_UPDATE_REQUEST 0xc00456ccu
#define VFE_KERNEL_REG_UPDATE 0x08000000u
#define VFE_KERNEL_PIX_EPOCH0 0x08000300u
struct vfe_event32 {
 uint32_t type,pad;uint8_t payload[64];uint32_t pending,sequence;
 int32_t timestamp_sec,timestamp_nsec;uint32_t id,reserved[8],tail_pad;
};
struct vfe_event_payload32 {int32_t wall_sec,wall_usec,mono_sec,mono_usec;uint32_t frame;uint8_t other[44];};
_Static_assert(sizeof(struct vfe_event32)==128,"pinned ARM32 v4l2_event ABI");
_Static_assert(offsetof(struct vfe_event32,payload)==8,"v4l2 union alignment");
_Static_assert(offsetof(struct vfe_event32,sequence)==76,"v4l2 queue sequence");
_Static_assert(sizeof(struct vfe_event_payload32)==64,"pinned compat inner event");
_Static_assert(offsetof(struct vfe_event_payload32,mono_sec)==8,"inner monotonic timeval");
_Static_assert(offsetof(struct vfe_event_payload32,frame)==16,"inner kernel frame");
struct vfe_frame_event_record {
 uint64_t before_us,done_us,kernel_mono_us;struct vfe_fd_identity identity;
 uint32_t kind,event_type,kernel_frame,source,queue_sequence,pending;
 int32_t fd,native_return,native_errno;
};
typedef void(*vfe_frame_emit_fn)(const struct vfe_frame_event_record*);
static int vfe_observe_frame_event(int fd,unsigned long request,void *argument,unsigned mode,
 vfe_ioctl_fn original,vfe_identity_fn identity,vfe_budget_fn budget,vfe_frame_emit_fn emit){
 if((mode!=1&&mode!=2)||(request!=VFE_EVENT_DEQUEUE_REQUEST&&request!=VFE_REGISTER_UPDATE_REQUEST))return original(fd,request,argument);
 int entry_errno=errno;struct vfe_frame_event_record r={0};r.fd=fd;r.before_us=vfe_observe_now();
 int known=r.before_us&&!identity(fd,&r.identity);uint32_t source=~0u;
 if(known&&request==VFE_REGISTER_UPDATE_REQUEST&&vfe_copy_memory(&source,argument,4))known=0;
 errno=entry_errno;int result=original(fd,request,argument),saved=errno;
 r.native_return=result;r.native_errno=saved;r.done_us=vfe_observe_now();
 struct vfe_fd_identity after;
 if(!known||result!=0||r.done_us<r.before_us||identity(fd,&after)||after.device!=r.identity.device||after.inode!=r.identity.inode)goto done;
 if(request==VFE_REGISTER_UPDATE_REQUEST){
  uint32_t current;
  if(source>4||vfe_copy_memory(&current,argument,4)||current!=source)goto done;
  r.kind=1;r.source=source; /* 4 is the native all-interfaces enum. */
 }else{
  struct vfe_event32 event;struct vfe_event_payload32 payload;
  if(vfe_copy_memory(&event,argument,sizeof(event)))goto done;
  if(event.type!=VFE_KERNEL_REG_UPDATE&&event.type!=VFE_KERNEL_PIX_EPOCH0)goto done;
  memcpy(&payload,event.payload,sizeof(payload));
  if(event.id||event.timestamp_nsec<0||event.timestamp_nsec>=1000000000||payload.wall_sec<0||payload.wall_usec<0||payload.wall_usec>=1000000||payload.mono_sec<0||payload.mono_usec<0||payload.mono_usec>=1000000)goto done;
  r.kernel_mono_us=(uint64_t)payload.mono_sec*1000000u+payload.mono_usec;
  /* An event may have waited in the kernel queue before this ioctl began.
   * Its IRQ timestamp cannot be in the future of syscall completion. */
  if(!r.kernel_mono_us||r.kernel_mono_us>r.done_us)goto done;
  if(event.type==VFE_KERNEL_PIX_EPOCH0&&!payload.frame)goto done;
  r.kind=event.type==VFE_KERNEL_REG_UPDATE?2:3;r.event_type=event.type;
  r.kernel_frame=payload.frame;r.queue_sequence=event.sequence;r.pending=event.pending;
 }
 if(budget())emit(&r);
done:
 errno=saved;return result;
}
#endif
