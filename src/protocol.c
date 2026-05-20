#include "protocol.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/*
 * Protocol 层只负责识别命令、拆分 key/value 和处理 value 转义。
 * 它不调用 engine、不写 WAL，也不处理 socket，保持协议解析和命令执行解耦。
 */

static const char *g_command_names[] = {
	"SET", "GET", "DEL", "MOD", "EXIST",
	"ASET", "AGET", "ADEL", "AMOD", "AEXIST",
	"RSET", "RGET", "RDEL", "RMOD", "REXIST",
	"HSET", "HGET", "HDEL", "HMOD", "HEXIST",
	"SSET", "SGET", "SDEL", "SMOD", "SEXIST"
};

command_type_t protocol_command_type(const char *name) {
	if (!name) {
		return KVS_CMD_UNKNOWN;
	}

	for (int i = KVS_CMD_START; i < KVS_CMD_COUNT; i++) {
		if (strcmp(name, g_command_names[i]) == 0) {
			return (command_type_t)i;
		}
	}

	return KVS_CMD_UNKNOWN;
}

int protocol_command_needs_value(command_type_t type) {
	switch (type) {
	case KVS_CMD_SET:
	case KVS_CMD_MOD:
	case KVS_CMD_ASET:
	case KVS_CMD_AMOD:
	case KVS_CMD_RSET:
	case KVS_CMD_RMOD:
	case KVS_CMD_HSET:
	case KVS_CMD_HMOD:
	case SKVS_CMD_SET:
	case SKVS_CMD_MOD:
		return 1;
	default:
		return 0;
	}
}

int protocol_command_is_write(command_type_t type) {
	switch (type) {
	case KVS_CMD_SET:
	case KVS_CMD_DEL:
	case KVS_CMD_MOD:
	case KVS_CMD_ASET:
	case KVS_CMD_ADEL:
	case KVS_CMD_AMOD:
	case KVS_CMD_RSET:
	case KVS_CMD_RDEL:
	case KVS_CMD_RMOD:
	case KVS_CMD_HSET:
	case KVS_CMD_HDEL:
	case KVS_CMD_HMOD:
	case SKVS_CMD_SET:
	case SKVS_CMD_DEL:
	case SKVS_CMD_MOD:
		return 1;
	default:
		return 0;
	}
}

int protocol_command_is_length_name(const char *name) {
	command_type_t type = protocol_command_type(name);
	return protocol_command_needs_value(type);
}

int protocol_is_number_string(const char *s) {
	if (!s || !*s) {
		return 0;
	}

	while (*s) {
		if (!isdigit((unsigned char)*s)) {
			return 0;
		}
		s++;
	}

	return 1;
}

static char *join_value_tokens(char **tokens, int count, int start_idx, char *buf, size_t buf_size) {
	size_t used = 0;

	if (start_idx >= count || !tokens[start_idx] || !buf || buf_size == 0) {
		return NULL;
	}

	buf[0] = '\0';
	for (int i = start_idx; i < count; i++) {
		const char *part = tokens[i];
		size_t part_len = strlen(part);

		/*
		 * 普通行协议允许 value 中包含空格。strtok 已经按空白切开 token，
		 * 这里把 value 起始后的 token 拼回去，保持旧协议行为。
		 */
		if (i != start_idx && used + 1 < buf_size) {
			buf[used++] = ' ';
			buf[used] = '\0';
		}

		if (used + part_len >= buf_size) {
			part_len = buf_size - used - 1;
		}
		memcpy(buf + used, part, part_len);
		used += part_len;
		buf[used] = '\0';

		if (used + 1 >= buf_size) {
			break;
		}
	}

	return buf;
}

static void unescape_value(char *s) {
	if (!s) {
		return;
	}

	char *src = s;
	char *dst = s;
	/*
	 * WAL/Snapshot 使用单行文本保存普通命令，因此回放时需要把 \n/\r/\\
	 * 还原成真实 value 字节。
	 */
	while (*src) {
		if (*src == '\\' && *(src + 1) != '\0') {
			if (*(src + 1) == 'n') {
				*dst = '\n';
				src += 2;
			} else if (*(src + 1) == 'r') {
				*dst = '\r';
				src += 2;
			} else if (*(src + 1) == '\\') {
				*dst = '\\';
				src += 2;
			} else {
				*dst = *src;
				src++;
			}
		} else {
			*dst = *src;
			src++;
		}
		dst++;
	}
	*dst = '\0';
}

int protocol_escape_value(const char *src, char *dst, size_t dst_size) {
	size_t di = 0;

	if (!src || !dst || dst_size == 0) {
		return -1;
	}

	for (size_t si = 0; src[si] != '\0'; si++) {
		if (di + 2 >= dst_size) {
			break;
		}

		/*
		 * 只转义会破坏单行记录边界的字符，避免 WAL/Snapshot 回放时把一个
		 * value 拆成多条命令。
		 */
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

int protocol_parse_command(char *request, command_t *command) {
	char *tokens[KVS_MAX_TOKENS] = {0};
	int count = 0;

	if (!request || !command) {
		return -1;
	}

	memset(command, 0, sizeof(*command));
	command->type = KVS_CMD_UNKNOWN;

	/*
	 * 这里会原地修改 request。调用方在需要保留原始命令写 WAL 时，必须先拷贝
	 * 一份原始行，避免 strtok 改写空白分隔符。
	 */
	char *token = strtok(request, " \r\n");
	while (token != NULL && count < KVS_MAX_TOKENS) {
		tokens[count++] = token;
		token = strtok(NULL, " \r\n");
	}

	command->token_count = count;
	if (count == 0) {
		return 0;
	}

	command->name = tokens[0];
	command->type = protocol_command_type(tokens[0]);
	command->key = (count > 1) ? tokens[1] : NULL;
	command->value = (count > 2) ? tokens[2] : NULL;

	if (command->type >= KVS_CMD_COUNT || command->key == NULL) {
		command->valid = 0;
		return 0;
	}

	if (protocol_command_needs_value(command->type)) {
		if (count < 3) {
			command->valid = 0;
			return 0;
		}
		command->value = join_value_tokens(tokens, count, 2, command->value_buf, sizeof(command->value_buf));
		if (!command->value) {
			command->valid = 0;
			return 0;
		}
		unescape_value(command->value);
	}

	command->valid = 1;
	return 0;
}

int protocol_parse_length_header(char *header, command_t *command, int *value_length) {
	char *cmd = NULL;
	char *key = NULL;
	char *len_str = NULL;
	char *extra = NULL;

	if (!header || !command || !value_length) {
		return -1;
	}

	memset(command, 0, sizeof(*command));
	command->type = KVS_CMD_UNKNOWN;
	*value_length = 0;

	cmd = strtok(header, " ");
	key = strtok(NULL, " ");
	len_str = strtok(NULL, " ");
	extra = strtok(NULL, " ");

	/*
	 * length-style 头必须精确为三个字段。多出的字段可能意味着它其实是普通命令，
	 * 这里返回 0 让上层继续按普通行协议处理。
	 */
	if (!cmd || !key || !len_str || extra) {
		return 0;
	}
	if (!protocol_is_number_string(len_str) || !protocol_command_is_length_name(cmd)) {
		return 0;
	}

	command->name = cmd;
	command->type = protocol_command_type(cmd);
	command->key = key;
	command->token_count = 3;
	command->valid = (command->type < KVS_CMD_COUNT);
	*value_length = atoi(len_str);

	return command->valid ? 1 : 0;
}
