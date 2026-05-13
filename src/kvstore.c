







#include "kvstore.h"
#include "engine.h"
//#include "snapshot.h"
node_role_t server_role = ROLE_MASTER;
static const kvs_engine_t *g_default_engine = NULL;


#ifndef BUFFER_LENGTH
#define BUFFER_LENGTH KVS_MAX_LINE_LENGTH
#endif






static int kvs_set_default_engine(const char *engine_name) {
    const char *name = engine_name ? engine_name : "array";
    const kvs_engine_t *engine = kvs_engine_get(name);

    if (!engine) {
        fprintf(stderr, "invalid engine: %s\n", name);
        fprintf(stderr, "supported engines: array, rbtree, hash, skiplist\n");
        return -1;
    }

    g_default_engine = engine;
    return 0;
}

static const kvs_engine_t *kvs_get_default_engine(void) {
    if (!g_default_engine) {
        kvs_set_default_engine("array");
    }

    return g_default_engine;
}
//wal-start

#define WAL_FILENAME "wal.log"
#define WAL_EABLE 1
static int replay_cb(const char *msg) {
    size_t len = strlen(msg);
    char *buf = (char *)malloc(len + 1);
    if (!buf) {
        return -1;
    }
    memcpy(buf, msg, len + 1);
    char resp[1024] = {0};
    int ret = kvs_protocol_wal(buf, (int)len, resp);
    free(buf);
    return ret;
}







//wal-end

#if ENABLE_ARRAY
extern kvs_array_t global_array;
#endif

#if ENABLE_RBTREE
extern kvs_rbtree_t global_rbtree;
#endif

#if ENABLE_HASH
extern kvs_hash_t global_hash;
#endif

#if ENABLE_SKIPTABLE
extern kvs_skiplist_t global_skiplist;
#endif


//snapshot-start

int kvs_foreach(kvs_foreach_cb cb, void *ud) {
//success=0
#if ENABLE_ARRAY
	if(array_foreach(&global_array, cb, ud)){
		return -1;
	}
#endif
#if ENABLE_RBTREE
	if(rbtree_foreach(&global_rbtree, cb, ud)){
		return -1;
	}
#endif
#if ENABLE_HASH
	if(hash_foreach(&global_hash, cb, ud)){
		return -1;
	}
#endif
#if ENABLE_SKIPTABLE
	if(skiplist_foreach(&global_skiplist, cb, ud)){
		return -1;
	}
#endif
return 0;
}

int kvs_reset_all_state(void) {
#if ENABLE_ARRAY
	kvs_array_destory(&global_array);
	memset(&global_array, 0, sizeof(kvs_array_t));
	if (kvs_array_create(&global_array) != 0) return -1;
#endif
#if ENABLE_RBTREE
	kvs_rbtree_destory(&global_rbtree);
	memset(&global_rbtree, 0, sizeof(kvs_rbtree_t));
	if (kvs_rbtree_create(&global_rbtree) != 0) return -1;
#endif
#if ENABLE_HASH
	kvs_hash_destory(&global_hash);
	memset(&global_hash, 0, sizeof(kvs_hash_t));
	if (kvs_hash_create(&global_hash) != 0) return -1;
#endif
#if ENABLE_SKIPTABLE
	kvs_skiplist_destroy(&global_skiplist);
	memset(&global_skiplist, 0, sizeof(kvs_skiplist_t));
	if (kvs_skiplist_create(&global_skiplist) != 0) return -1;
#endif
	return 0;
}

//snapshot-end

const char *command[] = {
	"SET", "GET", "DEL", "MOD", "EXIST",
	"RSET", "RGET", "RDEL", "RMOD", "REXIST",
	"HSET", "HGET", "HDEL", "HMOD", "HEXIST",
	"SSET", "SGET", "SDEL", "SMOD", "SEXIST"
};

