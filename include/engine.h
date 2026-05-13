#ifndef __KVS_ENGINE_H__
#define __KVS_ENGINE_H__

#include <stdio.h>

typedef struct kvs_engine {
    const char *name;

    int (*init)(void);
    int (*destroy)(void);

    int (*set)(const char *key, const char *value);
    char *(*get)(const char *key);
    int (*del)(const char *key);
    int (*mod)(const char *key, const char *value);
    int (*exists)(const char *key);

    int (*dump)(FILE *fp);
    int (*load)(FILE *fp);
} kvs_engine_t;

const kvs_engine_t *kvs_engine_get(const char *engine_name);

#endif
