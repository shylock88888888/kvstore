


#include <stdio.h>
#include <liburing.h>
#include <netinet/in.h>
#include <string.h>
#include <unistd.h>
#include <ctype.h>
#include <stdlib.h>
#include <errno.h>
#include <arpa/inet.h>

#include "server.h"
#include "kvstore.h"

#define EVENT_ACCEPT   	0
#define EVENT_READ		1
#define EVENT_WRITE		2

struct conn_info {
	int fd;
	int event;
};

#define CONNECTION_SIZE			1024
static int g_slave_fd = -1;
static struct io_uring *g_ring = NULL;

typedef struct pconn {
	int fd;
	char rbuffer[BUFFER_LENGTH];
	int rlength;
	char wbuffer[BUFFER_LENGTH];
	int wlength;
	int write_pending;
	conn_type_t type;
} pconn_t;

static pconn_t conn_list[CONNECTION_SIZE] = {0};


int p_init_server(unsigned short port) {	

	int sockfd = socket(AF_INET, SOCK_STREAM, 0);	
	struct sockaddr_in serveraddr;	
	memset(&serveraddr, 0, sizeof(struct sockaddr_in));	
	serveraddr.sin_family = AF_INET;	
	serveraddr.sin_addr.s_addr = htonl(INADDR_ANY);	
	serveraddr.sin_port = htons(port);	

	if (-1 == bind(sockfd, (struct sockaddr*)&serveraddr, sizeof(struct sockaddr))) {		
		perror("bind");		
		return -1;	
	}	

	listen(sockfd, 10);
	
	return sockfd;
}



#define ENTRIES_LENGTH		1024

int set_event_recv(struct io_uring *ring, int sockfd,
				      void *buf, size_t len, int flags) {

	struct io_uring_sqe *sqe = io_uring_get_sqe(ring);
	if (!sqe) return -1;

	struct conn_info accept_info = {
		.fd = sockfd,
		.event = EVENT_READ,
	};
	
	io_uring_prep_recv(sqe, sockfd, buf, len, flags);
	memcpy(&sqe->user_data, &accept_info, sizeof(struct conn_info));
	return 0;

}


int set_event_send(struct io_uring *ring, int sockfd,
				      void *buf, size_t len, int flags) {

	struct io_uring_sqe *sqe = io_uring_get_sqe(ring);
	if (!sqe) return -1;

	struct conn_info accept_info = {
		.fd = sockfd,
		.event = EVENT_WRITE,
	};
	
	io_uring_prep_send(sqe, sockfd, buf, len, flags);
	memcpy(&sqe->user_data, &accept_info, sizeof(struct conn_info));
	return 0;

}



int set_event_accept(struct io_uring *ring, int sockfd, struct sockaddr *addr,
					socklen_t *addrlen, int flags) {

	struct io_uring_sqe *sqe = io_uring_get_sqe(ring);
	if (!sqe) return -1;

	struct conn_info accept_info = {
		.fd = sockfd,
		.event = EVENT_ACCEPT,
	};
	
	io_uring_prep_accept(sqe, sockfd, (struct sockaddr*)addr, addrlen, flags);
	memcpy(&sqe->user_data, &accept_info, sizeof(struct conn_info));
	return 0;

}

static msg_handler kvs_handler;

typedef struct sync_ctx_s {
	int fd;
	int failed;
} sync_ctx_t;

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

static int replicate_to_slave_buf(const char *data, int len, int add_newline) {
	if (g_slave_fd < 0 || !g_ring) return 0;
	if (g_slave_fd >= CONNECTION_SIZE) return -1;

	pconn_t *c = &conn_list[g_slave_fd];
	int extra = add_newline ? 1 : 0;
	int need = len + extra;

	if (need <= 0) return -1;
	if (c->wlength + need >= BUFFER_LENGTH) {
		printf("[MASTER] slave buffer overflow, disconnecting slave\n");
		close(g_slave_fd);
		g_slave_fd = -1;
		return -1;
	}
	memcpy(c->wbuffer + c->wlength, data, len);
	c->wlength += len;
	if (add_newline) {
		c->wbuffer[c->wlength++] = '\n';
	}
	if (!c->write_pending) {
		c->write_pending = 1;
		set_event_send(g_ring, g_slave_fd, c->wbuffer, c->wlength, 0);
	}
	return 0;
}

