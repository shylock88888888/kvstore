#ifndef __KVS_PROTOCOL_H__
#define __KVS_PROTOCOL_H__

#include <stddef.h>

#ifndef KVS_MAX_TOKENS
#define KVS_MAX_TOKENS 128
#endif

#ifndef KVS_MAX_LINE_LENGTH
#define KVS_MAX_LINE_LENGTH 65536
#endif

typedef enum {
	KVS_CMD_START = 0,
	KVS_CMD_SET = KVS_CMD_START,
	KVS_CMD_GET,
	KVS_CMD_DEL,
	KVS_CMD_MOD,
	KVS_CMD_EXIST,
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

typedef struct command_s {
	command_type_t type;
	const char *name;
	char *key;
	char *value;
	int token_count;
	int valid;
	char value_buf[KVS_MAX_LINE_LENGTH];
} command_t;

command_type_t protocol_command_type(const char *name);
int protocol_parse_command(char *request, command_t *command);
int protocol_parse_length_header(char *header, command_t *command, int *value_length);
int protocol_command_needs_value(command_type_t type);
int protocol_command_is_write(command_type_t type);
int protocol_command_is_length_name(const char *name);
int protocol_is_number_string(const char *s);
int protocol_escape_value(const char *src, char *dst, size_t dst_size);

#endif
