#include "nty_coroutine.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <ctype.h>

#include "server.h"
#include "kvstore.h"

typedef struct nty_conn_s {
	int fd;
	conn_type_t type;
	char rbuffer[BUFFER_LENGTH];
	int rlength;
	char wbuffer[BUFFER_LENGTH];
	int wlength;
} nty_conn_t;

typedef struct sync_ctx_s {
	int fd;
	int failed;
} sync_ctx_t;

typedef struct slave_args_s {
	char ip[64];
	unsigned short port;
} slave_args_t;

static msg_handler kvs_handler;
static int g_slave_fd = -1;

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

static int is_write_cmd(const char *buf, int len) {
	if (len < 3) return 0;
	if (!memcmp(buf, "SET", 3)) return 1;
	if (!memcmp(buf, "DEL", 3)) return 1;
	if (!memcmp(buf, "MOD", 3)) return 1;
	if (!memcmp(buf, "RSET", 4)) return 1;
	if (!memcmp(buf, "RDEL", 4)) return 1;
	if (!memcmp(buf, "RMOD", 4)) return 1;
	if (!memcmp(buf, "HSET", 4)) return 1;
	if (!memcmp(buf, "HDEL", 4)) return 1;
	if (!memcmp(buf, "HMOD", 4)) return 1;
	if (!memcmp(buf, "SSET", 4)) return 1;
	if (!memcmp(buf, "SDEL", 4)) return 1;
	if (!memcmp(buf, "SMOD", 4)) return 1;
	return 0;
}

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

static int sync_slave_cb(const char *cmd, const char *key, const char *value, void *ud) {
	sync_ctx_t *ctx = (sync_ctx_t *)ud;
	size_t vlen = 0;
	int header_len = 0;
	char header[256];

	if (!ctx || ctx->failed || !cmd || !key || !value) {
		return -1;
	}

	vlen = strlen(value);
	header_len = snprintf(header, sizeof(header), "%s %s %zu\r\n", cmd, key, vlen);
	if (header_len <= 0 || (size_t)header_len >= sizeof(header)) {
		ctx->failed = 1;
		return -1;
	}

	if (send_all(ctx->fd, header, (size_t)header_len) != 0) {
		ctx->failed = 1;
		return -1;
	}
	if (vlen > 0 && send_all(ctx->fd, value, vlen) != 0) {
		ctx->failed = 1;
		return -1;
	}
	if (send_all(ctx->fd, "\r\n", 2) != 0) {
		ctx->failed = 1;
		return -1;
	}

	return 0;
}

static int sync_slave_full(int slavefd) {
	sync_ctx_t ctx;

	ctx.fd = slavefd;
	ctx.failed = 0;

	if (send_all(slavefd, "RESETALL\r\n", 10) != 0) {
		return -1;
	}

	if (kvs_foreach(sync_slave_cb, &ctx) != 0) {
		return -1;
	}

	return ctx.failed ? -1 : 0;
}

