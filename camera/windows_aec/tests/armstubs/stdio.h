#pragma once
#include <stddef.h>
typedef struct FILE FILE;extern FILE *stderr;
int fprintf(FILE *,const char *,...);int snprintf(char *,size_t,const char *,...);
FILE *fopen(const char *,const char *);int fseek(FILE *,long,int);long ftell(FILE *);size_t fread(void *,size_t,size_t,FILE *);int fclose(FILE *);
#define SEEK_END 2
#define SEEK_SET 0
