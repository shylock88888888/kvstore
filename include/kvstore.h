


#ifndef __KV_STORE_H__
#define __KV_STORE_H__


#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include <stddef.h>
#include <signal.h>
#include <ctype.h>
#include "dispatcher.h"
#ifndef NETWORK_REACTOR
#define NETWORK_REACTOR 	0
#endif

#ifndef NETWORK_PROACTOR
#define NETWORK_PROACTOR	1
#endif

#ifndef NETWORK_NTYCO
#define NETWORK_NTYCO		2
#endif

#ifndef NETWORK_SELECT
#define NETWORK_SELECT		NETWORK_REACTOR
#endif

#ifndef KVS_MAX_LINE_LENGTH
#define KVS_MAX_LINE_LENGTH 65536
#endif


/**
 * @brief 当前节点在复制拓扑中的角色。
 */
typedef enum {
    ROLE_MASTER = 0,
    ROLE_SLAVE
} node_role_t;

extern node_role_t server_role;

#define KVS_MAX_TOKENS		128

#define ENABLE_ARRAY		1
#define ENABLE_RBTREE		1
#define ENABLE_HASH			1
#define ENABLE_SKIPTABLE    1

/**
 * @brief 遍历 engine 数据时使用的回调。
 *
 * cmd 由具体 engine 提供，用于保留数据恢复时应路由回哪个 engine。
 */
typedef int (*kvs_foreach_cb)(const char *cmd, const char *key, const char *value, void *ud);

/**
 * @brief 遍历所有已启用 engine 中的数据。
 * @param cb 每条 KV 数据的回调。
 * @param ud 透传给回调的用户数据。
 * @return 全部成功返回 0，任一回调失败返回 -1。
 */
int kvs_foreach(kvs_foreach_cb cb, void *ud);

/**
 * @brief 清空并重新初始化所有内存 engine 状态。
 * @return 成功返回 0，失败返回 -1。
 */
int kvs_reset_all_state(void);

/**
 * @brief 处理来自客户端的协议字节流。
 * @param msg 请求缓冲区。
 * @param length 请求长度。
 * @param response 输出响应。
 * @return 响应长度，失败返回 -1。
 */
int kvs_protocol(char *msg, int length, char *response);

/**
 * @brief 处理来自 WAL 回放的命令。
 * @param msg WAL 记录内容。
 * @param length 记录长度。
 * @param response 输出响应。
 * @return 响应长度，失败返回 -1。
 */
int kvs_protocol_wal(char *msg, int length, char *response);

/**
 * @brief 处理来自 Snapshot 加载的命令。
 * @param msg Snapshot 记录内容。
 * @param length 记录长度。
 * @param response 输出响应。
 * @return 响应长度，失败返回 -1。
 */
int kvs_protocol_snapshot(char *msg, int length, char *response);

/**
 * @brief 处理来自复制流的命令。
 * @param msg 复制记录内容。
 * @param length 记录长度。
 * @param response 输出响应。
 * @return 响应长度，失败返回 -1。
 */
int kvs_protocol_replication(char *msg, int length, char *response);

/**
 * @brief 处理 length-style value 命令。
 * @param cmd 命令名。
 * @param key key 字符串。
 * @param value value 字节内容。
 * @param vlen value 字节长度。
 * @param response 输出响应。
 * @return 响应长度，失败返回 -1。
 */
int kvs_protocol_len(const char *cmd, const char *key, const char *value, int vlen, char *response);

/**
 * @brief 按指定来源处理 length-style value 命令。
 * @param cmd 命令名。
 * @param key key 字符串。
 * @param value value 字节内容。
 * @param vlen value 字节长度。
 * @param response 输出响应。
 * @param source 请求来源。
 * @return 响应长度，失败返回 -1。
 */
int kvs_protocol_len_from(const char *cmd, const char *key, const char *value, int vlen, char *response, request_source_t source);

/**
 * @brief 网络后端调用的统一消息处理函数类型。
 */
typedef int (*msg_handler)(char *msg, int length, char *response);

/**
 * @brief 启动 Reactor master。
 * @param port 监听端口。
 * @param handler 协议处理函数。
 * @return 成功进入事件循环通常不返回，失败返回负值。
 */
extern int reactor_start_master(unsigned short port, msg_handler handler);

