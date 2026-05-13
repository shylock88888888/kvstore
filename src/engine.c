#include "engine.h"
#include "kvstore.h"

#include <string.h>

#if ENABLE_ARRAY
extern kvs_array_t global_array;

static int array_engine_set(const char *key, const char *value) {
    return kvs_array_set(&global_array, (char *)key, (char *)value);
}

static char *array_engine_get(const char *key) {
    return kvs_array_get(&global_array, (char *)key);
}

static int array_engine_del(const char *key) {
    return kvs_array_del(&global_array, (char *)key);
}

static int array_engine_mod(const char *key, const char *value) {
    return kvs_array_mod(&global_array, (char *)key, (char *)value);
}

static int array_engine_exists(const char *key) {
    return kvs_array_exist(&global_array, (char *)key);
}
#endif

#if ENABLE_RBTREE
extern kvs_rbtree_t global_rbtree;

static int rbtree_engine_set(const char *key, const char *value) {
    return kvs_rbtree_set(&global_rbtree, (char *)key, (char *)value);
}

static char *rbtree_engine_get(const char *key) {
    return kvs_rbtree_get(&global_rbtree, (char *)key);
}

static int rbtree_engine_del(const char *key) {
    return kvs_rbtree_del(&global_rbtree, (char *)key);
}

static int rbtree_engine_mod(const char *key, const char *value) {
    return kvs_rbtree_mod(&global_rbtree, (char *)key, (char *)value);
}

static int rbtree_engine_exists(const char *key) {
    return kvs_rbtree_exist(&global_rbtree, (char *)key);
}
#endif

#if ENABLE_HASH
extern kvs_hash_t global_hash;

static int hash_engine_set(const char *key, const char *value) {
    return kvs_hash_set(&global_hash, (char *)key, (char *)value);
}

static char *hash_engine_get(const char *key) {
    return kvs_hash_get(&global_hash, (char *)key);
}

static int hash_engine_del(const char *key) {
    return kvs_hash_del(&global_hash, (char *)key);
}

static int hash_engine_mod(const char *key, const char *value) {
    return kvs_hash_mod(&global_hash, (char *)key, (char *)value);
}

static int hash_engine_exists(const char *key) {
    return kvs_hash_exist(&global_hash, (char *)key);
}
#endif

#if ENABLE_SKIPTABLE
extern kvs_skiplist_t global_skiplist;

static int skiplist_engine_set(const char *key, const char *value) {
    return kvs_skiplist_set(&global_skiplist, (char *)key, (char *)value);
}

static char *skiplist_engine_get(const char *key) {
    return kvs_skiplist_get(&global_skiplist, (char *)key);
}

static int skiplist_engine_del(const char *key) {
    return kvs_skiplist_del(&global_skiplist, (char *)key);
}

static int skiplist_engine_mod(const char *key, const char *value) {
    return kvs_skiplist_mod(&global_skiplist, (char *)key, (char *)value);
}

static int skiplist_engine_exists(const char *key) {
    return kvs_skiplist_exist(&global_skiplist, (char *)key);
}
#endif

/* Initialization and persistence hooks stay NULL in this phase; existing init, destroy, WAL, and Snapshot flows remain unchanged. */
static const kvs_engine_t g_engines[] = {
#if ENABLE_ARRAY
    {
        "array",
        NULL,
        NULL,
        array_engine_set,
        array_engine_get,
        array_engine_del,
        array_engine_mod,
        array_engine_exists,
        NULL,
        NULL,
    },
#endif
#if ENABLE_RBTREE
    {
        "rbtree",
        NULL,
        NULL,
        rbtree_engine_set,
        rbtree_engine_get,
        rbtree_engine_del,
        rbtree_engine_mod,
        rbtree_engine_exists,
        NULL,
        NULL,
    },
#endif
#if ENABLE_HASH
    {
        "hash",
        NULL,
        NULL,
        hash_engine_set,
        hash_engine_get,
        hash_engine_del,
        hash_engine_mod,
        hash_engine_exists,
        NULL,
        NULL,
    },
#endif
#if ENABLE_SKIPTABLE
    {
        "skiplist",
        NULL,
        NULL,
        skiplist_engine_set,
        skiplist_engine_get,
        skiplist_engine_del,
        skiplist_engine_mod,
        skiplist_engine_exists,
        NULL,
        NULL,
    },
#endif
};

const kvs_engine_t *kvs_engine_get(const char *engine_name) {
    if (!engine_name) {
        return NULL;
    }

    for (size_t i = 0; i < sizeof(g_engines) / sizeof(g_engines[0]); i++) {
        if (strcmp(g_engines[i].name, engine_name) == 0) {
            return &g_engines[i];
        }
    }

    return NULL;
}
