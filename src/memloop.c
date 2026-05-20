#include "kvstore.h"
#include "error.h"

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * memloop 提供可选的固定块内存池和全局分配统计。当前数据结构默认仍可走
 * kvs_malloc/kvs_free，内存池主要用于后续热点节点类型的分配优化。
 */

static atomic_ulong g_malloc_cnt = 0;
static atomic_ulong g_free_cnt = 0;
static atomic_size_t g_malloc_bytes_total = 0;
static atomic_size_t g_malloc_bytes_live = 0;
static atomic_size_t g_malloc_bytes_peak = 0;

static atomic_ulong g_pool_alloc_cnt = 0;
static atomic_ulong g_pool_free_cnt = 0;
static atomic_ulong g_pool_expand_cnt = 0;
static atomic_ulong g_pool_blocks_live = 0;
static atomic_ulong g_pool_blocks_peak = 0;
static atomic_size_t g_pool_chunk_bytes_total = 0;

#define KVS_ALLOC_MAGIC 0x4B565341UL

typedef struct kvs_alloc_header {
    uint32_t magic;
    uint32_t reserved;
    size_t size;
} kvs_alloc_header_t;

static void update_peak_size(atomic_size_t *peak, size_t current) {
    size_t snapshot = atomic_load(peak);

    while (snapshot < current &&
           !atomic_compare_exchange_weak(peak, &snapshot, current)) {
    }
}

static void update_peak_ulong(atomic_ulong *peak, unsigned long current) {
    unsigned long snapshot = atomic_load(peak);

    while (snapshot < current &&
           !atomic_compare_exchange_weak(peak, &snapshot, current)) {
    }
}

#if MALLOC_FREE
void *kvs_malloc(size_t size) {
    kvs_alloc_header_t *header = NULL;

    header = (kvs_alloc_header_t *)malloc(sizeof(kvs_alloc_header_t) + size);
    if (header) {
        void *ptr = NULL;

        /*
         * 在用户指针前放置 header，用于统计 live bytes，并在 free 时识别
         * 非 kvs_malloc 分配的指针。
         */
        header->magic = KVS_ALLOC_MAGIC;
        header->reserved = 0;
        header->size = size;
        ptr = (void *)(header + 1);
        size_t live = atomic_fetch_add(&g_malloc_bytes_live, size) + size;
        atomic_fetch_add(&g_malloc_cnt, 1);
        atomic_fetch_add(&g_malloc_bytes_total, size);
        update_peak_size(&g_malloc_bytes_peak, live);
        return ptr;
    }

    return NULL;
}

void kvs_free(void *ptr) {
    kvs_alloc_header_t *header = NULL;

    if (!ptr) {
        return;
    }

    header = ((kvs_alloc_header_t *)ptr) - 1;
    if (header->magic != KVS_ALLOC_MAGIC) {
        kvs_log_warn("allocator", "忽略无效 free");
        return;
    }

    atomic_fetch_add(&g_free_cnt, 1);
    atomic_fetch_sub(&g_malloc_bytes_live, header->size);
    header->magic = 0;
    free(header);
}
#endif

#if SELF_MEMLOOP
#define KVS_MEMLOOP_MAGIC 0x4B56534DUL

typedef struct memloop_block_header {
    struct memloop_block_header *next;
    struct kvs_memloop *owner;
    uint32_t magic;
    uint32_t in_use;
} memloop_block_header_t;

struct kvs_memloop {
    size_t block_size;
    size_t stride;
    int batch_count;
    memloop_block_header_t *freelist;
    void **chunks;
    int chunk_count;
    int chunk_capacity;
    unsigned long total_blocks;
    unsigned long free_blocks;
    unsigned long peak_in_use;
};

static int memloop_expand(kvs_memloop_t *pool) {
    int n = 0;
    char *chunk = NULL;

    if (!pool) {
        return -1;
    }

    n = pool->batch_count;
    chunk = (char *)malloc(pool->stride * (size_t)n);
    if (!chunk) {
        return -1;
    }

    if (pool->chunk_count == pool->chunk_capacity) {
        int new_cap = (pool->chunk_capacity == 0) ? 4 : pool->chunk_capacity * 2;
        void **new_chunks = (void **)realloc(pool->chunks, (size_t)new_cap * sizeof(void *));
        if (!new_chunks) {
            free(chunk);
            return -1;
        }
        pool->chunks = new_chunks;
        pool->chunk_capacity = new_cap;
    }

    pool->chunks[pool->chunk_count++] = chunk;
    pool->total_blocks += (unsigned long)n;
    pool->free_blocks += (unsigned long)n;
    atomic_fetch_add(&g_pool_expand_cnt, 1);
    atomic_fetch_add(&g_pool_chunk_bytes_total, pool->stride * (size_t)n);

    /*
     * 扩容时一次申请连续 chunk，再切成固定大小块挂到 freelist，减少频繁 malloc。
     */
    for (int i = 0; i < n; i++) {
        memloop_block_header_t *header =
            (memloop_block_header_t *)(chunk + (size_t)i * pool->stride);
        header->owner = pool;
        header->magic = KVS_MEMLOOP_MAGIC;
        header->in_use = 0;
        header->next = pool->freelist;
        pool->freelist = header;
    }

    return 0;
}

kvs_memloop_t *kvs_memloop_create(size_t block_size, int batch_count) {
    kvs_memloop_t *pool = NULL;

    if (block_size == 0 || batch_count <= 0) {
        return NULL;
    }

    pool = (kvs_memloop_t *)malloc(sizeof(kvs_memloop_t));
    if (!pool) {
        return NULL;
    }

    memset(pool, 0, sizeof(*pool));
    pool->block_size = block_size;
    pool->stride = sizeof(memloop_block_header_t) + block_size;
    pool->batch_count = batch_count;

    return pool;
}

