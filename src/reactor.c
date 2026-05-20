


#include <errno.h>
#include <stdio.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <string.h>
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>
#include <poll.h>
#include <sys/epoll.h>
#include <errno.h>
#include <sys/time.h>
#include <arpa/inet.h>


#include "server.h"
#include "engine.h"
#include "kvstore.h"
#include "session.h"
#include "error.h"

/*
 * Reactor 后端负责 epoll 事件循环和连接生命周期。命令解析与执行统一交给
 * session/protocol/dispatcher，避免网络后端直接操作具体存储引擎。
 */

#define CONNECTION_SIZE			1024

#define MAX_PORTS			20

#define TIME_SUB_MS(tv1, tv2)  ((tv1.tv_sec - tv2.tv_sec) * 1000 + (tv1.tv_usec - tv2.tv_usec) / 1000)
int g_slave_fd = -1;
static int replicate_to_slave_buf(const char *data, int len, int add_newline);
static int send_all(int fd, const char *buf, size_t len);
static int sync_slave_full(int slavefd);


#if ENABLE_KVSTORE

typedef int (*msg_handler)(char *msg, int length, char *response);

static msg_handler kvs_handler;

int kvs_response(struct conn *c) {
    (void)c;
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

static int sync_slave_full(int slavefd) {
    int dupfd = -1;
    FILE *fp = NULL;
    int ret = -1;

    /*
     * 全量同步先让 slave 清空状态，再发送所有 engine 的 dump 记录。
     * 后续增量写由 session 在成功写后复制。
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
int kvs_request(struct conn *c) {
    int send_response = 1;
    kvs_session_t session;

    if (server_role == ROLE_SLAVE && c->type == CONN_SLAVE) {
        send_response = 0;
    }

    if (server_role == ROLE_MASTER && c->type == CONN_CLIENT) {
        /*
         * slave 初始连接会先以普通 client 进入，握手成功后切换连接类型，
         * 后续该 fd 只用于复制流。
         */
        if (c->rlength >= 12 && memcmp(c->rbuffer, "I am slave\r\n", 12) == 0) {
            c->type = CONN_SLAVE;
            g_slave_fd = c->fd;
            kvs_log_info("reactor", "master 已注册 slave fd=%d", c->fd);
            const char *pong = "I am master\r\n";
            if (send_all(c->fd, pong, strlen(pong)) != 0) {
                g_slave_fd = -1;
                return -1;
            }
            if (sync_slave_full(c->fd) != 0) {
                kvs_log_error("reactor", "full sync 失败，slave fd=%d", c->fd);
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

    /*
     * 连接读写缓冲区交给 session 统一处理，Reactor 只根据 wlength 决定
     * 后续监听 EPOLLIN 还是 EPOLLOUT。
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

	



#endif



int accept_cb(int fd);
int recv_cb(int fd);
int send_cb(int fd);



int epfd = 0;
struct timeval begin;



struct conn conn_list[CONNECTION_SIZE] = {0};


int set_event(int fd, int event, int flag) {

	if (flag) {

		struct epoll_event ev;
		ev.events = event;
		ev.data.fd = fd;
		return epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &ev);

	} else {

		struct epoll_event ev;
		ev.events = event;
		ev.data.fd = fd;
		return epoll_ctl(epfd, EPOLL_CTL_MOD, fd, &ev);
		
	}
}

static int replicate_to_slave_buf(const char *data, int len, int add_newline) {
    if (server_role != ROLE_MASTER) return 0;
    if (g_slave_fd < 0) return 0;
    if (!data || len <= 0) return 0;

    int extra = add_newline ? 1 : 0;
    int need = len + extra;
    if (need <= 0) return -1;
    /*
     * 复制写入复用 slave 连接的发送缓冲区。缓冲区满说明 slave 已经跟不上，
     * 当前策略是断开 slave，避免阻塞 master 的客户端请求。
     */
    if (conn_list[g_slave_fd].wlength + need >= BUFFER_LENGTH) {
        kvs_log_warn("reactor", "slave 缓冲区已满，断开 slave");
        close(g_slave_fd);
        epoll_ctl(epfd, EPOLL_CTL_DEL, g_slave_fd, NULL);
        g_slave_fd = -1;
        return -1;
    }

    memcpy(conn_list[g_slave_fd].wbuffer + conn_list[g_slave_fd].wlength, data, len);
    conn_list[g_slave_fd].wlength += len;

    if (add_newline) {
        conn_list[g_slave_fd].wbuffer[conn_list[g_slave_fd].wlength++] = '\n';
    }

    set_event(g_slave_fd, EPOLLOUT, 0);
    return 0;
}


int event_register(int fd, int event) {

	if (fd < 0) return -1;

	conn_list[fd].fd = fd;
	conn_list[fd].r_action.recv_callback = recv_cb;
	conn_list[fd].send_callback = send_cb;
	conn_list[fd].type = CONN_CLIENT;

	memset(conn_list[fd].rbuffer, 0, BUFFER_LENGTH);
	conn_list[fd].rlength = 0;
	conn_list[fd].write_pending = 0;

	memset(conn_list[fd].wbuffer, 0, BUFFER_LENGTH);
	conn_list[fd].wlength = 0;

	return set_event(fd, event, 1);
}


// listenfd 收到 EPOLLIN 后进入 accept_cb
int accept_cb(int fd) {

	struct sockaddr_in  clientaddr;
	socklen_t len = sizeof(clientaddr);

	int clientfd = accept(fd, (struct sockaddr*)&clientaddr, &len);
	if (clientfd < 0) {
		kvs_log_error("reactor", "accept 错误: %d --> %s", errno, strerror(errno));
		return -1;
	}
	
	event_register(clientfd, EPOLLIN);

	if ((clientfd % 1000) == 0) {

		struct timeval current;
		gettimeofday(&current, NULL);

		memcpy(&begin, &current, sizeof(struct timeval));
		

	}

	return 0;
}


int recv_cb(int fd) {
    int buf_used = conn_list[fd].rlength;

    if (buf_used >= BUFFER_LENGTH) {
        buf_used = 0;
        conn_list[fd].rlength = 0;
    }

    int count = recv(fd,
                     conn_list[fd].rbuffer + buf_used,
                     BUFFER_LENGTH - buf_used,
                     0);

    if (count <= 0) {
        /*
         * slave 失去 master 后本地数据可能不再新鲜，当前实现选择退出进程，
         * 避免继续对外提供过期数据。
         */
        if (server_role == ROLE_SLAVE && conn_list[fd].type == CONN_SLAVE) {
            kvs_log_error("reactor", "master 已断开，slave 退出");
            close(fd);
            epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL);
            exit(1);
        }

        if (server_role == ROLE_MASTER && fd == g_slave_fd) {
            g_slave_fd = -1;
            kvs_log_warn("reactor", "slave 已断开");
        }

        close(fd);
        epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL);
        return 0;
    }

    conn_list[fd].rlength = buf_used + count;

#if ENABLE_KVSTORE
    if (kvs_request(&conn_list[fd]) < 0) {
        if (server_role == ROLE_MASTER && fd == g_slave_fd) {
            g_slave_fd = -1;
        }
        close(fd);
        epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL);
        return -1;
    }
#endif

    if (conn_list[fd].wlength > 0) {
        set_event(fd, EPOLLOUT, 0);
    }

    return count;
}



