#ifndef TEST_XTL_H
#define TEST_XTL_H

#include <stdio.h>

typedef int BOOL;
typedef struct { long long QuadPart; } LARGE_INTEGER;
typedef struct { unsigned char cfgSizeOfStruct; unsigned char cfgFlags; } XNetStartupParams;
typedef struct { int unused; } WSADATA;

#define TRUE 1
#define XNET_STARTUP_BYPASS_SECURITY 1
#define MAKEWORD(a, b) ((a) | ((b) << 8))
#define _snprintf snprintf

int XNetStartup(const XNetStartupParams *params);
int WSAStartup(int version, WSADATA *data);
int QueryPerformanceCounter(LARGE_INTEGER *counter);
int QueryPerformanceFrequency(LARGE_INTEGER *frequency);
void XeCryptRandom(void *buffer, unsigned int length);

#endif
