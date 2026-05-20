#include "error.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/*
 * error.c 统一生成文本协议响应和日志输出。dispatcher 通过这里把 engine
 * 返回值转换为客户端可见响应，避免每个 engine 自己拼协议字符串。
 */

static int kvs_resp_copy(char *response, int response_size, const char *text) {
    int len = 0;

    if (!response || response_size <= 0 || !text) {
        return KVS_STATUS_ERR;
    }

    len = (int)strlen(text);
    /*
     * 缓冲区不足时写空串，避免调用方误把残留内容当作有效响应发送。
     */
    if (response_size <= len) {
        response[0] = '\0';
        return KVS_STATUS_ERR;
    }

    memcpy(response, text, (size_t)len + 1);
    return len;
}

int kvs_resp_ok(char *response) {
    return kvs_resp_ok_n(response, 5);
}

int kvs_resp_error(char *response) {
    return kvs_resp_error_n(response, 8);
}

int kvs_resp_exist(char *response) {
    return kvs_resp_exist_n(response, 8);
}

int kvs_resp_no_exist(char *response) {
    return kvs_resp_no_exist_n(response, 11);
}

int kvs_resp_value(char *response, const char *value) {
    return kvs_resp_value_n(response, 65536, value);
}

int kvs_resp_ok_n(char *response, int response_size) {
    return kvs_resp_copy(response, response_size, "OK\r\n");
}

int kvs_resp_error_n(char *response, int response_size) {
    return kvs_resp_copy(response, response_size, "ERROR\r\n");
}

int kvs_resp_exist_n(char *response, int response_size) {
    return kvs_resp_copy(response, response_size, "EXIST\r\n");
}

int kvs_resp_no_exist_n(char *response, int response_size) {
    return kvs_resp_copy(response, response_size, "NO EXIST\r\n");
}

int kvs_resp_value_n(char *response, int response_size, const char *value) {
    int len = 0;

    if (!value) {
        return kvs_resp_no_exist_n(response, response_size);
    }

    if (!response || response_size <= 0) {
        return KVS_STATUS_ERR;
    }

    len = (int)strlen(value);
    if (response_size <= len + 2) {
        return kvs_resp_error_n(response, response_size);
    }

    memcpy(response, value, (size_t)len);
    response[len] = '\r';
    response[len + 1] = '\n';
    response[len + 2] = '\0';
    return len + 2;
}

int kvs_resp_is_ok(const char *response, int length) {
    return response && length == 4 && strcmp(response, "OK\r\n") == 0;
}

int kvs_resp_is_error(const char *response) {
    return response && strcmp(response, "ERROR\r\n") == 0;
}

static void kvs_vlog(FILE *stream, const char *level, const char *module, const char *fmt, va_list ap) {
    if (!stream || !level || !fmt) {
        return;
    }

    if (module && module[0]) {
        fprintf(stream, "[%s][%s] ", level, module);
    } else {
        fprintf(stream, "[%s] ", level);
    }

    vfprintf(stream, fmt, ap);
    fputc('\n', stream);
    fflush(stream);
}

void kvs_log_info(const char *module, const char *fmt, ...) {
    va_list ap;

    va_start(ap, fmt);
    kvs_vlog(stdout, "INFO", module, fmt, ap);
    va_end(ap);
}

void kvs_log_warn(const char *module, const char *fmt, ...) {
    va_list ap;

    va_start(ap, fmt);
    kvs_vlog(stderr, "WARN", module, fmt, ap);
    va_end(ap);
}

void kvs_log_error(const char *module, const char *fmt, ...) {
    va_list ap;

    va_start(ap, fmt);
    kvs_vlog(stderr, "ERROR", module, fmt, ap);
    va_end(ap);
}
