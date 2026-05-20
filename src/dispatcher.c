#include "dispatcher.h"
#include "error.h"

/*
 * Dispatcher 是 protocol 和 engine 之间的边界层：
 * protocol 只负责把字节流解析成 command_t，具体命令语义在这里统一转换为
 * engine 调用和协议响应，避免网络后端或协议层直接依赖具体存储结构。
 */

static int write_error(char *response, int response_size) {
	return kvs_resp_error_n(response, response_size);
}

static int dispatch_set(const kvs_engine_t *engine, const char *key, const char *value, char *response, int response_size) {
	int ret = 0;

	if (!engine || !engine->set) {
		return write_error(response, response_size);
	}

	ret = engine->set(key, value);
	if (ret < 0) {
		return kvs_resp_error_n(response, response_size);
	} else if (ret == 0) {
		return kvs_resp_ok_n(response, response_size);
	}
	return kvs_resp_exist_n(response, response_size);
}

static int dispatch_get(const kvs_engine_t *engine, const char *key, char *response, int response_size) {
	char *result = NULL;

	if (!engine || !engine->get) {
		return write_error(response, response_size);
	}

	result = engine->get(key);
	if (result == NULL) {
		return kvs_resp_no_exist_n(response, response_size);
	}
	return kvs_resp_value_n(response, response_size, result);
}

static int dispatch_del(const kvs_engine_t *engine, const char *key, char *response, int response_size) {
	int ret = 0;

	if (!engine || !engine->del) {
		return write_error(response, response_size);
	}

	ret = engine->del(key);
	if (ret < 0) {
		return kvs_resp_error_n(response, response_size);
	} else if (ret == 0) {
		return kvs_resp_ok_n(response, response_size);
	}
	return kvs_resp_no_exist_n(response, response_size);
}

static int dispatch_mod(const kvs_engine_t *engine, const char *key, const char *value, char *response, int response_size) {
	int ret = 0;

	if (!engine || !engine->mod) {
		return write_error(response, response_size);
	}

	ret = engine->mod(key, value);
	if (ret < 0) {
		return kvs_resp_error_n(response, response_size);
	} else if (ret == 0) {
		return kvs_resp_ok_n(response, response_size);
	}
	return kvs_resp_no_exist_n(response, response_size);
}

static int dispatch_exists(const kvs_engine_t *engine, const char *key, char *response, int response_size) {
	int ret = 0;

	if (!engine || !engine->exists) {
		return write_error(response, response_size);
	}

	ret = engine->exists(key);
	if (ret == 0) {
		return kvs_resp_exist_n(response, response_size);
	}
	return kvs_resp_no_exist_n(response, response_size);
}

int kvs_dispatch_command_from(const command_t *command,
                              const kvs_engine_t *default_engine,
                              char *response,
                              int response_size,
                              request_source_t source) {
	const kvs_engine_t *engine = NULL;

	/*
	 * source 当前不改变执行行为。保留来源信息是为了后续区分客户端写入、
	 * WAL 回放、Snapshot 恢复和复制流时可以集中加一致性策略。
	 */
	(void)source;

	if (command == NULL || command->token_count == 0 || response == NULL) {
		return -1;
	}
	if (command->type >= KVS_CMD_COUNT || !command->valid || command->key == NULL) {
		return write_error(response, response_size);
	}

	/*
	 * 无前缀命令使用运行时默认 engine；带 A/R/H/S 前缀的旧命令继续固定路由
	 * 到对应 engine，保证历史客户端协议兼容。
	 */
	switch (command->type) {
	case KVS_CMD_SET:
		return dispatch_set(default_engine, command->key, command->value, response, response_size);
	case KVS_CMD_GET:
		return dispatch_get(default_engine, command->key, response, response_size);
	case KVS_CMD_DEL:
		return dispatch_del(default_engine, command->key, response, response_size);
	case KVS_CMD_MOD:
		return dispatch_mod(default_engine, command->key, command->value, response, response_size);
	case KVS_CMD_EXIST:
		return dispatch_exists(default_engine, command->key, response, response_size);

	case KVS_CMD_ASET:
		engine = kvs_engine_get("array");
		return dispatch_set(engine, command->key, command->value, response, response_size);
	case KVS_CMD_AGET:
		engine = kvs_engine_get("array");
		return dispatch_get(engine, command->key, response, response_size);
	case KVS_CMD_ADEL:
		engine = kvs_engine_get("array");
		return dispatch_del(engine, command->key, response, response_size);
	case KVS_CMD_AMOD:
		engine = kvs_engine_get("array");
		return dispatch_mod(engine, command->key, command->value, response, response_size);
	case KVS_CMD_AEXIST:
		engine = kvs_engine_get("array");
		return dispatch_exists(engine, command->key, response, response_size);

	case KVS_CMD_RSET:
		engine = kvs_engine_get("rbtree");
		return dispatch_set(engine, command->key, command->value, response, response_size);
	case KVS_CMD_RGET:
		engine = kvs_engine_get("rbtree");
		return dispatch_get(engine, command->key, response, response_size);
	case KVS_CMD_RDEL:
		engine = kvs_engine_get("rbtree");
		return dispatch_del(engine, command->key, response, response_size);
	case KVS_CMD_RMOD:
		engine = kvs_engine_get("rbtree");
		return dispatch_mod(engine, command->key, command->value, response, response_size);
	case KVS_CMD_REXIST:
		engine = kvs_engine_get("rbtree");
		return dispatch_exists(engine, command->key, response, response_size);

	case KVS_CMD_HSET:
		engine = kvs_engine_get("hash");
		return dispatch_set(engine, command->key, command->value, response, response_size);
	case KVS_CMD_HGET:
		engine = kvs_engine_get("hash");
		return dispatch_get(engine, command->key, response, response_size);
	case KVS_CMD_HDEL:
		engine = kvs_engine_get("hash");
		return dispatch_del(engine, command->key, response, response_size);
	case KVS_CMD_HMOD:
		engine = kvs_engine_get("hash");
		return dispatch_mod(engine, command->key, command->value, response, response_size);
	case KVS_CMD_HEXIST:
		engine = kvs_engine_get("hash");
		return dispatch_exists(engine, command->key, response, response_size);

	case SKVS_CMD_SET:
		engine = kvs_engine_get("skiplist");
		return dispatch_set(engine, command->key, command->value, response, response_size);
	case SKVS_CMD_GET:
		engine = kvs_engine_get("skiplist");
		return dispatch_get(engine, command->key, response, response_size);
	case SKVS_CMD_DEL:
		engine = kvs_engine_get("skiplist");
		return dispatch_del(engine, command->key, response, response_size);
	case SKVS_CMD_MOD:
		engine = kvs_engine_get("skiplist");
		return dispatch_mod(engine, command->key, command->value, response, response_size);
	case SKVS_CMD_EXIST:
		engine = kvs_engine_get("skiplist");
		return dispatch_exists(engine, command->key, response, response_size);

	default:
		return write_error(response, response_size);
	}
}

int kvs_dispatch_command(const command_t *command,
                         const kvs_engine_t *default_engine,
                         char *response,
                         int response_size) {
	return kvs_dispatch_command_from(command, default_engine, response, response_size, REQUEST_FROM_CLIENT);
}
