#ifndef Y_MODULE_H
#define Y_MODULE_H

#ifdef __cplusplus
extern "C" {
#endif

#define Y_MODULE_ABI_VERSION 1u

typedef unsigned int (*YModuleAbiVersionFn)(void);
typedef const char *(*YModuleNameFn)(void);
typedef int (*YModuleRunFn)(void);

#ifdef __cplusplus
}
#endif

#endif
