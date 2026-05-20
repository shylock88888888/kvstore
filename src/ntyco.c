#include "nty_coroutine.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "server.h"
#include "engine.h"
#include "kvstore.h"
#include "session.h"
#include "error.h"

/*
 * NtyCo 后端用协程表达阻塞式读写流程。业务命令仍统一进入 session，
 * 与 Reactor/Proactor 共享协议解析、复制和持久化路径。
 */

typedef struct nty_conn_s {
	int fd;
	conn_type_t type;
	char rbuffer[BUFFER_LENGTH];
	int rlength;
	char wbuffer[BUFFER_LENGTH];
	int wlength;
} nty_conn_t;

typedef struct slave_args_s {
	char ip[64];
	unsigned short port;
} slave_args_t;

static msg_handler kvs_handler;
static int g_slave_fd = -1;

static int send_all(int fd, const char *buf, size_t len) {
	size_t sent = 0;

	while (sent < len) {
		int ret = send(fd, buf + sent, (int)(len - sent), 0);
		if (ret < 0) {
			if (errno == EINTR) {
				continue;
			}
			return -1;
		}
		if (ret == 0) {
			return -1;
		}
		sent += (size_t)ret;
	}

	return 0;
}

static int replicate_to_slave_buf(const char *data, int len, int add_newline) {
	if (g_slave_fd < 0 || !data || len <= 0) return 0;
	if (send_all(g_slave_fd, data, (size_t)len) != 0) {
		return -1;
	}
	if (add_newline) {
		return send_all(g_slave_fd, "\n", 1);
	}
	return 0;
}

static int sync_slave_full(int slavefd) {
	int dupfd = -1;
	FILE *fp = NULL;
	int ret = -1;

	/*
	 * 全量同步协议和其他网络后端保持一致：RESETALL 后发送 engine dump。
	 */
	if (send_all(slavefd, "RESETALL\r\n", 10) != 0) {
		return -1;
	}

	dupfd = dup(slavefd);
	if (dupfd < 0) {
		return -1;
	}

	fp = fdopen(dupfd, "w");
	if (!fp) {
		close(dupfd);
		return -1;
	}

	if (kvs_engine_dump_all(fp) == 0 && fflush(fp) == 0) {
		ret = 0;
	}

	fclose(fp);
	return ret;
}

static int ntyco_kvs_request(nty_conn_t *c) {
	int send_response = 1;
	kvs_session_t session;

	if (server_role == ROLE_SLAVE && c->type == CONN_SLAVE) {
		send_response = 0;
	}

	if (server_role == ROLE_MASTER && c->type == CONN_CLIENT) {
		/*
		 * slave 通过普通 TCP 连接完成身份声明，master 注册 fd 后执行全量同步。
		 */
		if (c->rlength >= 12 && memcmp(c->rbuffer, "I am slave\r\n", 12) == 0) {
			c->type = CONN_SLAVE;
			g_slave_fd = c->fd;
			kvs_log_info("ntyco", "master 已注册 slave fd=%d", c->fd);
			if (send_all(c->fd, "I am master\r\n", 13) != 0) {
				g_slave_fd = -1;
				return -1;
			}
			if (sync_slave_full(c->fd) != 0) {
				kvs_log_error("ntyco", "full sync 失败，slave fd=%d", c->fd);
				g_slave_fd = -1;
				return -1;
			}

			if (c->rlength > 12) {
				memmove(c->rbuffer, c->rbuffer + 12, c->rlength - 12);
			}
			c->rlength -= 12;
			c->wlength = 0;
			return 0;
		}
	} else if (server_role == ROLE_SLAVE && c->type == CONN_SLAVE) {
		if (c->rlength >= 11 && memcmp(c->rbuffer, "I am master", 11) == 0) {
			char *nl = memchr(c->rbuffer, '\n', c->rlength);
			int consumed = nl ? (int)(nl - c->rbuffer + 1) : c->rlength;
			int remain = c->rlength - consumed;
			if (remain > 0) {
				memmove(c->rbuffer, c->rbuffer + consumed, remain);
			}
			c->rlength = remain;
		}
	}

	/*
	 * 协程后端不直接解析命令，统一委托 session，避免三套网络后端出现协议差异。
	 */
	session.rbuffer = c->rbuffer;
	session.rlength = &c->rlength;
	session.wbuffer = c->wbuffer;
	session.wlength = &c->wlength;
	session.send_response = send_response;
	session.replicate_writes = (server_role == ROLE_MASTER && c->type == CONN_CLIENT);
	session.source = send_response ? REQUEST_FROM_CLIENT : REQUEST_FROM_REPLICATION;
	session.handler = kvs_handler;
	session.replicate = replicate_to_slave_buf;

	return kvs_session_process(&session);
}

static void free_conn(nty_conn_t *c) {
	if (!c) return;
	if (server_role == ROLE_MASTER && c->fd == g_slave_fd) {
		g_slave_fd = -1;
		kvs_log_warn("ntyco", "slave 已断开");
	}
	close(c->fd);
	free(c);
}

