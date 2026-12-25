#ifndef TALKMAN_ARC_FD_H
#define TALKMAN_ARC_FD_H
#include <stddef.h>
#include <sys/stat.h>

/* The protocol supplies independent input and output buffers. SCM_RIGHTS
 * duplicates descriptors, so compare the actual live file identity rather
 * than just the descriptor number. Preserve existing status conventions:
 * 11 input metadata unavailable, 13 output alias, 19 output unavailable.
 * Do not change input-input policy or infer any renderer/format validity.
 * observed, when supplied, has room for the four protocol descriptors. */
static inline int talkman_arc_output_fd_status(const int *fds,unsigned nfd,
                                               unsigned output,struct stat *observed)
{
 struct stat local[4],*st=observed?observed:local;
 if(!fds||nfd<2||nfd>4||output>=nfd||fstat(fds[output],&st[output]))return 19;
 for(unsigned i=0;i<nfd;i++){
  if(i==output)continue;
  if(fds[i]==fds[output])return 13;
  if(fstat(fds[i],&st[i]))return 11;
  if(st[i].st_dev==st[output].st_dev&&st[i].st_ino==st[output].st_ino)return 13;
 }
 return 0;
}
#endif