/**
 * @brief 启动 Reactor slave。
 * @param masterfd 已连接 master 的 fd。
 * @param handler 协议处理函数。
 * @return 成功进入事件循环通常不返回，失败返回负值。
 */
extern int reactor_start_slave(int masterfd, msg_handler handler);

/**
 * @brief slave 连接 master 并完成握手前置发送。
 * @param master_ip master IP。
 * @param master_port master 端口。
 * @return 成功返回 master fd，失败返回负值。
 */
extern int start_slave(const char *master_ip, unsigned short master_port);

/**
 * @brief Reactor 事件循环。
 * @return 正常不会返回，异常返回负值或 0。
 */
int reactor_loop(void);

/**
 * @brief 启动 Proactor master。
 * @param port 监听端口。
 * @param handler 协议处理函数。
 * @return 成功进入事件循环通常不返回，失败返回负值。
 */
extern int proactor_start_master(unsigned short port, msg_handler handler);

/**
 * @brief 启动 Proactor slave。
 * @param master_ip master IP。
 * @param master_port master 端口。
 * @param handler 协议处理函数。
 * @return 成功进入事件循环通常不返回，失败返回负值。
 */
extern int proactor_start_slave(const char *master_ip, unsigned short master_port, msg_handler handler);

/**
 * @brief 启动 NtyCo master。
 * @param port 监听端口。
 * @param handler 协议处理函数。
 * @return 成功进入协程调度通常不返回，失败返回负值。
 */
extern int ntyco_start_master(unsigned short port, msg_handler handler);

/**
 * @brief 启动 NtyCo slave。
 * @param master_ip master IP。
 * @param master_port master 端口。
 * @param handler 协议处理函数。
 * @return 成功进入协程调度通常不返回，失败返回负值。
 */
extern int ntyco_start_slave(const char *master_ip, unsigned short master_port, msg_handler handler);



#if ENABLE_ARRAY

typedef struct kvs_array_item_s {
	char *key;
	char *value;
} kvs_array_item_t;

#define KVS_ARRAY_SIZE		1024

typedef struct kvs_array_s {
	kvs_array_item_t *table;
	int idx;
	int total;
} kvs_array_t;

/**
 * @brief 初始化 array engine 实例。
 * @param inst array 实例。
 * @return 成功返回 0，失败返回负值。
 */
int kvs_array_create(kvs_array_t *inst);

/**
 * @brief 销毁 array engine 实例并释放内部 key/value。
 * @param inst array 实例。
 */
void kvs_array_destory(kvs_array_t *inst);

/**
 * @brief 向 array engine 写入新 key。
 * @param inst array 实例。
 * @param key key 字符串。
 * @param value value 字符串。
 * @return 成功返回 0，已存在返回正值，失败返回负值。
 */
int kvs_array_set(kvs_array_t *inst, char *key, char *value);

/**
 * @brief 从 array engine 查询 key。
 * @param inst array 实例。
 * @param key key 字符串。
 * @return 找到返回 value 指针，不存在返回 NULL。
 */
char* kvs_array_get(kvs_array_t *inst, char *key);

/**
 * @brief 从 array engine 删除 key。
 * @param inst array 实例。
 * @param key key 字符串。
 * @return 成功返回 0，不存在返回正值，失败返回负值。
 */
int kvs_array_del(kvs_array_t *inst, char *key);

/**
 * @brief 修改 array engine 中已存在 key 的 value。
 * @param inst array 实例。
 * @param key key 字符串。
 * @param value 新 value。
 * @return 成功返回 0，不存在返回正值，失败返回负值。
 */
int kvs_array_mod(kvs_array_t *inst, char *key, char *value);

/**
 * @brief 判断 key 是否存在于 array engine。
 * @param inst array 实例。
 * @param key key 字符串。
 * @return 存在返回 0，不存在返回正值，失败返回负值。
 */
int kvs_array_exist(kvs_array_t *inst, char *key);

/**
 * @brief 遍历 array engine 中的所有 KV。
 * @param inst array 实例。
 * @param cb 遍历回调。
 * @param ud 用户数据。
 * @return 成功返回 0，失败返回 -1。
 */
int array_foreach(kvs_array_t *inst,kvs_foreach_cb cb, void *ud);

#endif


#if ENABLE_RBTREE

#define RED				1
#define BLACK 			2