static int ntyco_kvs_request(nty_conn_t *c) {
	int offset = 0;
	int resp_len = 0;
	int send_response = 1;

	if (server_role == ROLE_SLAVE && c->type == CONN_SLAVE) {
		send_response = 0;
	}

	if (server_role == ROLE_MASTER && c->type == CONN_CLIENT) {
		if (c->rlength >= 12 && memcmp(c->rbuffer, "I am slave\r\n", 12) == 0) {
			c->type = CONN_SLAVE;
			g_slave_fd = c->fd;
			printf("[MASTER] slave registered fd=%d\n", c->fd);
			if (send_all(c->fd, "I am master\r\n", 13) != 0) {
				g_slave_fd = -1;
				return -1;
			}
			if (sync_slave_full(c->fd) != 0) {
				printf("[MASTER] full sync failed for slave fd=%d\n", c->fd);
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

	while (offset < c->rlength) {
		char *nl = NULL;
		int header_len = 0;
		char header[BUFFER_LENGTH];
		char header_copy[BUFFER_LENGTH];
		char *cmd = NULL;
		char *key = NULL;
		char *len_str = NULL;
		char *extra = NULL;

		while (offset < c->rlength && (c->rbuffer[offset] == '\n' || c->rbuffer[offset] == '\r')) {
			offset++;
		}
		if (offset >= c->rlength) break;

		nl = memchr(c->rbuffer + offset, '\n', c->rlength - offset);
		if (!nl) break;

		header_len = (int)(nl - (c->rbuffer + offset));
		if (header_len > 0 && c->rbuffer[offset + header_len - 1] == '\r') {
			header_len--;
		}
		if (header_len <= 0) {
			offset = (int)(nl - c->rbuffer) + 1;
			continue;
		}

		if (header_len >= BUFFER_LENGTH) {
			header_len = BUFFER_LENGTH - 1;
		}
		memcpy(header, c->rbuffer + offset, header_len);
		header[header_len] = '\0';

		if (!send_response && strcmp(header, "RESETALL") == 0) {
			if (kvs_reset_all_state() != 0) {
				return -1;
			}
			offset = (int)(nl - c->rbuffer) + 1;
			continue;
		}

		memcpy(header_copy, header, header_len + 1);
		cmd = strtok(header_copy, " ");
		key = strtok(NULL, " ");
		len_str = strtok(NULL, " ");
		extra = strtok(NULL, " ");

		if (cmd && key && len_str && !extra && is_number_str(len_str) && is_length_cmd(cmd)) {
			int vlen = atoi(len_str);
			int value_start = (int)(nl - c->rbuffer) + 1;
			char *value = NULL;

			if (value_start + vlen > c->rlength) {
				break;
			}

			if (server_role == ROLE_MASTER && c->type == CONN_CLIENT && is_write_cmd(header, header_len)) {
				int raw_len = value_start + vlen - offset;
				replicate_to_slave_buf(c->rbuffer + offset, raw_len, 0);
			}

			value = (char *)malloc((size_t)vlen + 1);
			if (!value) return -1;
			memcpy(value, c->rbuffer + value_start, (size_t)vlen);
			value[vlen] = '\0';

			if (send_response) {
				char local_resp[BUFFER_LENGTH] = {0};
				int one_len = kvs_protocol_len(cmd, key, value, vlen, local_resp);
				if (one_len > 0) {
					if (resp_len > 0 && resp_len + 1 < BUFFER_LENGTH) {
						c->wbuffer[resp_len++] = '|';
					}
					if (resp_len + one_len >= BUFFER_LENGTH) {
						one_len = BUFFER_LENGTH - resp_len - 1;
					}
					if (one_len > 0) {
						memcpy(c->wbuffer + resp_len, local_resp, one_len);
						resp_len += one_len;
						c->wbuffer[resp_len] = '\0';
					}
				}
			} else {
				char local_resp[BUFFER_LENGTH] = {0};
				kvs_protocol_len(cmd, key, value, vlen, local_resp);
			}
			free(value);

			offset = value_start + vlen;
			while (offset < c->rlength && (c->rbuffer[offset] == '\n' || c->rbuffer[offset] == '\r')) {
				offset++;
			}
			continue;
		}

		if (server_role == ROLE_MASTER && c->type == CONN_CLIENT && is_write_cmd(header, header_len)) {
			int raw_len = (int)(nl - (c->rbuffer + offset)) + 1;
			replicate_to_slave_buf(c->rbuffer + offset, raw_len, 0);
		}

		if (send_response) {
			char local_resp[BUFFER_LENGTH] = {0};
			int one_len = kvs_handler(header, header_len, local_resp);
			if (one_len > 0) {
				if (resp_len > 0 && resp_len + 1 < BUFFER_LENGTH) {
					c->wbuffer[resp_len++] = '|';
				}
				if (resp_len + one_len >= BUFFER_LENGTH) {
					one_len = BUFFER_LENGTH - resp_len - 1;
				}
				if (one_len > 0) {
					memcpy(c->wbuffer + resp_len, local_resp, one_len);
					resp_len += one_len;
					c->wbuffer[resp_len] = '\0';
				}
			}
		} else {
			char local_resp[BUFFER_LENGTH] = {0};
			kvs_handler(header, header_len, local_resp);
		}

		offset = (int)(nl - c->rbuffer) + 1;
	}

	if (offset > 0) {
		int remain = c->rlength - offset;
		if (remain > 0) {
			memmove(c->rbuffer, c->rbuffer + offset, remain);
		}
		c->rlength = remain;
	}

	c->wlength = resp_len;
	return resp_len;
}

static void free_conn(nty_conn_t *c) {
	if (!c) return;
	if (server_role == ROLE_MASTER && c->fd == g_slave_fd) {
		g_slave_fd = -1;
		printf("[MASTER] slave disconnected\n");
	}
	close(c->fd);
	free(c);
}

static void server_reader(void *arg) {
	nty_conn_t *c = (nty_conn_t *)arg;

	while (1) {
		if (c->rlength >= BUFFER_LENGTH) {
			free_conn(c);
			return;
		}

		int ret = recv(c->fd, c->rbuffer + c->rlength, BUFFER_LENGTH - c->rlength, 0);
		if (ret <= 0) {
			if (server_role == ROLE_SLAVE && c->type == CONN_SLAVE) {
				printf("[SLAVE] master disconnected, exiting\n");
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
	if (fd < 0) return;

	memset(&local, 0, sizeof(local));
	local.sin_family = AF_INET;
	local.sin_port = htons(port);
	local.sin_addr.s_addr = INADDR_ANY;

	bind(fd, (struct sockaddr*)&local, sizeof(local));
	listen(fd, 20);
	printf("listen port : %d\n", port);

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
		free(cfg);
		return;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(cfg->port);
	if (inet_pton(AF_INET, cfg->ip, &addr.sin_addr) <= 0) {
		close(fd);
		free(cfg);
		return;
	}
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		perror("slave connect");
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
