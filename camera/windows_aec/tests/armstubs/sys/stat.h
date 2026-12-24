#pragma once
typedef long off_t;
struct stat{unsigned st_mode;long st_size;};
#define S_ISREG(m) (((m)&0170000)==0100000)
int fstat(int,struct stat *);int chmod(const char *,unsigned);int fchmod(int,unsigned);
