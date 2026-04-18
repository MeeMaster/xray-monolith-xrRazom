// Minimal steamtypes.h for GameNetworkingSockets standalone build.
#pragma once
#include <stdint.h>

typedef unsigned char      uint8;
typedef char               int8;   // char (not signed char) — matches ODE/engine convention
typedef short              int16;
typedef unsigned short     uint16;
typedef int                int32;
typedef unsigned int       uint32;
typedef long long          int64;
typedef unsigned long long uint64;

typedef uint64 uint64_steamid;
typedef int64  lint64;
typedef uint64 ulint64;
typedef unsigned short unichar;

typedef uint32 AppId_t;
const AppId_t k_uAppIdInvalid = 0x0;

typedef uint32 DepotId_t;
const DepotId_t k_uDepotIdInvalid = 0x0;

typedef uint32 AccountID_t;

// Required by steamnetworkingtypes.h before structs are declared.
#if defined(_MSC_VER) || defined(__x86_64__) || defined(__aarch64__)
  #define VALVE_CALLBACK_PACK_LARGE
#else
  #define VALVE_CALLBACK_PACK_SMALL
#endif
