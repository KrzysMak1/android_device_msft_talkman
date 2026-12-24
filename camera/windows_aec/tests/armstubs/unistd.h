#pragma once
#include <stddef.h>
typedef int ssize_t;
ssize_t read(int,void *,size_t);ssize_t write(int,const void *,size_t);ssize_t pread(int,void *,size_t,long);ssize_t pwrite(int,const void *,size_t,long);int close(int);int unlink(const char *);int ftruncate(int,long);
