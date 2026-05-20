


#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include "kvstore.h"


kvs_skiplist_t global_skiplist;

/*
 * skiplist engine 通过有序多级链表保存 KV。随机层高只影响性能分布，
 * 不影响协议层和 dispatcher 的命令语义。
 */


static int randomLevel() {
    int level = 0;
    while ((rand() < RAND_MAX / 2) && level < KVS_SKIPLIST_MAX_LEVEL)
        level++;
    return level;
}


static kvs_skiplist_node_t *createNode(int level, char *key, char *value) {
    kvs_skiplist_node_t *node = (kvs_skiplist_node_t *)kvs_malloc(sizeof(kvs_skiplist_node_t));
    if (!node) return NULL;
    memset(node, 0, sizeof(*node));

    node->forward = (kvs_skiplist_node_t **)kvs_malloc((level + 1) * sizeof(kvs_skiplist_node_t *));
    if (!node->forward) {
        kvs_free(node);
        return NULL;
    }

    node->key = kvs_malloc(strlen(key) + 1);
    if (!node->key) {
        kvs_free(node->forward);
        kvs_free(node);
        return NULL;
    }
    memset(node->key, 0, strlen(key) + 1);
    strcpy(node->key, key);

    node->value = kvs_malloc(strlen(value) + 1);
    if (!node->value) {
        kvs_free(node->key);
        kvs_free(node->forward);
        kvs_free(node);
        return NULL;
    }
    memset(node->value, 0, strlen(value) + 1);
    strcpy(node->value, value);

    for (int i = 0; i <= level; i++) {
        node->forward[i] = NULL;
    }

    return node;
}


int kvs_skiplist_create(kvs_skiplist_t *sl) {
    if (!sl) return -1;

    sl->level = 0;

    sl->header = createNode(KVS_SKIPLIST_MAX_LEVEL, "", "");
    if (!sl->header) return -2;

    for (int i = 0; i <= KVS_SKIPLIST_MAX_LEVEL; ++i)
        sl->header->forward[i] = NULL;

    return 0;
}

void kvs_skiplist_destroy(kvs_skiplist_t *sl) {
    if (!sl) return;

    kvs_skiplist_node_t *node = sl->header->forward[0];

    while (node) {
        kvs_skiplist_node_t *next = node->forward[0];
        kvs_free(node->key);
        kvs_free(node->value);
        kvs_free(node->forward);
        kvs_free(node);
        node = next;
    }

    kvs_free(sl->header->forward);
    kvs_free(sl->header);

    sl->header = NULL;
    sl->level = 0;
}


int kvs_skiplist_set(kvs_skiplist_t *sl, char *key, char *value) {
    if (!sl || !key || !value) return -1;

    kvs_skiplist_node_t *update[KVS_SKIPLIST_MAX_LEVEL + 1];
    kvs_skiplist_node_t *current = sl->header;

    for (int i = sl->level; i >= 0; i--) {
        while (current->forward[i] &&
               strcmp(current->forward[i]->key, key) < 0)
            current = current->forward[i];
        update[i] = current;
    }

    current = current->forward[0];

    // SET 不覆盖已有 key，保持与其他 engine 一致。
    if (current && strcmp(current->key, key) == 0) {
        return 1;
    }

    int lvl = randomLevel();

    if (lvl > sl->level) {
        for (int i = sl->level + 1; i <= lvl; i++)
            update[i] = sl->header;
        sl->level = lvl;
    }

    kvs_skiplist_node_t *newNode = createNode(lvl, key, value);
    if (!newNode) return -2;

    for (int i = 0; i <= lvl; i++) {
        newNode->forward[i] = update[i]->forward[i];
        update[i]->forward[i] = newNode;
    }

    return 0;
}




char *kvs_skiplist_get(kvs_skiplist_t *sl, char *key) {
    kvs_skiplist_node_t *current = sl->header;

    for (int i = sl->level; i >= 0; i--) {
        while (current->forward[i] &&
               strcmp(current->forward[i]->key, key) < 0)
            current = current->forward[i];
    }

    current = current->forward[0];

    if (current && strcmp(current->key, key) == 0)
        return current->value;

    return NULL;
}


int kvs_skiplist_del(kvs_skiplist_t *sl, char *key) {
    kvs_skiplist_node_t *update[KVS_SKIPLIST_MAX_LEVEL + 1];
    kvs_skiplist_node_t *current = sl->header;

    for (int i = sl->level; i >= 0; i--) {
        while (current->forward[i] &&
               strcmp(current->forward[i]->key, key) < 0)
            current = current->forward[i];

        update[i] = current;
    }

    current = current->forward[0];

    if (!current || strcmp(current->key, key) != 0)
        return 1; // 不存在

    for (int i = 0; i <= sl->level; i++) {
        if (update[i]->forward[i] != current)
            break;

        update[i]->forward[i] = current->forward[i];
    }

    kvs_free(current->key);
    kvs_free(current->value);
    kvs_free(current->forward);
    kvs_free(current);

    while (sl->level > 0 && sl->header->forward[sl->level] == NULL)
        sl->level--;

    return 0;
}



int kvs_skiplist_mod(kvs_skiplist_t *sl, char *key, char *value) {
    if (!sl || !key || !value) return -1;

    kvs_skiplist_node_t *current = sl->header;

    for (int i = sl->level; i >= 0; i--) {
        while (current->forward[i] &&
               strcmp(current->forward[i]->key, key) < 0)
            current = current->forward[i];
    }

    current = current->forward[0];

    if (!current || strcmp(current->key, key) != 0)
        return 1; // 不存在

    char *new_value = kvs_malloc(strlen(value) + 1);
    if (!new_value) return -2;
    strcpy(new_value, value);
    kvs_free(current->value);
    current->value = new_value;

    return 0;
}



int kvs_skiplist_exist(kvs_skiplist_t *sl, char *key) {
    char *v = kvs_skiplist_get(sl, key);
    return v ? 0 : 1;
}


int skiplist_foreach(
    kvs_skiplist_t *sl,
    int (*cb)(const char *cmd, const char *key, const char *value, void *ud),
    void *ud
) {
    if (!sl || !cb) return -1;

    /*
     * dump 时使用 SSET，恢复时 dispatcher 能明确路由回 skiplist engine。
     */
    kvs_skiplist_node_t *node = sl->header->forward[0];

    while (node) {
        if (cb("SSET", node->key, node->value, ud) != 0) {
            return -1;
        }
        node = node->forward[0];
    }

    return 0;
}