void kvs_memloop_destroy(kvs_memloop_t *pool) {
    if (!pool) {
        return;
    }

    if (pool->total_blocks != pool->free_blocks) {
        kvs_log_warn("memloop", "destroy with %lu leaked blocks",
                     pool->total_blocks - pool->free_blocks);
    }

    for (int i = 0; i < pool->chunk_count; i++) {
        free(pool->chunks[i]);
    }

    free(pool->chunks);
    free(pool);
}

void *kvs_memloop_alloc(kvs_memloop_t *pool) {
    memloop_block_header_t *header = NULL;
    unsigned long live_blocks = 0;

    if (!pool) {
        return NULL;
    }

    if (!pool->freelist && memloop_expand(pool) != 0) {
        return NULL;
    }

    header = pool->freelist;
    if (!header || header->magic != KVS_MEMLOOP_MAGIC || header->owner != pool) {
        return NULL;
    }

    pool->freelist = header->next;
    header->next = NULL;
    header->in_use = 1;
    pool->free_blocks--;

    atomic_fetch_add(&g_pool_alloc_cnt, 1);
    live_blocks = atomic_fetch_add(&g_pool_blocks_live, 1) + 1;
    update_peak_ulong(&g_pool_blocks_peak, live_blocks);

    if (pool->total_blocks >= pool->free_blocks) {
        unsigned long in_use = pool->total_blocks - pool->free_blocks;
        if (pool->peak_in_use < in_use) {
            pool->peak_in_use = in_use;
        }
    }

    return (void *)(header + 1);
}

void kvs_memloop_free(kvs_memloop_t *pool, void *ptr) {
    memloop_block_header_t *header = NULL;

    if (!pool || !ptr) {
        return;
    }

    header = ((memloop_block_header_t *)ptr) - 1;
    if (header->magic != KVS_MEMLOOP_MAGIC || header->owner != pool) {
        kvs_log_warn("memloop", "忽略无效 free");
        return;
    }
    if (!header->in_use) {
        kvs_log_warn("memloop", "double free ignored");
        return;
    }

    header->in_use = 0;
    header->next = pool->freelist;
    pool->freelist = header;
    pool->free_blocks++;

    atomic_fetch_add(&g_pool_free_cnt, 1);
    atomic_fetch_sub(&g_pool_blocks_live, 1);
}

void kvs_memloop_dump(const char *name, kvs_memloop_t *pool) {
    if (!pool) {
        printf("[memloop] %s: not initialized\n", name ? name : "pool");
        return;
    }

    printf("\n========== Memloop Pool ==========\n");
    printf("name            : %s\n", name ? name : "pool");
    printf("block size       : %zu\n", pool->block_size);
    printf("stride           : %zu\n", pool->stride);
    printf("batch count      : %d\n", pool->batch_count);
    printf("chunk count      : %d\n", pool->chunk_count);
    printf("total blocks     : %lu\n", pool->total_blocks);
    printf("free blocks      : %lu\n", pool->free_blocks);
    printf("live blocks      : %lu\n", pool->total_blocks - pool->free_blocks);
    printf("peak live blocks : %lu\n", pool->peak_in_use);
    printf("==================================\n");
}

void kvs_alloc_stat_reset(void) {
    atomic_store(&g_malloc_cnt, 0);
    atomic_store(&g_free_cnt, 0);
    atomic_store(&g_malloc_bytes_total, 0);
    atomic_store(&g_malloc_bytes_live, 0);
    atomic_store(&g_malloc_bytes_peak, 0);
    atomic_store(&g_pool_alloc_cnt, 0);
    atomic_store(&g_pool_free_cnt, 0);
    atomic_store(&g_pool_expand_cnt, 0);
    atomic_store(&g_pool_blocks_live, 0);
    atomic_store(&g_pool_blocks_peak, 0);
    atomic_store(&g_pool_chunk_bytes_total, 0);
}

void kvs_alloc_stat_dump(void) {
    unsigned long malloc_calls = atomic_load(&g_malloc_cnt);
    unsigned long free_calls = atomic_load(&g_free_cnt);
    size_t malloc_total = atomic_load(&g_malloc_bytes_total);
    size_t malloc_live = atomic_load(&g_malloc_bytes_live);
    size_t malloc_peak = atomic_load(&g_malloc_bytes_peak);
    unsigned long pool_allocs = atomic_load(&g_pool_alloc_cnt);
    unsigned long pool_frees = atomic_load(&g_pool_free_cnt);
    unsigned long pool_expands = atomic_load(&g_pool_expand_cnt);
    unsigned long pool_live = atomic_load(&g_pool_blocks_live);
    unsigned long pool_peak = atomic_load(&g_pool_blocks_peak);
    size_t pool_bytes = atomic_load(&g_pool_chunk_bytes_total);

    printf("\n========== KVS Allocator Stats ==========\n");
    printf("malloc calls         : %lu\n", malloc_calls);
    printf("free calls           : %lu\n", free_calls);
    printf("malloc live blocks   : %lu\n", malloc_calls >= free_calls ? malloc_calls - free_calls : 0);
    printf("malloc bytes total   : %zu\n", malloc_total);
    printf("malloc bytes live    : %zu\n", malloc_live);
    printf("malloc bytes peak    : %zu\n", malloc_peak);
    printf("pool alloc calls     : %lu\n", pool_allocs);
    printf("pool free calls      : %lu\n", pool_frees);
    printf("pool live blocks     : %lu\n", pool_live);
    printf("pool peak blocks     : %lu\n", pool_peak);
    printf("pool expand calls    : %lu\n", pool_expands);
    printf("pool chunk bytes     : %zu\n", pool_bytes);
    printf("=========================================\n");
}
#endif