#define ENABLE_KEY_CHAR		1


#define USE_RBTREE_NODE_POOL 0

#if ENABLE_KEY_CHAR

typedef char* KEY_TYPE;
#else
typedef int KEY_TYPE; // key 类型
#endif

typedef struct _rbtree_node {
	unsigned char color;
	struct _rbtree_node *right;
	struct _rbtree_node *left;
	struct _rbtree_node *parent;
	KEY_TYPE key;
	void *value;
} rbtree_node;

typedef struct _rbtree {
	rbtree_node *root;
	rbtree_node *nil;
} rbtree;


typedef struct _rbtree kvs_rbtree_t;

/**
 * @brief 初始化 rbtree engine 实例。
 * @param inst rbtree 实例。
 * @return 成功返回 0，失败返回非 0。
 */
int kvs_rbtree_create(kvs_rbtree_t *inst);

/**
 * @brief 销毁 rbtree engine 实例并释放节点。
 * @param inst rbtree 实例。
 */
void kvs_rbtree_destory(kvs_rbtree_t *inst);

/**
 * @brief 向 rbtree engine 写入新 key。
 * @param inst rbtree 实例。
 * @param key key 字符串。
 * @param value value 字符串。
 * @return 成功返回 0，已存在返回正值，失败返回负值。
 */
int kvs_rbtree_set(kvs_rbtree_t *inst, char *key, char *value);

/**
 * @brief 从 rbtree engine 查询 key。
 * @param inst rbtree 实例。
 * @param key key 字符串。
 * @return 找到返回 value 指针，不存在返回 NULL。
 */
char* kvs_rbtree_get(kvs_rbtree_t *inst, char *key);

/**
 * @brief 从 rbtree engine 删除 key。
 * @param inst rbtree 实例。
 * @param key key 字符串。
 * @return 成功返回 0，不存在返回正值，失败返回负值。
 */
int kvs_rbtree_del(kvs_rbtree_t *inst, char *key);

/**
 * @brief 修改 rbtree engine 中已存在 key 的 value。
 * @param inst rbtree 实例。
 * @param key key 字符串。
 * @param value 新 value。
 * @return 成功返回 0，不存在返回正值，失败返回负值。
 */
int kvs_rbtree_mod(kvs_rbtree_t *inst, char *key, char *value);

/**
 * @brief 判断 key 是否存在于 rbtree engine。
 * @param inst rbtree 实例。
 * @param key key 字符串。
 * @return 存在返回 0，不存在返回正值，失败返回负值。
 */
int kvs_rbtree_exist(kvs_rbtree_t *inst, char *key);

/**
 * @brief 中序遍历 rbtree engine 中的所有 KV。
 * @param inst rbtree 实例。
 * @param cb 遍历回调。
 * @param ud 用户数据。
 * @return 成功返回 0，失败返回 -1。
 */
int rbtree_foreach(kvs_rbtree_t *inst,
					  int (*cb)(const char *cmd, const char *key, const char *value, void *ud),
					  void *ud);
/**
 * @brief 初始化 rbtree 节点内存池。
 * @param prealloc 每次扩容的预分配节点数。
 * @return 成功返回 0，失败返回 -1。
 */
int kvs_rbtree_pool_init(size_t prealloc);

/**
 * @brief 销毁 rbtree 节点内存池。
 */
void kvs_rbtree_pool_destroy(void);

/**
 * @brief 开关 rbtree 节点内存池。
 * @param on 非 0 启用，0 禁用。
 */
void kvs_rbtree_pool_enable(int on);

/**
 * @brief 查询 rbtree 节点内存池是否启用。
 * @return 启用返回非 0，否则返回 0。
 */
int kvs_rbtree_pool_enabled(void);
#endif


#if ENABLE_HASH

#define MAX_KEY_LEN	128
#define MAX_VALUE_LEN	512
#define MAX_TABLE_SIZE	1024

#define ENABLE_KEY_POINTER	1


typedef struct hashnode_s {
#if ENABLE_KEY_POINTER
	char *key;
	char *value;
#else
	char key[MAX_KEY_LEN];
	char value[MAX_VALUE_LEN];
#endif
	struct hashnode_s *next;
	
} hashnode_t;


typedef struct hashtable_s {

	hashnode_t **nodes;

	int max_slots;
	int count;

} hashtable_t;