static void server_reader(void *arg) {
	nty_conn_t *c = (nty_conn_t *)arg;

	while (1) {
		/*
		 * rbuffer 已满仍没有完整命令时，继续读取会覆盖未处理数据，只能关闭连接。
		 */
		if (c->rlength >= BUFFER_LENGTH) {
			free_conn(c);
			return;
		}

		int ret = recv(c->fd, c->rbuffer + c->rlength, BUFFER_LENGTH - c->rlength, 0);
		if (ret <= 0) {
			if (server_role == ROLE_SLAVE && c->type == CONN_SLAVE) {
				kvs_log_error("ntyco", "master 已断开，slave 退出");
				free_conn(c);
				exit(1);
			}
			free_conn(c);
			return;
		}

		c->rlength += ret;
		ret = ntyco_kvs_request(c);
		if (ret < 0) {
			free_conn(c);
			return;
		}
		if (c->wlength > 0) {
			if (send_all(c->fd, c->wbuffer, (size_t)c->wlength) != 0) {
				free_conn(c);
				return;
			}
			c->wlength = 0;
		}
	}
}

static void server(void *arg) {
	unsigned short port = *(unsigned short *)arg;
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in local;

	free(arg);
	if (fd < 0) {
		kvs_log_error("ntyco", "socket 失败: %s", strerror(errno));
		return;
	}

	memset(&local, 0, sizeof(local));
	local.sin_family = AF_INET;
	local.sin_port = htons(port);
	local.sin_addr.s_addr = INADDR_ANY;

	if (bind(fd, (struct sockaddr*)&local, sizeof(local)) < 0) {
		kvs_log_error("ntyco", "bind 失败: %s", strerror(errno));
		close(fd);
		return;
	}
	if (listen(fd, 20) < 0) {
		kvs_log_error("ntyco", "listen 失败: %s", strerror(errno));
		close(fd);
		return;
	}
	kvs_log_info("ntyco", "listen port: %d", port);

	while (1) {
		struct sockaddr_in remote;
		socklen_t len = sizeof(remote);
		int cli_fd = accept(fd, (struct sockaddr*)&remote, &len);
		nty_coroutine *read_co = NULL;
		nty_conn_t *c = NULL;

		if (cli_fd < 0) {
			continue;
		}

		c = (nty_conn_t *)calloc(1, sizeof(nty_conn_t));
		if (!c) {
			close(cli_fd);
			continue;
		}
		c->fd = cli_fd;
		c->type = CONN_CLIENT;
		nty_coroutine_create(&read_co, server_reader, c);
	}
}

static void slave_worker(void *arg) {
	slave_args_t *cfg = (slave_args_t *)arg;
	struct sockaddr_in addr;
	nty_conn_t *c = NULL;
	nty_coroutine *read_co = NULL;
	int fd = socket(AF_INET, SOCK_STREAM, 0);

	if (fd < 0) {
		kvs_log_error("ntyco", "slave socket 失败: %s", strerror(errno));
		free(cfg);
		return;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(cfg->port);
	if (inet_pton(AF_INET, cfg->ip, &addr.sin_addr) <= 0) {
		kvs_log_error("ntyco", "inet_pton 失败: %s", strerror(errno));
		close(fd);
		free(cfg);
		return;
	}
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		kvs_log_error("ntyco", "slave connect 失败: %s", strerror(errno));
		close(fd);
		free(cfg);
		return;
	}

	c = (nty_conn_t *)calloc(1, sizeof(nty_conn_t));
	if (!c) {
		close(fd);
		free(cfg);
		return;
	}

	c->fd = fd;
	c->type = CONN_SLAVE;
	if (send_all(fd, "I am slave\r\n", 12) != 0) {
		free(c);
		close(fd);
		free(cfg);
		return;
	}

	free(cfg);
	nty_coroutine_create(&read_co, server_reader, c);
}

int ntyco_start_master(unsigned short port, msg_handler handler) {
	nty_coroutine *co = NULL;
	unsigned short *port_arg = (unsigned short *)malloc(sizeof(unsigned short));

	kvs_handler = handler;
	if (!port_arg) {
		return -1;
	}
	*port_arg = port;
	nty_coroutine_create(&co, server, port_arg);
	nty_schedule_run();
	return 0;
}

int ntyco_start_slave(const char *master_ip, unsigned short master_port, msg_handler handler) {
	nty_coroutine *co = NULL;
	slave_args_t *cfg = (slave_args_t *)calloc(1, sizeof(slave_args_t));

	if (!cfg) {
		return -1;
	}

	kvs_handler = handler;
	strncpy(cfg->ip, master_ip, sizeof(cfg->ip) - 1);
	cfg->port = master_port;

	nty_coroutine_create(&co, slave_worker, cfg);
	nty_schedule_run();
	return 0;
}
