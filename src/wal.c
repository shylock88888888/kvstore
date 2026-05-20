#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "kvstore.h"
#include "error.h"

#define PATH_MAX_WAL 100

/*
 * WAL 只记录已经成功执行的写命令。启动时通过 protocol/dispatcher 回放，
 * 保证恢复路径和客户端写入路径一致，不在 WAL 层直接操作具体 engine。
 */

static char g_wal_path[PATH_MAX_WAL] = {0};

static int wal_readline(FILE *fp, char **buf, size_t *cap) {
    int ch = 0;
    size_t len = 0;

    if (!fp || !buf || !cap) {
        return -1;
    }

    if (*buf == NULL || *cap == 0) {
        *cap = 256;
        *buf = (char *)malloc(*cap);
        if (!*buf) {
            return -1;
        }
    }

    while ((ch = fgetc(fp)) != EOF) {
        if (len + 1 >= *cap) {
            size_t new_cap = (*cap) * 2;
            char *tmp = (char *)realloc(*buf, new_cap);
            if (!tmp) {
                return -1;
            }
            *buf = tmp;
            *cap = new_cap;
        }

        if (ch == '\n') {
            break;
        }
        /*
         * WAL 以行为单位回放，兼容 CRLF 和 LF。value 中的换行由 protocol
         * 转义处理，不能在这里解释业务语义。
         */
        if (ch == '\r') {
            continue;
        }

        (*buf)[len++] = (char)ch;
    }

    if (ch == EOF && len == 0) {
        return 0;
    }

    (*buf)[len] = '\0';
    return 1;
}

int wal_init(const char *path) {
    if (!path || !path[0]) {
        return -1;
    }

    strncpy(g_wal_path, path, sizeof(g_wal_path) - 1);
    g_wal_path[sizeof(g_wal_path) - 1] = '\0';

    FILE *fp = fopen(g_wal_path, "a+");
    if (!fp) {
        return -2;
    }
    fclose(fp);

    return 0;
}

int wal_append(const char *line) {
    if (!g_wal_path[0]) {
        return -1;
    }
    if (!line || !line[0]) {
        return -2;
    }

    FILE *fp = fopen(g_wal_path, "a");
    if (!fp) {
        return -3;
    }

    /*
     * 每条写命令追加后立即 fflush，降低进程崩溃时丢失已确认写的概率。
     * 当前没有 fsync，仍然依赖操作系统刷盘策略。
     */
    int ret = fprintf(fp, "%s\n", line);
    fflush(fp);
    fclose(fp);

    if (ret < 0) {
        return -4;
    }

    return 0;
}

int wal_replay(int (*replay_cb)(const char *line)) {
    if (!g_wal_path[0]) {
        return -1;
    }
    if (!replay_cb) {
        return -2;
    }

    FILE *fp = fopen(g_wal_path, "r");
    if (!fp) {
        return 0;
    }

    char *buf = NULL;
    size_t cap = 0;
    int status = 0;
    int total = 0;
    int applied = 0;
    int skipped = 0;
    int failed = 0;

    while ((status = wal_readline(fp, &buf, &cap)) > 0) {
        if (buf[0] == '\0') {
            skipped++;
            continue;
        }
        total++;
        /*
         * 单条坏记录不阻断后续回放，便于 WAL 尾部或个别损坏时尽量恢复可用数据。
         * 调用方通过正返回值感知存在跳过记录。
         */
        if (replay_cb(buf) == 0) {
            applied++;
        } else {
            failed++;
            kvs_log_warn("wal", "WAL 回放跳过坏记录 %d: %s", total, buf);
        }
    }

    free(buf);
    fclose(fp);

    kvs_log_info("wal", "WAL 回放统计: total=%d applied=%d skipped_empty=%d failed=%d",
                 total, applied, skipped, failed);

    if (status < 0) {
        return -3;
    }
    return failed > 0 ? 1 : 0;
}

void wal_close(void) {
}

int wal_reset(void) {
    if (!g_wal_path[0]) {
        return -1;
    }

    FILE *fp = fopen(g_wal_path, "w");
    if (!fp) {
        return -2;
    }

    fclose(fp);
    return 0;
}
