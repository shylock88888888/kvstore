#ifndef KVS_ERROR_H
#define KVS_ERROR_H

/**
 * @brief 模块内部通用状态码。
 *
 * 对外协议响应仍使用 OK/ERROR/EXIST 等文本；状态码主要用于模块内部表达错误原因。
 */
typedef enum {
    KVS_STATUS_OK = 0,
    KVS_STATUS_ERR = -1,
    KVS_STATUS_INVALID = -2,
    KVS_STATUS_NOMEM = -3,
    KVS_STATUS_IO = -4,
    KVS_STATUS_NOT_FOUND = 1,
    KVS_STATUS_EXIST = 2
} kvs_status_t;

/**
 * @brief 写入 "OK\r\n" 响应。
 * @param response 输出缓冲区。
 * @return 响应长度，失败返回 KVS_STATUS_ERR。
 */
int kvs_resp_ok(char *response);

/**
 * @brief 写入 "ERROR\r\n" 响应。
 * @param response 输出缓冲区。
 * @return 响应长度，失败返回 KVS_STATUS_ERR。
 */
int kvs_resp_error(char *response);

/**
 * @brief 写入 "EXIST\r\n" 响应。
 * @param response 输出缓冲区。
 * @return 响应长度，失败返回 KVS_STATUS_ERR。
 */
int kvs_resp_exist(char *response);

/**
 * @brief 写入 "NO EXIST\r\n" 响应。
 * @param response 输出缓冲区。
 * @return 响应长度，失败返回 KVS_STATUS_ERR。
 */
int kvs_resp_no_exist(char *response);

/**
 * @brief 将 value 包装为协议响应。
 * @param response 输出缓冲区。
 * @param value 存储引擎返回的 value。
 * @return 响应长度，失败返回 KVS_STATUS_ERR。
 */
int kvs_resp_value(char *response, const char *value);

/**
 * @brief 写入带长度保护的 "OK\r\n" 响应。
 * @param response 输出缓冲区。
 * @param response_size 输出缓冲区长度。
 * @return 响应长度，失败返回 KVS_STATUS_ERR。
 */
int kvs_resp_ok_n(char *response, int response_size);

/**
 * @brief 写入带长度保护的 "ERROR\r\n" 响应。
 * @param response 输出缓冲区。
 * @param response_size 输出缓冲区长度。
 * @return 响应长度，失败返回 KVS_STATUS_ERR。
 */
int kvs_resp_error_n(char *response, int response_size);

/**
 * @brief 写入带长度保护的 "EXIST\r\n" 响应。
 * @param response 输出缓冲区。
 * @param response_size 输出缓冲区长度。
 * @return 响应长度，失败返回 KVS_STATUS_ERR。
 */
int kvs_resp_exist_n(char *response, int response_size);

/**
 * @brief 写入带长度保护的 "NO EXIST\r\n" 响应。
 * @param response 输出缓冲区。
 * @param response_size 输出缓冲区长度。
 * @return 响应长度，失败返回 KVS_STATUS_ERR。
 */
int kvs_resp_no_exist_n(char *response, int response_size);

/**
 * @brief 将 value 写入带长度保护的协议响应。
 * @param response 输出缓冲区。
 * @param response_size 输出缓冲区长度。
 * @param value 存储引擎返回的 value。
 * @return 响应长度，失败返回 KVS_STATUS_ERR。
 */
int kvs_resp_value_n(char *response, int response_size, const char *value);

/**
 * @brief 判断响应是否为精确的 "OK\r\n"。
 * @param response 响应字符串。
 * @param length 响应长度。
 * @return 是 OK 响应返回 1，否则返回 0。
 */
int kvs_resp_is_ok(const char *response, int length);

/**
 * @brief 判断响应是否为精确的 "ERROR\r\n"。
 * @param response 响应字符串。
 * @return 是 ERROR 响应返回 1，否则返回 0。
 */
int kvs_resp_is_error(const char *response);

/**
 * @brief 输出 info 级别日志。
 * @param module 模块名，可为空。
 * @param fmt printf 风格格式串。
 */
void kvs_log_info(const char *module, const char *fmt, ...);

/**
 * @brief 输出 warn 级别日志。
 * @param module 模块名，可为空。
 * @param fmt printf 风格格式串。
 */
void kvs_log_warn(const char *module, const char *fmt, ...);

/**
 * @brief 输出 error 级别日志。
 * @param module 模块名，可为空。
 * @param fmt printf 风格格式串。
 */
void kvs_log_error(const char *module, const char *fmt, ...);

#endif
