#include "dispatcher.h"

#include <stdio.h>

static int write_error(char *response) {
	return sprintf(response, "ERROR\r\n");
}

static int dispatch_set(const kvs_engine_t *engine, const char *key, const char *value, char *response) {
	int ret = 0;

	if (!engine || !engine->set) {
		return write_error(response);
	}

	ret = engine->set(key, value);
	if (ret < 0) {
		return sprintf(response, "ERROR\r\n");
	} else if (ret == 0) {
		return sprintf(response, "OK\r\n");
	}
	return sprintf(response, "EXIST\r\n");
}

static int dispatch_get(const kvs_engine_t *engine, const char *key, char *response) {
	char *result = NULL;

	if (!engine || !engine->get) {
		return write_error(response);
	}

	result = engine->get(key);
	if (result == NULL) {
		return sprintf(response, "NO EXIST\r\n");
	}
	return sprintf(response, "%s\r\n", result);
}

static int dispatch_del(const kvs_engine_t *engine, const char *key, char *response) {
	int ret = 0;

	if (!engine || !engine->del) {
		return write_error(response);
	}

	ret = engine->del(key);
	if (ret < 0) {
		return sprintf(response, "ERROR\r\n");
	} else if (ret == 0) {
		return sprintf(response, "OK\r\n");
	}
	return sprintf(response, "NO EXIST\r\n");
}

static int dispatch_mod(const kvs_engine_t *engine, const char *key, const char *value, char *response) {
	int ret = 0;

	if (!engine || !engine->mod) {
		return write_error(response);
	}

	ret = engine->mod(key, value);
	if (ret < 0) {
		return sprintf(response, "ERROR\r\n");
	} else if (ret == 0) {
		return sprintf(response, "OK\r\n");
	}
	return sprintf(response, "NO EXIST\r\n");
}

static int dispatch_exists(const kvs_engine_t *engine, const char *key, char *response) {
	int ret = 0;

	if (!engine || !engine->exists) {
		return write_error(response);
	}

	ret = engine->exists(key);
	if (ret == 0) {
		return sprintf(response, "EXIST\r\n");
	}
	return sprintf(response, "NO EXIST\r\n");
}

int kvs_dispatch_command(const command_t *command,
                         const kvs_engine_t *default_engine,
                         char *response,
                         int response_size) {
	const kvs_engine_t *engine = NULL;

	(void)response_size;

	if (command == NULL || command->token_count == 0 || response == NULL) {
		return -1;
	}
	if (command->type >= KVS_CMD_COUNT || !command->valid || command->key == NULL) {
		return write_error(response);
	}

	switch (command->type) {
	case KVS_CMD_SET:
		return dispatch_set(default_engine, command->key, command->value, response);
	case KVS_CMD_GET:
		return dispatch_get(default_engine, command->key, response);
	case KVS_CMD_DEL:
		return dispatch_del(default_engine, command->key, response);
	case KVS_CMD_MOD:
		return dispatch_mod(default_engine, command->key, command->value, response);
	case KVS_CMD_EXIST:
		return dispatch_exists(default_engine, command->key, response);

	case KVS_CMD_RSET:
		engine = kvs_engine_get("rbtree");
		return dispatch_set(engine, command->key, command->value, response);
	case KVS_CMD_RGET:
		engine = kvs_engine_get("rbtree");
		return dispatch_get(engine, command->key, response);
	case KVS_CMD_RDEL:
		engine = kvs_engine_get("rbtree");
		return dispatch_del(engine, command->key, response);
	case KVS_CMD_RMOD:
		engine = kvs_engine_get("rbtree");
		return dispatch_mod(engine, command->key, command->value, response);
	case KVS_CMD_REXIST:
		engine = kvs_engine_get("rbtree");
		return dispatch_exists(engine, command->key, response);

	case KVS_CMD_HSET:
		engine = kvs_engine_get("hash");
		return dispatch_set(engine, command->key, command->value, response);
	case KVS_CMD_HGET:
		engine = kvs_engine_get("hash");
		return dispatch_get(engine, command->key, response);
	case KVS_CMD_HDEL:
		engine = kvs_engine_get("hash");
		return dispatch_del(engine, command->key, response);
	case KVS_CMD_HMOD:
		engine = kvs_engine_get("hash");
		return dispatch_mod(engine, command->key, command->value, response);
	case KVS_CMD_HEXIST:
		engine = kvs_engine_get("hash");
		return dispatch_exists(engine, command->key, response);

	case SKVS_CMD_SET:
		engine = kvs_engine_get("skiplist");
		return dispatch_set(engine, command->key, command->value, response);
	case SKVS_CMD_GET:
		engine = kvs_engine_get("skiplist");
		return dispatch_get(engine, command->key, response);
	case SKVS_CMD_DEL:
		engine = kvs_engine_get("skiplist");
		return dispatch_del(engine, command->key, response);
	case SKVS_CMD_MOD:
		engine = kvs_engine_get("skiplist");
		return dispatch_mod(engine, command->key, command->value, response);
	case SKVS_CMD_EXIST:
		engine = kvs_engine_get("skiplist");
		return dispatch_exists(engine, command->key, response);

	default:
		return write_error(response);
	}
}
