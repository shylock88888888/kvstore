#ifndef __KVS_PROTOCOL_H__
#define __KVS_PROTOCOL_H__

#include <stddef.h>

#ifndef KVS_MAX_TOKENS
#define KVS_MAX_TOKENS 128
#endif

#ifndef KVS_MAX_LINE_LENGTH
#define KVS_MAX_LINE_LENGTH 65536
#endif

/**
 * @brief 协议层识别出的命令类型。
 *
 * 枚举顺序必须和 src/protocol.c 中的命令名表保持一致，dispatcher
 * 依赖该类型完成命令到 engine 的路由。
 */
typedef enum {
	KVS_CMD_START = 0,
	KVS_CMD_SET = KVS_CMD_START,
	KVS_CMD_GET,
	KVS_CMD_DEL,
	KVS_CMD_MOD,
	KVS_CMD_EXIST,
	KVS_CMD_ASET,
	KVS_CMD_AGET,
	KVS_CMD_ADEL,
	KVS_CMD_AMOD,
	KVS_CMD_AEXIST,
	KVS_CMD_RSET,
	KVS_CMD_RGET,
	KVS_CMD_RDEL,
	KVS_CMD_RMOD,
	KVS_CMD_REXIST,
	KVS_CMD_HSET,
	KVS_CMD_HGET,
	KVS_CMD_HDEL,
	KVS_CMD_HMOD,
	KVS_CMD_HEXIST,
	SKVS_CMD_SET,
	SKVS_CMD_GET,
	SKVS_CMD_DEL,
	SKVS_CMD_MOD,
	SKVS_CMD_EXIST,
	KVS_CMD_COUNT,
	KVS_CMD_UNKNOWN = KVS_CMD_COUNT
} command_type_t;

/**
 * @brief 一条已经被协议层解析后的命令。
 *
 * command_t 只描述命令语义，不执行存储操作；后续由 dispatcher 根据
 * type/name/key/value 选择目标 engine。key/value 指针通常指向原始请求缓冲区
 * 或 value_buf，因此调用方需要保证执行期间请求缓冲区仍然有效。
 */
typedef struct command_s {
	command_type_t type;
	const char *name;
	char *key;
	char *value;
	int token_count;
	int valid;
	char value_buf[KVS_MAX_LINE_LENGTH];
} command_t;

/**
 * @brief 将命令名转换为内部命令类型。
 * @param name 客户端或持久化记录中的命令名。
 * @return 已知命令返回对应 command_type_t，未知命令返回 KVS_CMD_UNKNOWN。
 */
command_type_t protocol_command_type(const char *name);

/**
 * @brief 解析普通行协议命令。
 * @param request 可修改的请求缓冲区，函数内部会切分 token。
 * @param command 输出解析后的命令结构。
 * @return 解析流程成功返回 0，参数非法返回 -1；命令格式是否合法通过 command->valid 表示。
 */
int protocol_parse_command(char *request, command_t *command);

/**
 * @brief 解析带 value 长度头的命令头。
 * @param header 可修改的命令头缓冲区，格式为 "CMD key length"。
 * @param command 输出命令名和 key 等信息。
 * @param value_length 输出后续 value 的字节长度。
 * @return 是合法长度头返回 1，不是长度头返回 0，参数错误返回 -1。
 */
int protocol_parse_length_header(char *header, command_t *command, int *value_length);

/**
 * @brief 判断命令是否需要 value 字段。
 * @param type 命令类型。
 * @return 需要 value 返回 1，否则返回 0。
 */
int protocol_command_needs_value(command_type_t type);

/**
 * @brief 判断命令是否会修改存储状态。
 * @param type 命令类型。
 * @return 写命令返回 1，读命令或未知命令返回 0。
 */
int protocol_command_is_write(command_type_t type);

/**
 * @brief 判断命令名是否支持 length-style 协议。
 * @param name 命令名。
 * @return 支持带长度 value 的命令返回 1，否则返回 0。
 */
int protocol_command_is_length_name(const char *name);

/**
 * @brief 判断字符串是否只包含数字字符。
 * @param s 待检查字符串。
 * @return 非空纯数字字符串返回 1，否则返回 0。
 */
int protocol_is_number_string(const char *s);

/**
 * @brief 将 value 转义为适合写入 WAL/Snapshot 的单行文本。
 * @param src 原始 value。
 * @param dst 输出缓冲区。
 * @param dst_size 输出缓冲区长度。
 * @return 写入 dst 的字节数，参数错误返回 -1。
 */
int protocol_escape_value(const char *src, char *dst, size_t dst_size);

#endif