typedef struct hashtable_s kvs_hash_t;


/**
 * @brief 初始化 hash engine 实例。
 * @param hash hash 实例。
 * @return 成功返回 0，失败返回负值。
 */
int kvs_hash_create(kvs_hash_t *hash);

/**
 * @brief 销毁 hash engine 实例并释放链表节点。
 * @param hash hash 实例。
 */
void kvs_hash_destory(kvs_hash_t *hash);

/**
 * @brief 向 hash engine 写入新 key。
 * @param hash hash 实例。
 * @param key key 字符串。
 * @param value value 字符串。
 * @return 成功返回 0，已存在返回正值，失败返回负值。
 */
int kvs_hash_set(hashtable_t *hash, char *key, char *value);

/**
 * @brief 从 hash engine 查询 key。
 * @param hash hash 实例。
 * @param key key 字符串。
 * @return 找到返回 value 指针，不存在返回 NULL。
 */
char * kvs_hash_get(kvs_hash_t *hash, char *key);

/**
 * @brief 修改 hash engine 中已存在 key 的 value。
 * @param hash hash 实例。
 * @param key key 字符串。
 * @param value 新 value。
 * @return 成功返回 0，不存在返回正值，失败返回负值。
 */
int kvs_hash_mod(kvs_hash_t *hash, char *key, char *value);

/**
 * @brief 从 hash engine 删除 key。
 * @param hash hash 实例。
 * @param key key 字符串。
 * @return 成功返回 0，不存在返回正值，失败返回负值。
 */
int kvs_hash_del(kvs_hash_t *hash, char *key);

/**
 * @brief 判断 key 是否存在于 hash engine。
 * @param hash hash 实例。
 * @param key key 字符串。
 * @return 存在返回 0，不存在返回正值，失败返回负值。
 */
int kvs_hash_exist(kvs_hash_t *hash, char *key);

/**
 * @brief 遍历 hash engine 中的所有 KV。
 * @param hash hash 实例。
 * @param cb 遍历回调。
 * @param ud 用户数据。
 * @return 成功返回 0，失败返回 -1。
 */
int hash_foreach(kvs_hash_t *hash,
                     int (*cb)(const char *cmd, const char *key, const char *value, void *ud),
                     void *ud);

#endif


#if ENABLE_SKIPTABLE

#define KVS_SKIPLIST_MAX_LEVEL 6

typedef struct kvs_skiplist_node {
    char *key;
    char *value;
    struct kvs_skiplist_node **forward;
} kvs_skiplist_node_t;

typedef struct kvs_skiplist {
    int level;
    kvs_skiplist_node_t *header;
} kvs_skiplist_t;

extern kvs_skiplist_t global_skiplist;


/**
 * @brief 初始化 skiplist engine 实例。
 * @param sl skiplist 实例。
 * @return 成功返回 0，失败返回负值。
 */
int kvs_skiplist_create(kvs_skiplist_t *sl);

/**
 * @brief 销毁 skiplist engine 实例并释放所有节点。
 * @param sl skiplist 实例。
 */
void kvs_skiplist_destroy(kvs_skiplist_t *sl);

/**
 * @brief 向 skiplist engine 写入新 key。
 * @param sl skiplist 实例。
 * @param key key 字符串。
 * @param value value 字符串。
 * @return 成功返回 0，已存在返回正值，失败返回负值。
 */
int kvs_skiplist_set(kvs_skiplist_t *sl, char *key, char *value);

/**
 * @brief 从 skiplist engine 查询 key。
 * @param sl skiplist 实例。
 * @param key key 字符串。
 * @return 找到返回 value 指针，不存在返回 NULL。
 */
char *kvs_skiplist_get(kvs_skiplist_t *sl, char *key);

/**
 * @brief 从 skiplist engine 删除 key。
 * @param sl skiplist 实例。
 * @param key key 字符串。
 * @return 成功返回 0，不存在返回正值，失败返回负值。
 */
int kvs_skiplist_del(kvs_skiplist_t *sl, char *key);

/**
 * @brief 修改 skiplist engine 中已存在 key 的 value。
 * @param sl skiplist 实例。
 * @param key key 字符串。
 * @param value 新 value。
 * @return 成功返回 0，不存在返回正值，失败返回负值。
 */
