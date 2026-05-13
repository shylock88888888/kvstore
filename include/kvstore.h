


#ifndef __KV_STORE_H__
#define __KV_STORE_H__


#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include <stddef.h>
#include <signal.h>
#include <ctype.h>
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


// kvstore.h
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

typedef int (*kvs_foreach_cb)(const char *cmd, const char *key, const char *value, void *ud);

int kvs_foreach(kvs_foreach_cb cb, void *ud);
int kvs_reset_all_state(void);
int kvs_protocol(char *msg, int length, char *response);
int kvs_protocol_wal(char *msg, int length, char *response);
int kvs_protocol_len(const char *cmd, const char *key, const char *value, int vlen, char *response);
typedef int (*msg_handler)(char *msg, int length, char *response);

//reactor
//extern int reactor_start(unsigned short port, msg_handler handler);
extern int reactor_start_master(unsigned short port, msg_handler handler);
extern int reactor_start_slave(int masterfd, msg_handler handler);
extern int start_slave(const char *master_ip, unsigned short master_port);
int reactor_loop(void);
//reactor-end
extern int proactor_start_master(unsigned short port, msg_handler handler);
extern int proactor_start_slave(const char *master_ip, unsigned short master_port, msg_handler handler);
extern int ntyco_start_master(unsigned short port, msg_handler handler);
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

int kvs_array_create(kvs_array_t *inst);
void kvs_array_destory(kvs_array_t *inst);

int kvs_array_set(kvs_array_t *inst, char *key, char *value);
char* kvs_array_get(kvs_array_t *inst, char *key);
int kvs_array_del(kvs_array_t *inst, char *key);
int kvs_array_mod(kvs_array_t *inst, char *key, char *value);
int kvs_array_exist(kvs_array_t *inst, char *key);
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
typedef int KEY_TYPE; // key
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

int kvs_rbtree_create(kvs_rbtree_t *inst);
void kvs_rbtree_destory(kvs_rbtree_t *inst);
int kvs_rbtree_set(kvs_rbtree_t *inst, char *key, char *value);
char* kvs_rbtree_get(kvs_rbtree_t *inst, char *key);
int kvs_rbtree_del(kvs_rbtree_t *inst, char *key);
int kvs_rbtree_mod(kvs_rbtree_t *inst, char *key, char *value);
int kvs_rbtree_exist(kvs_rbtree_t *inst, char *key);
int rbtree_foreach(kvs_rbtree_t *inst,
					  int (*cb)(const char *cmd, const char *key, const char *value, void *ud),
					  void *ud);
//memloop
int kvs_rbtree_pool_init(size_t prealloc);
void kvs_rbtree_pool_destroy(void);
void kvs_rbtree_pool_enable(int on);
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

	hashnode_t **nodes; //* change **, 

	int max_slots;
	int count;

} hashtable_t;

typedef struct hashtable_s kvs_hash_t;


int kvs_hash_create(kvs_hash_t *hash);
void kvs_hash_destory(kvs_hash_t *hash);
int kvs_hash_set(hashtable_t *hash, char *key, char *value);
char * kvs_hash_get(kvs_hash_t *hash, char *key);
int kvs_hash_mod(kvs_hash_t *hash, char *key, char *value);
int kvs_hash_del(kvs_hash_t *hash, char *key);
int kvs_hash_exist(kvs_hash_t *hash, char *key);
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


int kvs_skiplist_create(kvs_skiplist_t *sl);
void kvs_skiplist_destroy(kvs_skiplist_t *sl);

int kvs_skiplist_set(kvs_skiplist_t *sl, char *key, char *value);
char *kvs_skiplist_get(kvs_skiplist_t *sl, char *key);
int kvs_skiplist_del(kvs_skiplist_t *sl, char *key);
int kvs_skiplist_mod(kvs_skiplist_t *sl, char *key, char *value);
int kvs_skiplist_exist(kvs_skiplist_t *sl, char *key);

int skiplist_foreach(
    kvs_skiplist_t *sl,
    int (*cb)(const char *cmd, const char *key, const char *value, void *ud),
    void *ud
);

#endif











#endif



// WAL_H-start



//init the part of WAL,set the road of log , such as "wal.log"
// Success:return 0,Failed:return 1;
int wal_init(const char *path);

//add a word to wal.log，such as "set a 10"
int wal_append(const char *cmdline);

// run the code in wal.log
// replay_cb: the important function
//success: return 0
int wal_replay(int (*replay_cb)(const char *line));

// close the function of wal
void wal_close(void);
int wal_reset();
// WAL_H-end






//SNAPSHOT_H-start

#define SNAPSHOT_H  1
#if SNAPSHOT_H
int snapshot_save(const char *path);
int snapshot_load(const char *path);
#endif 

//SNAPSHOT_H-end



//memloop-start
#define MALLOC_FREE 1
#define SELF_MEMLOOP 1
#if MALLOC_FREE
void *kvs_malloc(size_t size);
void kvs_free(void *ptr);
#endif
#if SELF_MEMLOOP


typedef struct kvs_memloop kvs_memloop_t;

/* create fixed-size pool */
kvs_memloop_t *kvs_memloop_create(size_t block_size, int batch_count);

/* destory pool */
void kvs_memloop_destroy(kvs_memloop_t *pool);

/* from pool allocate a block */
void *kvs_memloop_alloc(kvs_memloop_t *pool);

/* return the block to the pool */
void kvs_memloop_free(kvs_memloop_t *pool, void *ptr);

void kvs_memloop_dump(const char *name, kvs_memloop_t *pool);
void kvs_alloc_stat_reset(void);
void kvs_alloc_stat_dump(void);


#endif
//memloop-end
