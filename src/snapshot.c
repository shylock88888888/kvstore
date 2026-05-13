#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdlib.h>

//#include "snapshot.h"
#include "kvstore.h"

// enter SET key value
static int escape_value(const char *src, char *dst, size_t dst_size) {
    size_t di = 0;
    for (size_t si = 0; src[si] != '\0'; si++) {
        if (di + 2 >= dst_size) break;
        if (src[si] == '\\') {
            dst[di++] = '\\';
            dst[di++] = '\\';
        } else if (src[si] == '\n') {
            dst[di++] = '\\';
            dst[di++] = 'n';
        } else if (src[si] == '\r') {
            dst[di++] = '\\';
            dst[di++] = 'r';
        } else {
            dst[di++] = src[si];
        }
    }
    dst[di] = '\0';
    return (int)di;
}

static int is_number_str(const char *s) {
    if (!s || !*s) return 0;
    while (*s) {
        if (!isdigit((unsigned char)*s)) return 0;
        s++;
    }
    return 1;
}

static int snapshot_cb(const char *cmd, const char *key, const char *value, void *ud) {
    FILE *fp = (FILE *)ud;

    if (!fp || !cmd || !key || !value) return -1;

    size_t vlen = strlen(value);
    fprintf(fp, "%s %s %zu\r\n", cmd, key, vlen);
    if (vlen > 0) {
        fwrite(value, 1, vlen, fp);
    }
    fwrite("\r\n", 1, 2, fp);
    return 0;
}

int snapshot_save(const char *path) {

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return -1;
    }

    kvs_foreach(snapshot_cb, fp);

    fclose(fp);

    wal_reset();

    return 0;
}

int snapshot_load(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;

    char line[4096];
    char resp[1024];
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        if (len == 0) continue;

        char line_copy[4096];
        memcpy(line_copy, line, len + 1);
        char *cmd = strtok(line_copy, " ");
        char *key = strtok(NULL, " ");
        char *len_str = strtok(NULL, " ");
        char *extra = strtok(NULL, " ");

        if (cmd && key && len_str && !extra && is_number_str(len_str)) {
            size_t vlen = (size_t)strtoul(len_str, NULL, 10);
            char *value = (char *)malloc(vlen + 1);
            if (!value) break;
            size_t readn = fread(value, 1, vlen, fp);
            if (readn < vlen) {
                free(value);
                break;
            }
            value[vlen] = '\0';

            int c = fgetc(fp);
            if (c == '\r') {
                int c2 = fgetc(fp);
                if (c2 != '\n' && c2 != EOF) ungetc(c2, fp);
            } else if (c != '\n' && c != EOF) {
                ungetc(c, fp);
            }

            size_t esc_size = vlen * 2 + 1;
            char *esc = (char *)malloc(esc_size);
            if (!esc) {
                free(value);
                break;
            }
            escape_value(value, esc, esc_size);

            size_t line_size = strlen(cmd) + strlen(key) + strlen(esc) + 4;
            char *one = (char *)malloc(line_size);
            if (!one) {
                free(value);
                free(esc);
                break;
            }
            snprintf(one, line_size, "%s %s %s", cmd, key, esc);
            kvs_protocol_wal(one, (int)strlen(one), resp);

            free(one);
            free(esc);
            free(value);
        } else {
            kvs_protocol_wal(line, (int)len, resp);
        }
    }
    fclose(fp);
    return 0;
}