int send_cb(int fd) {



#if ENABLE_KVSTORE

	kvs_response(&conn_list[fd]);

#endif
	int count = 0;

	if (conn_list[fd].wlength != 0) {
		count = send(fd, conn_list[fd].wbuffer, conn_list[fd].wlength, 0);
		if (count < 0) {
			kvs_log_error("reactor", "send 错误: %d --> %s", errno, strerror(errno));
			close(fd);
			epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL);
			return count;
		} else if (count < conn_list[fd].wlength) {
			/*
			 * 非阻塞/短写场景下保留未发送部分，继续监听 EPOLLOUT。
			 */
			memmove(conn_list[fd].wbuffer,
					conn_list[fd].wbuffer + count,
					conn_list[fd].wlength - count);
			conn_list[fd].wlength -= count;
			set_event(fd, EPOLLOUT, 0);
			return count;
		}
	}
	
	conn_list[fd].wlength = 0;
	set_event(fd, EPOLLIN, 0);

	return count;
}



int r_init_server(unsigned short port) {

	int sockfd = socket(AF_INET, SOCK_STREAM, 0);
	if (sockfd < 0) {
		kvs_log_error("reactor", "socket 失败: %s", strerror(errno));
		return -1;
	}

	struct sockaddr_in servaddr;
	servaddr.sin_family = AF_INET;
	servaddr.sin_addr.s_addr = htonl(INADDR_ANY);
	servaddr.sin_port = htons(port);

	if (-1 == bind(sockfd, (struct sockaddr*)&servaddr, sizeof(struct sockaddr))) {
		kvs_log_error("reactor", "bind 失败: %s", strerror(errno));
		close(sockfd);
		return -1;
	}

	if (listen(sockfd, 10) < 0) {
		kvs_log_error("reactor", "listen 失败: %s", strerror(errno));
		close(sockfd);
		return -1;
	}

	return sockfd;

}

