#ifndef ONS_SHIM_BZLIB_H
#define ONS_SHIM_BZLIB_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BZ_OK 0

typedef struct BZFILE BZFILE;

BZFILE *BZ2_bzReadOpen(int *bzerror, FILE *f, int verbosity, int small,
                       void *unused, int nUnused);
int BZ2_bzRead(int *bzerror, BZFILE *b, void *buf, int len);
void BZ2_bzReadGetUnused(int *bzerror, BZFILE *b, void **unused, int *nUnused);
void BZ2_bzReadClose(int *bzerror, BZFILE *b);
BZFILE *BZ2_bzWriteOpen(int *bzerror, FILE *f, int blockSize100k,
                        int verbosity, int workFactor);
void BZ2_bzWrite(int *bzerror, BZFILE *b, void *buf, int len);
void BZ2_bzWriteClose(int *bzerror, BZFILE *b, int abandon,
                      unsigned int *nbytes_in, unsigned int *nbytes_out);

#ifdef __cplusplus
}
#endif

#endif