enum {
	KVS_CMD_START = 0,
	// array
	KVS_CMD_SET = KVS_CMD_START,
	KVS_CMD_GET,
	KVS_CMD_DEL,
	KVS_CMD_MOD,
	KVS_CMD_EXIST,
	// rbtree
	KVS_CMD_RSET,
	KVS_CMD_RGET,
	KVS_CMD_RDEL,
	KVS_CMD_RMOD,
	KVS_CMD_REXIST,
	// hash
	KVS_CMD_HSET,
	KVS_CMD_HGET,
	KVS_CMD_HDEL,
	KVS_CMD_HMOD,
	KVS_CMD_HEXIST,
	//skiptable
	SKVS_CMD_SET,
	SKVS_CMD_GET,
	SKVS_CMD_DEL,
	SKVS_CMD_MOD,
	SKVS_CMD_EXIST,

	KVS_CMD_COUNT,
};



const char *response[] = {

};


static int cmd_needs_value(int cmd) {
	switch (cmd) {
#if ENABLE_ARRAY
	case KVS_CMD_SET:
	case KVS_CMD_MOD:
		return 1;
#endif
#if ENABLE_RBTREE
	case KVS_CMD_RSET:
	case KVS_CMD_RMOD:
		return 1;
#endif
#if ENABLE_HASH
	case KVS_CMD_HSET:
	case KVS_CMD_HMOD:
		return 1;
#endif
#if ENABLE_SKIPTABLE
	case SKVS_CMD_SET:
	case SKVS_CMD_MOD:
		return 1;
#endif
	default:
		return 0;
	}
}


static int is_number_str(const char *s) {
	if (!s || !*s) return 0;
	while (*s) {
		if (!isdigit((unsigned char)*s)) return 0;
		s++;
	}
	return 1;
}

static int is_length_cmd(const char *cmd) {
	if (!cmd) return 0;
	return strcmp(cmd, "SET") == 0 || strcmp(cmd, "RSET") == 0 ||
		   strcmp(cmd, "HSET") == 0 || strcmp(cmd, "SSET") == 0 ||
		   strcmp(cmd, "MOD") == 0 || strcmp(cmd, "RMOD") == 0 ||
		   strcmp(cmd, "HMOD") == 0 || strcmp(cmd, "SMOD") == 0;
}

static int is_write_cmd_token(const char *cmd) {
	if (!cmd) return 0;
	return strcmp(cmd, "SET") == 0 || strcmp(cmd, "DEL") == 0 ||
		   strcmp(cmd, "MOD") == 0 || strcmp(cmd, "RSET") == 0 ||
		   strcmp(cmd, "RDEL") == 0 || strcmp(cmd, "RMOD") == 0 ||
		   strcmp(cmd, "HSET") == 0 || strcmp(cmd, "HDEL") == 0 ||
		   strcmp(cmd, "HMOD") == 0 || strcmp(cmd, "SSET") == 0 ||
		   strcmp(cmd, "SDEL") == 0 || strcmp(cmd, "SMOD") == 0;
}

static char *join_value_tokens(char **tokens, int count, int start_idx, char *buf, size_t buf_size) {
    if (start_idx >= count || !tokens[start_idx]) return NULL;
    buf[0] = '\0';
    for (int i = start_idx; i < count; i++) {
        if (i != start_idx) strncat(buf, " ", buf_size - strlen(buf) - 1);
        strncat(buf, tokens[i], buf_size - strlen(buf) - 1);
    }
    return buf;
}