int kvs_skiplist_mod(kvs_skiplist_t *sl, char *key, char *value);

/**
 * @brief 判断 key 是否存在于 skiplist engine。
 * @param sl skiplist 实例。
 * @param key key 字符串。
 * @return 存在返回 0，不存在返回正值，失败返回负值。
 */
int kvs_skiplist_exist(kvs_skiplist_t *sl, char *key);

/**
 * @brief 遍历 skiplist engine 中的所有 KV。
 * @param sl skiplist 实例。
 * @param cb 遍历回调。
 * @param ud 用户数据。
 * @return 成功返回 0，失败返回 -1。
 */
int skiplist_foreach(
    kvs_skiplist_t *sl,
    int (*cb)(const char *cmd, const char *key, const char *value, void *ud),
    void *ud
);

#endif











#endif






/**
 * @brief 初始化 WAL 文件路径并确保文件存在。
 * @param path WAL 文件路径。
 * @return 成功返回 0，失败返回负值。
 */
int wal_init(const char *path);

/**
 * @brief 追加一条已经成功执行的写命令到 WAL。
 * @param cmdline 单行命令文本。
 * @return 成功返回 0，失败返回负值。
 */
int wal_append(const char *cmdline);

/**
 * @brief 顺序回放 WAL 中的命令。
 * @param replay_cb 每条 WAL 记录的回放回调。
 * @return 全部成功返回 0，有坏记录返回正值，读取失败返回负值。
 */
int wal_replay(int (*replay_cb)(const char *line));

/**
 * @brief 关闭 WAL 资源。
 */
void wal_close(void);

/**
 * @brief 清空当前 WAL 文件。
 * @return 成功返回 0，失败返回负值。
 */
int wal_reset();






/**
 * @brief 保存当前所有 engine 的 Snapshot。
 * @param path Snapshot 文件路径。
 * @return 成功返回 0，失败返回 -1。
 */
int snapshot_save(const char *path);

/**
 * @brief 从 Snapshot 文件恢复所有 engine 数据。
 * @param path Snapshot 文件路径。
 * @return 成功返回 0；文件不存在按空快照处理返回 0，读取失败返回负值。
 */
int snapshot_load(const char *path);



#define MALLOC_FREE 1
#define SELF_MEMLOOP 1
#if MALLOC_FREE
/**
 * @brief 带统计信息的内存分配封装。
 * @param size 申请字节数。
 * @return 成功返回可用内存指针，失败返回 NULL。
 */
void *kvs_malloc(size_t size);

/**
 * @brief 释放 kvs_malloc 分配的内存。
 * @param ptr 待释放指针，可为 NULL。
 */
void kvs_free(void *ptr);
#endif
#if SELF_MEMLOOP


typedef struct kvs_memloop kvs_memloop_t;

/**
 * @brief 创建固定块大小的内存池。
 * @param block_size 每个块的可用字节数。
 * @param batch_count 每次扩容的块数量。
 * @return 成功返回内存池指针，失败返回 NULL。
 */
/* 创建固定大小的内存池 */
kvs_memloop_t *kvs_memloop_create(size_t block_size, int batch_count);

/**
 * @brief 销毁内存池并释放所有 chunk。
 * @param pool 内存池指针。
 */
/* 销毁内存池 */
void kvs_memloop_destroy(kvs_memloop_t *pool);

/**
 * @brief 从内存池分配一个块。
 * @param pool 内存池指针。
 * @return 成功返回块指针，失败返回 NULL。
 */
/* 从内存池分配一个块 */
void *kvs_memloop_alloc(kvs_memloop_t *pool);

/**
 * @brief 将块归还给内存池。
 * @param pool 内存池指针。
 * @param ptr 由 kvs_memloop_alloc 返回的块。
 */
/* 归还块到内存池 */
void kvs_memloop_free(kvs_memloop_t *pool, void *ptr);

/**
 * @brief 打印指定内存池的统计信息。
 * @param name 统计输出名称。
 * @param pool 内存池指针。
 */
void kvs_memloop_dump(const char *name, kvs_memloop_t *pool);

/**
 * @brief 重置全局分配统计。
 */
void kvs_alloc_stat_reset(void);

/**
 * @brief 打印全局分配统计。
 */
void kvs_alloc_stat_dump(void);


#endif
