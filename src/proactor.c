


#include <stdio.h>
#include <liburing.h>
#include <netinet/in.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
#include <errno.h>
#include <arpa/inet.h>

#include "server.h"
#include "engine.h"
#include "kvstore.h"
#include "session.h"
#include "error.h"

/*
 * Proactor 后端使用 io_uring 提交 accept/read/write 请求，完成事件回来后再驱动
 * session。网络 I/O 状态和命令执行保持分层。
 */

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
	if (sockfd < 0) {
		kvs_log_error("proactor", "socket 失败: %s", strerror(errno));
		return -1;
	}
	struct sockaddr_in serveraddr;	
	memset(&serveraddr, 0, sizeof(struct sockaddr_in));	
	serveraddr.sin_family = AF_INET;	
	serveraddr.sin_addr.s_addr = htonl(INADDR_ANY);	
	serveraddr.sin_port = htons(port);	

	if (-1 == bind(sockfd, (struct sockaddr*)&serveraddr, sizeof(struct sockaddr))) {		
		kvs_log_error("proactor", "bind 失败: %s", strerror(errno));
		close(sockfd);
		return -1;	
	}	

	if (listen(sockfd, 10) < 0) {
		kvs_log_error("proactor", "listen 失败: %s", strerror(errno));
		close(sockfd);
		return -1;
	}
	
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
	
	/*
	 * user_data 中只保存 fd 和事件类型，CQE 返回时再定位连接状态。
	 */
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

static int sync_slave_full(int slavefd) {
	int dupfd = -1;
	FILE *fp = NULL;
	int ret = -1;

	/*
	 * 全量同步先清空 slave，再发送所有 engine dump。增量复制由成功写命令触发。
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

static int replicate_to_slave_buf(const char *data, int len, int add_newline) {
	if (g_slave_fd < 0 || !g_ring) return 0;
	if (g_slave_fd >= CONNECTION_SIZE) return -1;

	pconn_t *c = &conn_list[g_slave_fd];
	int extra = add_newline ? 1 : 0;
	int need = len + extra;

	if (need <= 0) return -1;
	/*
	 * io_uring 的写请求不能重复提交同一连接的未决写，因此用 write_pending
	 * 表示当前 wbuffer 是否已经有发送请求在队列中。
	 */
	if (c->wlength + need >= BUFFER_LENGTH) {
		kvs_log_warn("proactor", "slave 缓冲区已满，断开 slave");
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
	int send_response = 1;
	kvs_session_t session;

	if (server_role == ROLE_SLAVE && c->type == CONN_SLAVE) {
		send_response = 0;
	}

	if (server_role == ROLE_MASTER && c->type == CONN_CLIENT) {
		/*
		 * slave 握手成功后，连接从普通客户端切换为复制连接，并立刻做全量同步。
		 */
		if (c->rlength >= 12 && memcmp(c->rbuffer, "I am slave\r\n", 12) == 0) {
			c->type = CONN_SLAVE;
			g_slave_fd = c->fd;
			kvs_log_info("proactor", "master 已注册 slave fd=%d", c->fd);
			const char *pong = "I am master\r\n";
			if (send_all(c->fd, pong, strlen(pong)) != 0) {
				g_slave_fd = -1;
				return -1;
			}
			if (sync_slave_full(c->fd) != 0) {
				kvs_log_error("proactor", "full sync 失败，slave fd=%d", c->fd);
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




static int p_start_slave(const char *master_ip, unsigned short master_port) {
	int masterfd = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in addr;

	if (masterfd < 0) {
		kvs_log_error("proactor", "slave socket 失败: %s", strerror(errno));
		return -1;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(master_port);
	if (inet_pton(AF_INET, master_ip, &addr.sin_addr) <= 0) {
		kvs_log_error("proactor", "inet_pton 失败: %s", strerror(errno));
		close(masterfd);
		return -1;
	}
	if (connect(masterfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		kvs_log_error("proactor", "slave connect 失败: %s", strerror(errno));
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
				/*
				 * accept 完成后立即补一个新的 accept，保持监听 socket 持续接收连接。
				 */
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
						kvs_log_error("proactor", "master 已断开，slave 退出");
						close(result.fd);
						return -1;
					}
					if (server_role == ROLE_MASTER && result.fd == g_slave_fd) {
						g_slave_fd = -1;
						kvs_log_warn("proactor", "slave 已断开");
					}
					if (result.fd >= 0) {
						close(result.fd);
					}
					continue;
				}

				/*
				 * read 完成后先让 session 消费完整命令；如果还有半包则继续从
				 * 当前 rlength 之后提交下一次 recv。
				 */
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
						kvs_log_warn("proactor", "slave 已断开");
					}
					if (result.fd >= 0) {
						close(result.fd);
					}
					continue;
				}
				if (ret < c->wlength) {
					/*
					 * 短写时移动剩余数据并再次提交 send，直到 wbuffer 清空。
					 */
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
	int ret = 0;

	if (sockfd < 0) {
		return -1;
	}

	kvs_handler = handler;
	memset(&params, 0, sizeof(params));
	ret = io_uring_queue_init_params(ENTRIES_LENGTH, &ring, &params);
	if (ret < 0) {
		kvs_log_error("proactor", "io_uring 初始化失败: %s", strerror(-ret));
		return -1;
	}
	g_ring = &ring;

	return proactor_loop(&ring, sockfd, 1);
}

int proactor_start_slave(const char *master_ip, unsigned short master_port, msg_handler handler) {
	int masterfd = 0;
	struct io_uring_params params;
	struct io_uring ring;
	int ret = 0;

	kvs_handler = handler;
	memset(&params, 0, sizeof(params));
	ret = io_uring_queue_init_params(ENTRIES_LENGTH, &ring, &params);
	if (ret < 0) {
		kvs_log_error("proactor", "io_uring 初始化失败: %s", strerror(-ret));
		return -1;
	}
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


