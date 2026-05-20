#include "engine.h"
#include "kvstore.h"
#include "protocol.h"

#include <stdlib.h>
#include <string.h>

/*
 * Engine 适配层把 array/hash/rbtree/skiplist 包装成统一 kvs_engine_t。
 * dispatcher 和 Snapshot 只依赖这个表，不直接感知具体数据结构的遍历和恢复方式。
 */

static int engine_dump_cb(const char *cmd, const char *key, const char *value, void *ud) {
    FILE *fp = (FILE *)ud;
    size_t vlen = 0;

    if (!fp || !cmd || !key || !value) {
        return -1;
    }

    /*
     * dump 使用 length-style 记录，避免 value 中的空格或换行破坏 Snapshot
     * 边界；每条记录由 "CMD key length\r\nvalue\r\n" 组成。
     */
    vlen = strlen(value);
    if (fprintf(fp, "%s %s %zu\r\n", cmd, key, vlen) < 0) {
        return -1;
    }
    if (vlen > 0 && fwrite(value, 1, vlen, fp) != vlen) {
        return -1;
    }
    if (fwrite("\r\n", 1, 2, fp) != 2) {
        return -1;
    }

    return 0;
}

static int engine_load_command_matches(const char *engine_name, const char *cmd) {
    if (!engine_name || !cmd) return 0;
    if (strcmp(engine_name, "array") == 0) return strcmp(cmd, "ASET") == 0 || strcmp(cmd, "SET") == 0;
    if (strcmp(engine_name, "rbtree") == 0) return strcmp(cmd, "RSET") == 0;
    if (strcmp(engine_name, "hash") == 0) return strcmp(cmd, "HSET") == 0;
    if (strcmp(engine_name, "skiplist") == 0) return strcmp(cmd, "SSET") == 0;
    return 0;
}

static int engine_load_from_snapshot(FILE *fp,
                                     const char *engine_name,
                                     int (*set_fn)(const char *key, const char *value)) {
    char line[4096];

    if (!fp || !engine_name || !set_fn) {
        return -1;
    }

    /*
     * Snapshot 文件保存所有 engine 的记录。每个 engine load 时都从文件头扫描，
     * 只恢复属于自己的命令，避免 snapshot 层了解具体 engine 的前缀规则。
     */
    rewind(fp);
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        if (len == 0) continue;

        char line_copy[4096];
        command_t command;
        int value_length = 0;
        int is_length_command = 0;

        memcpy(line_copy, line, len + 1);
        is_length_command = protocol_parse_length_header(line_copy, &command, &value_length);

        if (is_length_command > 0) {
            size_t vlen = (size_t)value_length;
            char *value = (char *)malloc(vlen + 1);
            if (!value) return -1;
            size_t readn = fread(value, 1, vlen, fp);
            if (readn < vlen) {
                free(value);
                return -1;
            }
            value[vlen] = '\0';

            /*
             * value 后允许 CRLF/LF 作为记录分隔符。读取固定长度 value 后只消费
             * 分隔符，不把下一条记录的首字节吃掉。
             */
            int c = fgetc(fp);
            if (c == '\r') {
                int c2 = fgetc(fp);
                if (c2 != '\n' && c2 != EOF) ungetc(c2, fp);
            } else if (c != '\n' && c != EOF) {
                ungetc(c, fp);
            }

            if (engine_load_command_matches(engine_name, command.name)) {
                if (set_fn(command.key, value) < 0) {
                    free(value);
                    return -1;
                }
            }

            free(value);
        } else {
            char plain_copy[4096];
            command_t command;

            memcpy(plain_copy, line, len + 1);
            if (protocol_parse_command(plain_copy, &command) == 0 &&
                command.valid &&
                command.value &&
                engine_load_command_matches(engine_name, command.name)) {
                if (set_fn(command.key, command.value) < 0) {
                    return -1;
                }
            }
        }
    }

    return 0;
}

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

static int array_engine_dump(FILE *fp) {
    return array_foreach(&global_array, engine_dump_cb, fp);
}

static int array_engine_load(FILE *fp) {
    return engine_load_from_snapshot(fp, "array", array_engine_set);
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

static int rbtree_engine_dump(FILE *fp) {
    return rbtree_foreach(&global_rbtree, engine_dump_cb, fp);
}

static int rbtree_engine_load(FILE *fp) {
    return engine_load_from_snapshot(fp, "rbtree", rbtree_engine_set);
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

static int hash_engine_dump(FILE *fp) {
    return hash_foreach(&global_hash, engine_dump_cb, fp);
}

static int hash_engine_load(FILE *fp) {
    return engine_load_from_snapshot(fp, "hash", hash_engine_set);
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

static int skiplist_engine_dump(FILE *fp) {
    return skiplist_foreach(&global_skiplist, engine_dump_cb, fp);
}

static int skiplist_engine_load(FILE *fp) {
    return engine_load_from_snapshot(fp, "skiplist", skiplist_engine_set);
}
#endif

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
        array_engine_dump,
        array_engine_load,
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
        rbtree_engine_dump,
        rbtree_engine_load,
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
        hash_engine_dump,
        hash_engine_load,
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
        skiplist_engine_dump,
        skiplist_engine_load,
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

int kvs_engine_dump_all(FILE *fp) {
    if (!fp) {
        return -1;
    }

    for (size_t i = 0; i < sizeof(g_engines) / sizeof(g_engines[0]); i++) {
        if (g_engines[i].dump && g_engines[i].dump(fp) != 0) {
            return -1;
        }
    }

    return 0;
}

int kvs_engine_load_all(FILE *fp) {
    if (!fp) {
        return -1;
    }

    for (size_t i = 0; i < sizeof(g_engines) / sizeof(g_engines[0]); i++) {
        if (g_engines[i].load && g_engines[i].load(fp) != 0) {
            return -1;
        }
    }

    return 0;
}