static void unescape_value(char *s) {
    if (!s) return;
    char *src = s;
    char *dst = s;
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


int kvs_split_token(char *msg, char *tokens[]) {

	if (msg == NULL || tokens == NULL) return -1;



	int idx = 0;
	char *token = strtok(msg, " \r\n");
	
	while (token != NULL) {
		//printf("idx: %d, %s\n", idx, token);
		
		tokens[idx ++] = token;
		token = strtok(NULL, " \r\n");
	}

	return idx;
}


// SET Key Value
// tokens[0] : SET
// tokens[1] : Key
// tokens[2] : Value
int kvs_filter_protocol(char **tokens, int count, char *response) {

	if (tokens[0] == NULL || count == 0 || response == NULL) return -1;

	int cmd = KVS_CMD_START;
	for (cmd = KVS_CMD_START;cmd < KVS_CMD_COUNT;cmd ++) {
		if (strcmp(tokens[0], command[cmd]) == 0) {
			break;
		} 
	}

	int length = 0;
	int ret = 0;
	char *key = tokens[1];
	char *value = tokens[2];
	char value_buf[BUFFER_LENGTH] = {0};
	const kvs_engine_t *engine = NULL;
	char *result = NULL;
	if (cmd >= KVS_CMD_COUNT) {
		return sprintf(response, "ERROR\r\n");
	}
	if (key == NULL) {
		return sprintf(response, "ERROR\r\n");
	}
	if (cmd_needs_value(cmd)) {
		if (count < 3) {
			return sprintf(response, "ERROR\r\n");
		}
		value = join_value_tokens(tokens, count, 2, value_buf, sizeof(value_buf));
		if (!value) {
			return sprintf(response, "ERROR\r\n");
		}
		unescape_value(value);
	}
	

	switch(cmd) {
#if ENABLE_ARRAY
	case KVS_CMD_SET:
		engine = kvs_get_default_engine();
		if (!engine || !engine->set) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->set(key, value);
		if (ret < 0) {
			length = sprintf(response, "ERROR\r\n");
		} else if (ret == 0) {
			length = sprintf(response, "OK\r\n");
		} else {
			length = sprintf(response, "EXIST\r\n");
		} 
		
		break;
	case KVS_CMD_GET: {
		engine = kvs_get_default_engine();
		if (!engine || !engine->get) { length = sprintf(response, "ERROR\r\n"); break; }
		result = engine->get(key);
		if (result == NULL) {
			length = sprintf(response, "NO EXIST\r\n");
		} else {
			length = sprintf(response, "%s\r\n", result);
		}
		break;
	}
	case KVS_CMD_DEL:
		engine = kvs_get_default_engine();
		if (!engine || !engine->del) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->del(key);
		if (ret < 0) {
			length = sprintf(response, "ERROR\r\n");
 		} else if (ret == 0) {
			length = sprintf(response, "OK\r\n");
		} else {
			length = sprintf(response, "NO EXIST\r\n");
		}
		break;
	case KVS_CMD_MOD:
		engine = kvs_get_default_engine();
		if (!engine || !engine->mod) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->mod(key, value);
		if (ret < 0) {
			length = sprintf(response, "ERROR\r\n");
 		} else if (ret == 0) {
			length = sprintf(response, "OK\r\n");
		} else {
			length = sprintf(response, "NO EXIST\r\n");
		}
		break;
	case KVS_CMD_EXIST:
		engine = kvs_get_default_engine();
		if (!engine || !engine->exists) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->exists(key);
		if (ret == 0) {
			length = sprintf(response, "EXIST\r\n");
		} else {
			length = sprintf(response, "NO EXIST\r\n");
		}
		break;
#endif
	// rbtree
#if ENABLE_RBTREE
	case KVS_CMD_RSET:
		engine = kvs_engine_get("rbtree");
		if (!engine || !engine->set) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->set(key, value);
		if (ret < 0) {
			length = sprintf(response, "ERROR\r\n");
		} else if (ret == 0) {
			length = sprintf(response, "OK\r\n");
		} else {
			length = sprintf(response, "EXIST\r\n");
		} 
		
		break;
	case KVS_CMD_RGET: {
		engine = kvs_engine_get("rbtree");
		if (!engine || !engine->get) { length = sprintf(response, "ERROR\r\n"); break; }
		result = engine->get(key);
		if (result == NULL) {
			length = sprintf(response, "NO EXIST\r\n");
		} else {
			length = sprintf(response, "%s\r\n", result);
		}
		break;
	}
	case KVS_CMD_RDEL:
		engine = kvs_engine_get("rbtree");
		if (!engine || !engine->del) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->del(key);
		if (ret < 0) {
			length = sprintf(response, "ERROR\r\n");
 		} else if (ret == 0) {
			length = sprintf(response, "OK\r\n");
		} else {
			length = sprintf(response, "NO EXIST\r\n");
		}
		break;
	case KVS_CMD_RMOD:
		engine = kvs_engine_get("rbtree");
		if (!engine || !engine->mod) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->mod(key, value);
		if (ret < 0) {
			length = sprintf(response, "ERROR\r\n");
 		} else if (ret == 0) {
			length = sprintf(response, "OK\r\n");
		} else {
			length = sprintf(response, "NO EXIST\r\n");
		}
		break;
	case KVS_CMD_REXIST:
		engine = kvs_engine_get("rbtree");
		if (!engine || !engine->exists) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->exists(key);
		if (ret == 0) {
			length = sprintf(response, "EXIST\r\n");
		} else {
			length = sprintf(response, "NO EXIST\r\n");
		}
		break;
#endif
#if ENABLE_HASH
	case KVS_CMD_HSET:
		engine = kvs_engine_get("hash");
		if (!engine || !engine->set) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->set(key, value);
		if (ret < 0) {
			length = sprintf(response, "ERROR\r\n");
		} else if (ret == 0) {
			length = sprintf(response, "OK\r\n");
		} else {
			length = sprintf(response, "EXIST\r\n");
		} 
		
		break;
	case KVS_CMD_HGET: {
		engine = kvs_engine_get("hash");
		if (!engine || !engine->get) { length = sprintf(response, "ERROR\r\n"); break; }
		result = engine->get(key);
		if (result == NULL) {
			length = sprintf(response, "NO EXIST\r\n");
		} else {
			length = sprintf(response, "%s\r\n", result);
		}
		break;
	}
	case KVS_CMD_HDEL:
		engine = kvs_engine_get("hash");
		if (!engine || !engine->del) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->del(key);
		if (ret < 0) {
			length = sprintf(response, "ERROR\r\n");
 		} else if (ret == 0) {
			length = sprintf(response, "OK\r\n");
		} else {
			length = sprintf(response, "NO EXIST\r\n");
		}
		break;
	case KVS_CMD_HMOD:
		engine = kvs_engine_get("hash");
		if (!engine || !engine->mod) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->mod(key, value);
		if (ret < 0) {
			length = sprintf(response, "ERROR\r\n");
 		} else if (ret == 0) {
			length = sprintf(response, "OK\r\n");
		} else {
			length = sprintf(response, "NO EXIST\r\n");
		}
		break;
	case KVS_CMD_HEXIST:
		engine = kvs_engine_get("hash");
		if (!engine || !engine->exists) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->exists(key);
		if (ret == 0) {
			length = sprintf(response, "EXIST\r\n");
		} else {
			length = sprintf(response, "NO EXIST\r\n");
		}
		break;
#endif
#if ENABLE_SKIPTABLE
	case SKVS_CMD_SET:
		engine = kvs_engine_get("skiplist");
		if (!engine || !engine->set) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->set(key, value);
		if (ret < 0) {
			length = sprintf(response, "ERROR\r\n");
		} else if (ret == 0) {
			length = sprintf(response, "OK\r\n");
		} else {
			length = sprintf(response, "EXIST\r\n");
		} 
		
		break;
	case SKVS_CMD_GET: {
		engine = kvs_engine_get("skiplist");
		if (!engine || !engine->get) { length = sprintf(response, "ERROR\r\n"); break; }
		result = engine->get(key);
		if (result == NULL) {
			length = sprintf(response, "NO EXIST\r\n");
		} else {
			length = sprintf(response, "%s\r\n", result);
		}
		break;
	}
	case SKVS_CMD_DEL:
		engine = kvs_engine_get("skiplist");
		if (!engine || !engine->del) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->del(key);
		if (ret < 0) {
			length = sprintf(response, "ERROR\r\n");
 		} else if (ret == 0) {
			length = sprintf(response, "OK\r\n");
		} else {
			length = sprintf(response, "NO EXIST\r\n");
		}
		break;
	case SKVS_CMD_MOD:
		engine = kvs_engine_get("skiplist");
		if (!engine || !engine->mod) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->mod(key, value);
		if (ret < 0) {
			length = sprintf(response, "ERROR\r\n");
 		} else if (ret == 0) {
			length = sprintf(response, "OK\r\n");
		} else {
			length = sprintf(response, "NO EXIST\r\n");
		}
		break;
	case SKVS_CMD_EXIST:
		engine = kvs_engine_get("skiplist");
		if (!engine || !engine->exists) { length = sprintf(response, "ERROR\r\n"); break; }
		ret = engine->exists(key);
		if (ret == 0) {
			length = sprintf(response, "EXIST\r\n");
		} else {
			length = sprintf(response, "NO EXIST\r\n");
		}
		break;
#endif

	default: 
		length = sprintf(response, "ERROR\r\n");
	}

	return length;
}
/*
 * msg: request message
 * length: length of request message
 * response: need to send
 * @return : length of response
 */

int kvs_protocol(char *msg, int length, char *response) {  //
	
// SET Key Value
// GET Key
// DEL Key
	if (msg == NULL || length <= 0 || response == NULL) return -1;

	response[0] = '\0';
	int resp_len = 0;
	int offset = 0;

	while (offset < length) {
		while (offset < length && (msg[offset] == '\n' || msg[offset] == '\r')) {
			offset++;
		}
		if (offset >= length) break;

		char *nl = memchr(msg + offset, '\n', length - offset);
		int header_len = nl ? (int)(nl - (msg + offset)) : (length - offset);
		if (header_len > 0 && msg[offset + header_len - 1] == '\r') {
			header_len--;
		}
		if (header_len <= 0) {
			if (nl) {
				offset = (int)(nl - msg) + 1;
				continue;
			}
			break;
		}

		char header[BUFFER_LENGTH];
		if (header_len >= BUFFER_LENGTH) header_len = BUFFER_LENGTH - 1;
		memcpy(header, msg + offset, header_len);
		header[header_len] = '\0';

		char header_copy[BUFFER_LENGTH];
		memcpy(header_copy, header, header_len + 1);
		char *cmd = strtok(header_copy, " ");
		char *key = strtok(NULL, " ");
		char *len_str = strtok(NULL, " ");
		char *extra = strtok(NULL, " ");

		char local_resp[BUFFER_LENGTH] = {0};
		int one_len = 0;

		if (nl && cmd && key && len_str && !extra && is_number_str(len_str) && is_length_cmd(cmd)) {
			int vlen = atoi(len_str);
			int value_start = (int)(nl - msg) + 1;
			if (value_start + vlen > length) break;

			one_len = kvs_protocol_len(cmd, key, msg + value_start, vlen, local_resp);

			offset = value_start + vlen;
			while (offset < length && (msg[offset] == '\n' || msg[offset] == '\r')) {
				offset++;
			}
		} else {
			char *tokens[KVS_MAX_TOKENS] = {0};
			int count = kvs_split_token(header, tokens);
			if (count == -1) return -1;

			if (count > 0 && is_write_cmd_token(tokens[0])) {
				int ret1 = wal_append(header);
				if (ret1 != 0) {
					printf("wal_append have problems!");
					return -1;
				}
			}

			one_len = kvs_filter_protocol(tokens, count, local_resp);

			if (nl) {
				offset = (int)(nl - msg) + 1;
			} else {
				offset = length;
			}
		}

		if (one_len > 0) {
			if (resp_len > 0 && resp_len + 1 < BUFFER_LENGTH) {
				response[resp_len++] = '|';
			}
			int copy_len = one_len;
			if (resp_len + copy_len >= BUFFER_LENGTH) {
				copy_len = BUFFER_LENGTH - resp_len - 1;
			}
			if (copy_len > 0) {
				memcpy(response + resp_len, local_resp, copy_len);
				resp_len += copy_len;
				response[resp_len] = '\0';
			}
		}
	}

	return resp_len;
}
/*
 * msg: request message
 * length: length of request message
 * response: need to send
 * @return : length of response
 */

int kvs_protocol_wal(char *msg, int length, char *response) {  //
	
// SET Key Value
// GET Key
// DEL Key
	if (msg == NULL || length <= 0 || response == NULL) return -1;

	//printf("recv %d : %s\n", length, msg);

	char *tokens[KVS_MAX_TOKENS] = {0};

	int count = kvs_split_token(msg, tokens);
	if (count == -1) return -1;

	//memcpy(response, msg, length);

	int ret=kvs_filter_protocol(tokens, count, response);
	return ret;
}
int kvs_protocol_len(const char *cmd, const char *key, const char *value, int vlen, char *response) {
    if (!cmd || !key || !value || !response || vlen < 0) return -1;
    char *tmp = (char *)malloc((size_t)vlen + 1);
    if (!tmp) return -1;
    memcpy(tmp, value, (size_t)vlen);
    tmp[vlen] = '\0';

    size_t esc_size = (size_t)vlen * 2 + 1;
    char *esc = (char *)malloc(esc_size);
    if (!esc) {
        free(tmp);
        return -1;
    }
    escape_value(tmp, esc, esc_size);

    size_t line_size = strlen(cmd) + strlen(key) + strlen(esc) + 4;
    char *line = (char *)malloc(line_size);
    if (!line) {
        free(tmp);
        free(esc);
        return -1;
    }
    snprintf(line, line_size, "%s %s %s", cmd, key, esc);

    if (is_write_cmd_token(cmd)) {
        wal_append(line);
    }
    int ret = kvs_protocol_wal(line, (int)strlen(line), response);

    free(tmp);
    free(esc);
    free(line);
    return ret;
}



int init_kvengine(void) {
	kvs_alloc_stat_reset();

#if ENABLE_ARRAY
	memset(&global_array, 0, sizeof(kvs_array_t));
	kvs_array_create(&global_array);
#endif

#if ENABLE_RBTREE
	memset(&global_rbtree, 0, sizeof(kvs_rbtree_t));
	kvs_rbtree_create(&global_rbtree);
#endif

#if ENABLE_HASH
	memset(&global_hash, 0, sizeof(kvs_hash_t));
	kvs_hash_create(&global_hash);
#endif
#if ENABLE_SKIPTABLE
	memset(&global_skiplist, 0, sizeof(kvs_skiplist_t));
	kvs_skiplist_create(&global_skiplist);
#endif
	return 0;
}

void dest_kvengine(void) {
#if ENABLE_ARRAY
	kvs_array_destory(&global_array);
#endif
#if ENABLE_RBTREE
	kvs_rbtree_destory(&global_rbtree);
#endif
#if ENABLE_HASH
	kvs_hash_destory(&global_hash);
#endif

#if ENABLE_SKIPTABLE
	kvs_skiplist_destroy(&global_skiplist);
#endif
#if ENABLE_RBTREE && USE_RBTREE_NODE_POOL

	kvs_rbtree_pool_destroy();
#endif

}

void signal_handler(int sig) {
    (void)sig;
    printf("\n[Signal] Caught SIGINT, saving snapshot...\n");
	
    snapshot_save("snapshot.db");
    printf("[Signal] Snapshot saved. Exiting.\n");
    fflush(stdout);
	dest_kvengine(); 
	kvs_alloc_stat_dump();
    exit(0);
}

static void print_usage(const char *prog) {
	printf("Usage:\n");
	printf("  %s <port> [engine]\n", prog);
	printf("  %s <port> master [engine]\n", prog);
	printf("  %s <master_ip> <master_port> slave [engine]\n", prog);
	printf("Engines: array, rbtree, hash, skiplist\n");
}
static int parse_server_args(int argc, char *argv[], int *port, char **ip, char **engine_name) {
	if (!port || !ip || !engine_name) return -1;

	*port = 0;
	*ip = NULL;
	*engine_name = NULL;

	if (argc == 2) {
		server_role = ROLE_MASTER;
		*port = atoi(argv[1]);
		return (*port > 0) ? 0 : -1;
	}

	if (argc == 3) {
		server_role = ROLE_MASTER;
		*port = atoi(argv[1]);
		if (strcmp(argv[2], "master") != 0) {
			*engine_name = argv[2];
		}
		return (*port > 0) ? 0 : -1;
	}

	if (argc == 4) {
		if (strcmp(argv[2], "master") == 0) {
			server_role = ROLE_MASTER;
			*port = atoi(argv[1]);
			*engine_name = argv[3];
			return (*port > 0) ? 0 : -1;
		}
		if (strcmp(argv[3], "slave") != 0) {
			return -1;
		}
		server_role = ROLE_SLAVE;
		*ip = argv[1];
		*port = atoi(argv[2]);
		return (*port > 0) ? 0 : -1;
	}

	if (argc == 5) {
		if (strcmp(argv[3], "slave") != 0) {
			return -1;
		}
		server_role = ROLE_SLAVE;
		*ip = argv[1];
		*port = atoi(argv[2]);
		*engine_name = argv[4];
		return (*port > 0) ? 0 : -1;
	}

	return -1;
}
//./kvstore 2000 master
//./kvstore 192.168.9.128 2000 slave
int main(int argc, char *argv[]) {
	signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
	int port = 0;
	char *ip = NULL;
	char *engine_name = NULL;
	if (parse_server_args(argc, argv, &port, &ip, &engine_name) != 0) {
		print_usage(argv[0]);
		return 1;
	}

	printf("role: %s\n", server_role == ROLE_MASTER ? "master" : "slave");
	printf("port: %d\n", port);
	if (ip) {
		printf("master_ip: %s\n", ip);
	}
	if (kvs_set_default_engine(engine_name) != 0) {
		print_usage(argv[0]);
		return 1;
	}
	printf("default engine: %s\n", g_default_engine->name);
#if ENABLE_RBTREE && USE_RBTREE_NODE_POOL
		kvs_rbtree_pool_init(1024);
		kvs_rbtree_pool_enable(1);
#endif

	init_kvengine();

	printf("Loading snapshot...\n");
	snapshot_load("snapshot.db");
	printf("Loading snapshot success\n");

	printf("Replaying WAL...\n");
	wal_init("wal.log");
	wal_replay(replay_cb);
	printf("WAL replay success\n");
	
	
#if (NETWORK_SELECT == NETWORK_REACTOR)
		//reactor_start(port, kvs_protocol); 
		if (server_role == ROLE_MASTER) {
				printf("reactor_start_master start...\n");
    			reactor_start_master(port, kvs_protocol);

			} else if (server_role == ROLE_SLAVE) {

    			int masterfd = start_slave(ip,port);

   				reactor_start_slave(masterfd, kvs_protocol);
		}

#elif (NETWORK_SELECT == NETWORK_PROACTOR)
		if (server_role == ROLE_MASTER) {
			proactor_start_master(port, kvs_protocol);
		} else {
			proactor_start_slave(ip, port, kvs_protocol);
		}
#elif (NETWORK_SELECT == NETWORK_NTYCO)
		if (server_role == ROLE_MASTER) {
			ntyco_start_master(port, kvs_protocol);
		} else {
			ntyco_start_slave(ip, port, kvs_protocol);
		}
#endif
	
}

