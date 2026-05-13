#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "kvstore.h"

#define PATH_MAX_WAL 100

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

    while ((status = wal_readline(fp, &buf, &cap)) > 0) {
        if (buf[0] == '\0') {
            continue;
        }
        replay_cb(buf);
    }

    free(buf);
    fclose(fp);

    return (status < 0) ? -3 : 0;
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
