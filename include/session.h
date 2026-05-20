#ifndef __KVS_SESSION_H__
#define __KVS_SESSION_H__

#include "dispatcher.h"

/**
 * @brief 判断字符串是否为非空纯数字。
 * @param s 待检查字符串。
 * @return 是纯数字返回 1，否则返回 0。
 */
int kvs_session_is_number_string(const char *s);

/**
 * @brief 判断命令是否使用 length-style value。
 * @param cmd 命令名。
 * @return 支持 length-style 返回 1，否则返回 0。
 */
int kvs_session_is_length_command(const char *cmd);

/**
 * @brief 判断一行请求是否为写命令。
 * @param buf 请求缓冲区起始位置。
 * @param len 可读取长度。
 * @return 写命令返回 1，否则返回 0。
 */
int kvs_session_is_write_command_line(const char *buf, int len);

/**
 * @brief session 层调用的命令处理函数。
 */
typedef int (*kvs_session_msg_handler)(char *msg, int length, char *response);

/**
 * @brief session 层调用的复制发送函数。
 */
typedef int (*kvs_session_replicate_fn)(const char *data, int len, int add_newline);

/**
 * @brief 跨网络后端复用的请求处理上下文。
 *
 * Reactor/Proactor/NtyCo 使用不同 I/O 模型，但请求切包、length-style 命令、
 * WAL/Snapshot/Replication 来源语义保持一致，因此统一收敛到该结构处理。
 */
typedef struct kvs_session {
	char *rbuffer;
	int *rlength;
	char *wbuffer;
	int *wlength;
	int send_response;
	int replicate_writes;
	request_source_t source;
	kvs_session_msg_handler handler;
	kvs_session_replicate_fn replicate;
} kvs_session_t;

/**
 * @brief 消费 session 读缓冲区并生成响应/复制输出。
 * @param session 请求处理上下文。
 * @return 写入响应缓冲区的长度，失败返回 -1。
 */
int kvs_session_process(kvs_session_t *session);

#endif
