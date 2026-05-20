







#include "kvstore.h"
#include "engine.h"
#include "protocol.h"
#include "dispatcher.h"
#include "error.h"

/*
 * kvstore.c 是进程启动和核心协议入口：
 * 初始化 engine、加载 Snapshot、回放 WAL，并按编译参数选择 Reactor/Proactor/NtyCo
 * 网络后端。网络后端只拿到 kvs_protocol 这个统一入口。
 */

node_role_t server_role = ROLE_MASTER;
static const kvs_engine_t *g_default_engine = NULL;


#ifndef BUFFER_LENGTH
#define BUFFER_LENGTH KVS_MAX_LINE_LENGTH
#endif






static int kvs_set_default_engine(const char *engine_name) {
    const char *name = engine_name ? engine_name : "array";
    const kvs_engine_t *engine = kvs_engine_get(name);

    if (!engine) {
        kvs_log_error("main", "无效 engine: %s", name);
        kvs_log_error("main", "支持的 engine: array, rbtree, hash, skiplist");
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
    /*
     * WAL 回放走 protocol/dispatcher，不直接调用具体 engine，保证恢复语义和
     * 客户端写入语义一致。
     */
    int ret = kvs_protocol_wal(buf, (int)len, resp);
    free(buf);
    if (ret <= 0 || kvs_resp_is_error(resp)) {
        return -1;
    }
    return 0;
}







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


int kvs_foreach(kvs_foreach_cb cb, void *ud) {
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
/*
 * RESETALL 用于复制全量同步前清空 slave 状态。这里重新创建所有 engine，
 * 保证后续 master dump 记录应用到干净状态上。
 */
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

static int kvs_execute_command(command_t *command, char *response, request_source_t source) {
	return kvs_dispatch_command_from(command, kvs_get_default_engine(), response, BUFFER_LENGTH, source);
}

int kvs_filter_protocol(command_t *command, char *response) {
	return kvs_execute_command(command, response, REQUEST_FROM_CLIENT);
}
int kvs_protocol(char *msg, int length, char *response) {
	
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

		char local_resp[BUFFER_LENGTH] = {0};
		int one_len = 0;
		char header_copy[BUFFER_LENGTH];
		command_t length_command;
		int vlen = 0;
		int is_length_command = 0;

		memcpy(header_copy, header, header_len + 1);
		is_length_command = protocol_parse_length_header(header_copy, &length_command, &vlen);
		if (is_length_command == -1) return -1;

		if (nl && is_length_command) {
			int value_start = (int)(nl - msg) + 1;
			/*
			 * length-style 命令必须等 value 全部到齐才执行；否则 value 中的换行
			 * 或二进制内容会被误拆成多条普通命令。
			 */
			if (value_start + vlen > length) break;

			one_len = kvs_protocol_len(length_command.name, length_command.key, msg + value_start, vlen, local_resp);

			offset = value_start + vlen;
			while (offset < length && (msg[offset] == '\n' || msg[offset] == '\r')) {
				offset++;
			}
		} else {
			command_t command;
			char wal_line[BUFFER_LENGTH];
			memcpy(wal_line, header, header_len + 1);
			int parse_ret = protocol_parse_command(header, &command);
			if (parse_ret == -1) return -1;

			one_len = kvs_execute_command(&command, local_resp, REQUEST_FROM_CLIENT);
			/*
			 * 只有客户端来源的成功写命令写 WAL。读命令、非法命令以及回放来源
			 * 都不能再次写 WAL，避免日志膨胀或恢复循环。
			 */
			if (command.token_count > 0 &&
			    protocol_command_is_write(command.type) &&
			    kvs_resp_is_ok(local_resp, one_len)) {
				int ret1 = wal_append(wal_line);
				if (ret1 != 0) {
					kvs_log_error("wal", "WAL 写入失败");
					return -1;
				}
			}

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
static int kvs_protocol_apply(char *msg, int length, char *response, request_source_t source) {
	
	if (msg == NULL || length <= 0 || response == NULL) return -1;

	command_t command;
	int parse_ret = protocol_parse_command(msg, &command);
	if (parse_ret == -1) return -1;

	int ret=kvs_execute_command(&command, response, source);
	return ret;
}

int kvs_protocol_wal(char *msg, int length, char *response) {
	return kvs_protocol_apply(msg, length, response, REQUEST_FROM_WAL);
}

int kvs_protocol_snapshot(char *msg, int length, char *response) {
	return kvs_protocol_apply(msg, length, response, REQUEST_FROM_SNAPSHOT);
}

int kvs_protocol_replication(char *msg, int length, char *response) {
	return kvs_protocol_apply(msg, length, response, REQUEST_FROM_REPLICATION);
}

int kvs_protocol_len_from(const char *cmd, const char *key, const char *value, int vlen, char *response, request_source_t source) {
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
    /*
     * length-style value 在真正执行前转换回普通命令形式；写 WAL 时保存转义后
     * 的单行命令，回放时由 protocol_parse_command 还原。
     */
    protocol_escape_value(tmp, esc, esc_size);

    size_t line_size = strlen(cmd) + strlen(key) + strlen(esc) + 4;
    char *line = (char *)malloc(line_size);
    if (!line) {
        free(tmp);
        free(esc);
        return -1;
    }
    snprintf(line, line_size, "%s %s %s", cmd, key, esc);

    int ret = kvs_protocol_apply(line, (int)strlen(line), response, source);
    if (source == REQUEST_FROM_CLIENT &&
        protocol_command_is_write(protocol_command_type(cmd)) &&
        kvs_resp_is_ok(response, ret)) {
        if (wal_append(line) != 0) {
            kvs_log_error("wal", "WAL 写入失败");
            free(tmp);
            free(esc);
            free(line);
            return -1;
        }
    }

    free(tmp);
    free(esc);
    free(line);
    return ret;
}

int kvs_protocol_len(const char *cmd, const char *key, const char *value, int vlen, char *response) {
	return kvs_protocol_len_from(cmd, key, value, vlen, response, REQUEST_FROM_CLIENT);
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
    kvs_log_info("signal", "收到退出信号，正在保存 Snapshot...");
	
    snapshot_save("snapshot.db");
    kvs_log_info("signal", "Snapshot 已保存，服务退出。");
    fflush(stdout);
	dest_kvengine(); 
	kvs_alloc_stat_dump();
    exit(0);
}

static void print_usage(const char *prog) {
	printf("用法：\n");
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

	kvs_log_info("main", "角色: %s", server_role == ROLE_MASTER ? "master" : "slave");
	kvs_log_info("main", "端口: %d", port);
	if (ip) {
		kvs_log_info("main", "master_ip: %s", ip);
	}
	if (kvs_set_default_engine(engine_name) != 0) {
		print_usage(argv[0]);
		return 1;
	}
	kvs_log_info("main", "默认 engine: %s", g_default_engine->name);
#if ENABLE_RBTREE && USE_RBTREE_NODE_POOL
		kvs_rbtree_pool_init(1024);
		kvs_rbtree_pool_enable(1);
#endif

	init_kvengine();

	kvs_log_info("snapshot", "正在加载 Snapshot...");
	/*
	 * 启动恢复顺序固定为 Snapshot -> WAL。Snapshot 提供基线状态，WAL 追加
	 * 最近一次快照后的成功写命令。
	 */
	snapshot_load("snapshot.db");
	kvs_log_info("snapshot", "Snapshot 加载完成");

	kvs_log_info("wal", "正在回放 WAL...");
	wal_init("wal.log");
	int wal_replay_ret = wal_replay(replay_cb);
	if (wal_replay_ret < 0) {
		kvs_log_error("wal", "WAL 回放失败");
		return 1;
	}
	if (wal_replay_ret > 0) {
		kvs_log_warn("wal", "WAL 回放完成，存在已跳过的坏记录");
	} else {
		kvs_log_info("wal", "WAL 回放成功");
	}
	
	
#if (NETWORK_SELECT == NETWORK_REACTOR)
	/*
	 * 三种网络后端共享同一个 kvs_protocol 入口，保持协议和存储行为一致。
	 */
		if (server_role == ROLE_MASTER) {
				kvs_log_info("reactor", "启动 Reactor master...");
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