static int proactor_kvs_request(pconn_t *c) {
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
			const char *pong = "I am master\r\n";
			if (send_all(c->fd, pong, strlen(pong)) != 0) {
				g_slave_fd = -1;
				return -1;
			}
			if (sync_slave_full(c->fd) != 0) {
				printf("[MASTER] full sync failed for slave fd=%d\n", c->fd);
				g_slave_fd = -1;
				return -1;
			}

			int remain = c->rlength - 12;
			if (remain > 0) {
				memmove(c->rbuffer, c->rbuffer + 12, remain);
			}
			c->rlength = remain;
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
		while (offset < c->rlength && (c->rbuffer[offset] == '\n' || c->rbuffer[offset] == '\r')) {
			offset++;
		}
		if (offset >= c->rlength) break;

		char *nl = memchr(c->rbuffer + offset, '\n', c->rlength - offset);
		if (!nl) break;

		int header_len = (int)(nl - (c->rbuffer + offset));
		if (header_len > 0 && c->rbuffer[offset + header_len - 1] == '\r') {
			header_len--;
		}
		if (header_len <= 0) {
			offset = (int)(nl - c->rbuffer) + 1;
			continue;
		}

		char header[BUFFER_LENGTH];
		if (header_len >= BUFFER_LENGTH) header_len = BUFFER_LENGTH - 1;
		memcpy(header, c->rbuffer + offset, header_len);
		header[header_len] = '\0';

		if (!send_response && strcmp(header, "RESETALL") == 0) {
			if (kvs_reset_all_state() != 0) {
				return -1;
			}
			offset = (int)(nl - c->rbuffer) + 1;
			continue;
		}

		char header_copy[BUFFER_LENGTH];
		memcpy(header_copy, header, header_len + 1);
		char *cmd = strtok(header_copy, " ");
		char *key = strtok(NULL, " ");
		char *len_str = strtok(NULL, " ");
		char *extra = strtok(NULL, " ");

		if (cmd && key && len_str && !extra && is_number_str(len_str) && is_length_cmd(cmd)) {
			int vlen = atoi(len_str);
			int value_start = (int)(nl - c->rbuffer) + 1;
			if (value_start + vlen > c->rlength) {
				break;
			}

			if (server_role == ROLE_MASTER && c->type == CONN_CLIENT && is_write_cmd(header, header_len)) {
				int raw_len = value_start + vlen - offset;
				replicate_to_slave_buf(c->rbuffer + offset, raw_len, 0);
			}

			char *value = (char *)malloc((size_t)vlen + 1);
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
					int copy_len = one_len;
					if (resp_len + copy_len >= BUFFER_LENGTH) {
						copy_len = BUFFER_LENGTH - resp_len - 1;
					}
					if (copy_len > 0) {
						memcpy(c->wbuffer + resp_len, local_resp, copy_len);
						resp_len += copy_len;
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
				int copy_len = one_len;
				if (resp_len + copy_len >= BUFFER_LENGTH) {
					copy_len = BUFFER_LENGTH - resp_len - 1;
				}
				if (copy_len > 0) {
					memcpy(c->wbuffer + resp_len, local_resp, copy_len);
					resp_len += copy_len;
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




static int p_start_slave(const char *master_ip, unsigned short master_port) {
	int masterfd = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in addr;

	if (masterfd < 0) {
		perror("slave socket");
		return -1;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(master_port);
	if (inet_pton(AF_INET, master_ip, &addr.sin_addr) <= 0) {
		perror("inet_pton");
		close(masterfd);
		return -1;
	}
	if (connect(masterfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		perror("slave connect");
		close(masterfd);
		return -1;
	}

	conn_list[masterfd].fd = masterfd;
	conn_list[masterfd].type = CONN_SLAVE;
	conn_list[masterfd].write_pending = 0;
	if (send_all(masterfd, "I am slave\r\n", 12) != 0) {
		close(masterfd);
		return -1;
	}
	return masterfd;
}

static int proactor_loop(struct io_uring *ring, int sockfd, int with_accept) {
	struct sockaddr_in clientaddr;
	socklen_t len = sizeof(clientaddr);

	memset(&clientaddr, 0, sizeof(clientaddr));
	if (with_accept) {
		set_event_accept(ring, sockfd, (struct sockaddr*)&clientaddr, &len, 0);
	}

	while (1) {
		struct io_uring_cqe *cqe;
		struct io_uring_cqe *cqes[128];
		int nready = 0;

		io_uring_submit(ring);
		io_uring_wait_cqe(ring, &cqe);
		nready = io_uring_peek_batch_cqe(ring, cqes, 128);

		for (int i = 0; i < nready; i++) {
			struct io_uring_cqe *entries = cqes[i];
			struct conn_info result;
			pconn_t *c = NULL;
			int ret = entries->res;

			memcpy(&result, &entries->user_data, sizeof(struct conn_info));
			if (result.fd >= 0 && result.fd < CONNECTION_SIZE) {
				c = &conn_list[result.fd];
			}

			if (result.event == EVENT_ACCEPT) {
				int connfd = entries->res;
				set_event_accept(ring, sockfd, (struct sockaddr*)&clientaddr, &len, 0);

				if (connfd >= 0 && connfd < CONNECTION_SIZE) {
					c = &conn_list[connfd];
					c->fd = connfd;
					c->rlength = 0;
					c->wlength = 0;
					c->write_pending = 0;
					c->type = CONN_CLIENT;
					set_event_recv(ring, connfd, c->rbuffer, BUFFER_LENGTH, 0);
				} else if (connfd >= 0) {
					close(connfd);
				}
				continue;
			}

			if (result.event == EVENT_READ) {
				if (ret <= 0 || !c) {
					if (server_role == ROLE_SLAVE && c && c->type == CONN_SLAVE) {
						printf("[SLAVE] master disconnected, exiting\n");
						close(result.fd);
						return -1;
					}
					if (server_role == ROLE_MASTER && result.fd == g_slave_fd) {
						g_slave_fd = -1;
						printf("[MASTER] slave disconnected\n");
					}
					if (result.fd >= 0) {
						close(result.fd);
					}
					continue;
				}

				c->rlength += ret;
				if (proactor_kvs_request(c) < 0) {
					if (server_role == ROLE_MASTER && result.fd == g_slave_fd) {
						g_slave_fd = -1;
					}
					close(result.fd);
					continue;
				}
				if (c->wlength > 0) {
					if (!c->write_pending) {
						c->write_pending = 1;
						set_event_send(ring, result.fd, c->wbuffer, c->wlength, 0);
					}
				} else if (c->rlength < BUFFER_LENGTH) {
					set_event_recv(ring, result.fd, c->rbuffer + c->rlength,
								   BUFFER_LENGTH - c->rlength, 0);
				}
				continue;
			}

			if (result.event == EVENT_WRITE) {
				if (ret < 0 || !c) {
					if (server_role == ROLE_MASTER && result.fd == g_slave_fd) {
						g_slave_fd = -1;
						printf("[MASTER] slave disconnected\n");
					}
					if (result.fd >= 0) {
						close(result.fd);
					}
					continue;
				}
				if (ret < c->wlength) {
					memmove(c->wbuffer, c->wbuffer + ret, c->wlength - ret);
					c->wlength -= ret;
					c->write_pending = 1;
					set_event_send(ring, result.fd, c->wbuffer, c->wlength, 0);
					continue;
				}

				c->wlength = 0;
				c->write_pending = 0;
				if (c->rlength < BUFFER_LENGTH) {
					set_event_recv(ring, result.fd, c->rbuffer + c->rlength,
								   BUFFER_LENGTH - c->rlength, 0);
				}
			}
		}

		io_uring_cq_advance(ring, nready);
	}
}

int proactor_start_master(unsigned short port, msg_handler handler) {
	int sockfd = p_init_server(port);
	struct io_uring_params params;
	struct io_uring ring;

	kvs_handler = handler;
	memset(&params, 0, sizeof(params));
	io_uring_queue_init_params(ENTRIES_LENGTH, &ring, &params);
	g_ring = &ring;

	return proactor_loop(&ring, sockfd, 1);
}

int proactor_start_slave(const char *master_ip, unsigned short master_port, msg_handler handler) {
	int masterfd = 0;
	struct io_uring_params params;
	struct io_uring ring;

	kvs_handler = handler;
	memset(&params, 0, sizeof(params));
	io_uring_queue_init_params(ENTRIES_LENGTH, &ring, &params);
	g_ring = &ring;

	masterfd = p_start_slave(master_ip, master_port);
	if (masterfd < 0) {
		return -1;
	}

	conn_list[masterfd].rlength = 0;
	conn_list[masterfd].wlength = 0;
	conn_list[masterfd].write_pending = 0;
	set_event_recv(&ring, masterfd, conn_list[masterfd].rbuffer, BUFFER_LENGTH, 0);

	return proactor_loop(&ring, -1, 0);
}