int reactor_start_master(unsigned short port, msg_handler handler) {
	kvs_log_info("reactor", "Reactor master 启动");
    kvs_handler = handler;

    epfd = epoll_create(1);

    for (int i = 0; i < MAX_PORTS; i++) {

        int sockfd = r_init_server(port + i);
        if (sockfd < 0) {
            continue;
        }

        conn_list[sockfd].fd = sockfd;
        conn_list[sockfd].r_action.recv_callback = accept_cb;

        set_event(sockfd, EPOLLIN, 1);
    }

	gettimeofday(&begin, NULL);
	kvs_log_info("reactor", "Reactor master 事件循环开始");
    return reactor_loop();
}
int reactor_start_slave(int masterfd, msg_handler handler) {
	kvs_log_info("reactor", "Reactor slave 启动");
    kvs_handler = handler;

    epfd = epoll_create(1);
    if (epfd < 0) { 
		kvs_log_error("reactor", "epoll_create 失败: %s", strerror(errno));
		return -1; 
	}

    conn_list[masterfd].fd = masterfd;
    conn_list[masterfd].r_action.recv_callback = recv_cb;
    conn_list[masterfd].send_callback = send_cb;
    set_event(masterfd, EPOLLIN, 1);

	gettimeofday(&begin, NULL);
	kvs_log_info("reactor", "Reactor slave 事件循环开始");
    return reactor_loop();
}


int start_slave(const char *master_ip, unsigned short master_port) {
	kvs_log_info("reactor", "正在连接 master...");
    int masterfd = socket(AF_INET, SOCK_STREAM, 0);
    if (masterfd < 0){ 
		kvs_log_error("reactor", "slave socket 失败: %s", strerror(errno));
		return -1; 
	}

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(master_port);
    if (inet_pton(AF_INET, master_ip, &addr.sin_addr) <= 0) {
        kvs_log_error("reactor", "inet_pton 失败: %s", strerror(errno));
        close(masterfd);
		return -1;
    }
    if (connect(masterfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        kvs_log_error("reactor", "slave connect 失败: %s", strerror(errno));
        close(masterfd);
		return -1;
    }

    conn_list[masterfd].type = CONN_SLAVE;
    if (send_all(masterfd, "I am slave\r\n", 12) != 0) {
        close(masterfd);
        return -1;
    }
	kvs_log_info("reactor", "slave 已连接 master");
    return masterfd;
}

int reactor_loop(void) {
	kvs_log_info("reactor", "事件循环开始");
	while (1) {

		struct epoll_event events[1024] = {0};
		int nready = epoll_wait(epfd, events, 1024, -1);

		int i = 0;
		for (i = 0;i < nready;i ++) {

			int connfd = events[i].data.fd;

			if (events[i].events & EPOLLIN) {
				conn_list[connfd].r_action.recv_callback(connfd);
			} 

			if (events[i].events & EPOLLOUT) {
				conn_list[connfd].send_callback(connfd);
			}
		}

	}
	
    return 0;
}


