#ifndef __KVS_ENGINE_H__
#define __KVS_ENGINE_H__

#include <stdio.h>

/**
 * @brief 存储引擎统一接口。
 *
 * dispatcher 只依赖该抽象，不直接访问 array/hash/rbtree/skiplist 的内部结构。
 * dump/load 用于 Snapshot 和全量同步，要求输出格式能被对应 engine 恢复。
 */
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

/**
 * @brief 按名称查找已注册的存储引擎。
 * @param engine_name 引擎名称，如 array、hash、rbtree、skiplist。
 * @return 找到返回 engine 描述符，未找到或参数非法返回 NULL。
 */
const kvs_engine_t *kvs_engine_get(const char *engine_name);

/**
 * @brief 将所有已启用 engine 的数据写入文件。
 * @param fp 已打开的输出文件。
 * @return 全部成功返回 0，任一 engine 失败返回 -1。
 */
int kvs_engine_dump_all(FILE *fp);

/**
 * @brief 从文件恢复所有已启用 engine 的数据。
 * @param fp 已打开的输入文件。
 * @return 全部成功返回 0，任一 engine 失败返回 -1。
 */
int kvs_engine_load_all(FILE *fp);

#endif
