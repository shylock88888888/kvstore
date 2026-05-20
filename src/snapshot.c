#include <stdio.h>
#include "engine.h"
#include "kvstore.h"

/*
 * Snapshot 保存所有 engine 的稳定视图。写入先落到临时文件，再 rename 覆盖目标，
 * 避免进程中断时留下半个 snapshot 文件。
 */

int snapshot_save(const char *path) {
    int ret = 0;
    char tmp_path[4096];

    if (!path || snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path) >= (int)sizeof(tmp_path)) {
        return -1;
    }

    FILE *fp = fopen(tmp_path, "wb");
    if (!fp) {
        return -1;
    }

    ret = kvs_engine_dump_all(fp);
    if (ret == 0 && fflush(fp) != 0) {
        ret = -1;
    }
    if (fclose(fp) != 0) {
        ret = -1;
    }

    if (ret != 0) {
        remove(tmp_path);
        return -1;
    }

    /*
     * 只有完整 dump 和 flush 都成功后才替换旧快照。rename 成功后再清空 WAL，
     * 保证 snapshot + WAL 至少能覆盖最近一次持久化后的写入。
     */
    if (rename(tmp_path, path) != 0) {
        remove(tmp_path);
        return -1;
    }

    wal_reset();

    return 0;
}

int snapshot_load(const char *path) {
    /*
     * 首次启动没有 Snapshot 是正常状态，调用方继续回放 WAL 即可。
     */
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;

    int ret = kvs_engine_load_all(fp);
    fclose(fp);
    return ret;
}
