


#include <errno.h>
#include <stdio.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <string.h>
#include <pthread.h>
#include <ctype.h>
#include <stdlib.h>
#include <unistd.h>
#include <poll.h>
#include <sys/epoll.h>
#include <errno.h>
#include <sys/time.h>
#include <arpa/inet.h>


#include "server.h"
#include "kvstore.h"

#define CONNECTION_SIZE			1024 // 1024 * 1024

#define MAX_PORTS			20

#define TIME_SUB_MS(tv1, tv2)  ((tv1.tv_sec - tv2.tv_sec) * 1000 + (tv1.tv_usec - tv2.tv_usec) / 1000)
int g_slave_fd = -1;
static int is_write_cmd(const char *buf, int len);
static int replicate_to_slave_buf(const char *data, int len, int add_newline);
static int send_all(int fd, const char *buf, size_t len);
static int sync_slave_full(int slavefd);


#if ENABLE_KVSTORE

typedef int (*msg_handler)(char *msg, int length, char *response);

static msg_handler kvs_handler;

typedef struct sync_ctx_s {
    int fd;
    int failed;
} sync_ctx_t;




int kvs_response(struct conn *c) {
    (void)c;
    return 0;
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

int kvs_request(struct conn *c) {
    int offset = 0;
    int resp_len = 0;
    int send_response = 1;

    if (server_role == ROLE_SLAVE && c->type == CONN_SLAVE) {
        send_response = 0;
    }

    // handle master/slave handshake in protocol layer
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
                break; // wait for more data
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

	



#endif



int accept_cb(int fd);
int recv_cb(int fd);
int send_cb(int fd);
static int is_write_cmd(const char *buf, int len);



int epfd = 0;
struct timeval begin;



struct conn conn_list[CONNECTION_SIZE] = {0};
// fd


int set_event(int fd, int event, int flag) {

	if (flag) {  // non-zero add

		struct epoll_event ev;
		ev.events = event;
		ev.data.fd = fd;
		return epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &ev);

	} else {  // zero mod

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
    if (conn_list[g_slave_fd].wlength + need >= BUFFER_LENGTH) {
        printf("[MASTER] slave buffer overflow, disconnecting slave\n");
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


// listenfd(sockfd) --> EPOLLIN --> accept_cb
int accept_cb(int fd) {

	struct sockaddr_in  clientaddr;
	socklen_t len = sizeof(clientaddr);

	int clientfd = accept(fd, (struct sockaddr*)&clientaddr, &len);
	if (clientfd < 0) {
		printf("accept errno: %d --> %s\n", errno, strerror(errno));
		return -1;
	}
	
	event_register(clientfd, EPOLLIN);  // | EPOLLET

	if ((clientfd % 1000) == 0) {

		struct timeval current;
		gettimeofday(&current, NULL);

		memcpy(&begin, &current, sizeof(struct timeval));
		

		//printf("accept finshed: %d, time_used: %d\n", clientfd, time_used);

	}

	return 0;
}


// int recv_cb(int fd) {

// 	memset(conn_list[fd].rbuffer, 0, BUFFER_LENGTH );
// 	int count = recv(fd, conn_list[fd].rbuffer, BUFFER_LENGTH, 0);
// 	if (count == 0) { // disconnect
// 		//printf("client disconnect: %d\n", fd);
// 		close(fd);

// 		epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL); // unfinished

// 		return 0;
// 	} else if (count < 0) { // 

// 		printf("count: %d, errno: %d, %s\n", count, errno, strerror(errno));
// 		close(fd);
// 		epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL);

// 		return 0;
// 	}

	
// 	conn_list[fd].rlength = count;
// 	//printf("RECV: %s\n", conn_list[fd].rbuffer);

// #if 0 // echo

// 	conn_list[fd].wlength = conn_list[fd].rlength;
// 	memcpy(conn_list[fd].wbuffer, conn_list[fd].rbuffer, conn_list[fd].wlength);

// 	printf("[%d]RECV: %s\n", conn_list[fd].rlength, conn_list[fd].rbuffer);

// #elif ENABLE_HTTP

// 	http_request(&conn_list[fd]);

// #elif ENABLE_WEBSOCKET

// 	ws_request(&conn_list[fd]);

// #elif ENABLE_KVSTORE

// 	kvs_request(&conn_list[fd]);

// #endif


// 	set_event(fd, EPOLLOUT, 0);

// 	return count;
// }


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
        if (server_role == ROLE_SLAVE && conn_list[fd].type == CONN_SLAVE) {
            printf("[SLAVE] master disconnected, exiting\n");
            close(fd);
            epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL);
            exit(1);
        }

        if (server_role == ROLE_MASTER && fd == g_slave_fd) {
            g_slave_fd = -1;
            printf("[MASTER] slave disconnected\n");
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

#if ENABLE_HTTP

	http_response(&conn_list[fd]);

#elif ENABLE_WEBSOCKET

	ws_response(&conn_list[fd]);

#elif ENABLE_KVSTORE

	kvs_response(&conn_list[fd]);

#endif
	int count = 0;

	if (conn_list[fd].wlength != 0) {
		count = send(fd, conn_list[fd].wbuffer, conn_list[fd].wlength, 0);
		if (count < 0) {
			printf("send errno: %d --> %s\n", errno, strerror(errno));
			close(fd);
			epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL);
			return count;
		} else if (count < conn_list[fd].wlength) {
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

	struct sockaddr_in servaddr;
	servaddr.sin_family = AF_INET;
	servaddr.sin_addr.s_addr = htonl(INADDR_ANY); // 0.0.0.0
	servaddr.sin_port = htons(port); // 0-1023, 

	if (-1 == bind(sockfd, (struct sockaddr*)&servaddr, sizeof(struct sockaddr))) {
		printf("bind failed: %s\n", strerror(errno));
	}

	listen(sockfd, 10);
	//printf("listen finshed: %d\n", sockfd); // 3 

	return sockfd;

}
#if 0
int reactor_start(unsigned short port, msg_handler handler) {

	//unsigned short port = 2000;
	kvs_handler = handler;

	epfd = epoll_create(1);

	int i = 0;

	for (i = 0;i < MAX_PORTS;i ++) {
		
		int sockfd = r_init_server(port + i);
		
		conn_list[sockfd].fd = sockfd;
		conn_list[sockfd].r_action.recv_callback = accept_cb;
		
		set_event(sockfd, EPOLLIN, 1);
	}

	gettimeofday(&begin, NULL);

	while (1) { // mainloop

		struct epoll_event events[1024] = {0};
		int nready = epoll_wait(epfd, events, 1024, -1);

		int i = 0;
		for (i = 0;i < nready;i ++) {

			int connfd = events[i].data.fd;

#if 0
			if (events[i].events & EPOLLIN) {
				conn_list[connfd].r_action.recv_callback(connfd);
			} else if (events[i].events & EPOLLOUT) {
				conn_list[connfd].send_callback(connfd);
			}

#else 
			if (events[i].events & EPOLLIN) {
				conn_list[connfd].r_action.recv_callback(connfd);
			} 

			if (events[i].events & EPOLLOUT) {
				conn_list[connfd].send_callback(connfd);
			}
#endif
		}

	}
	

}
#endif
int reactor_start_master(unsigned short port, msg_handler handler) {
	printf("reactor-master show\n");
    kvs_handler = handler;

    epfd = epoll_create(1);

    for (int i = 0; i < MAX_PORTS; i++) {

        int sockfd = r_init_server(port + i);

        conn_list[sockfd].fd = sockfd;
        conn_list[sockfd].r_action.recv_callback = accept_cb;

        set_event(sockfd, EPOLLIN, 1);
    }

	gettimeofday(&begin, NULL);
	printf("reactor_start_master  going\n");
    return reactor_loop();
}
int reactor_start_slave(int masterfd, msg_handler handler) {
	printf("reactor-slave show\n");
    kvs_handler = handler;

    epfd = epoll_create(1);
    if (epfd < 0) { 
		perror("epoll_create"); 
		return -1; 
	}

    conn_list[masterfd].fd = masterfd;
    conn_list[masterfd].r_action.recv_callback = recv_cb;
    conn_list[masterfd].send_callback = send_cb;
	//conn_list[masterfd].type==CONN_SLAVE;

    set_event(masterfd, EPOLLIN, 1);

	gettimeofday(&begin, NULL);
	printf("reactor_start_slave  going\n");
    return reactor_loop();
}


int start_slave(const char *master_ip, unsigned short master_port) {
	printf("slave is going be made\n");
    int masterfd = socket(AF_INET, SOCK_STREAM, 0);
    if (masterfd < 0){ 
		perror("slave socket"); 
		return -1; 
	}

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(master_port);
    if (inet_pton(AF_INET, master_ip, &addr.sin_addr) <= 0) {
        perror("inet_pton"); close(masterfd); 
		return -1;
    }
    if (connect(masterfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("slave connect"); close(masterfd); 
		return -1;
    }

    conn_list[masterfd].type = CONN_SLAVE;
    if (send_all(masterfd, "I am slave\r\n", 12) != 0) {
        close(masterfd);
        return -1;
    }
	printf("slave have made\n");
    return masterfd;
}

int reactor_loop(void) {
	printf("reactor_loop start...\n");
	while (1) { // mainloop

		struct epoll_event events[1024] = {0};
		int nready = epoll_wait(epfd, events, 1024, -1);

		int i = 0;
		for (i = 0;i < nready;i ++) {

			int connfd = events[i].data.fd;

#if 0
			if (events[i].events & EPOLLIN) {
				conn_list[connfd].r_action.recv_callback(connfd);
			} else if (events[i].events & EPOLLOUT) {
				conn_list[connfd].send_callback(connfd);
			}

#else 
			if (events[i].events & EPOLLIN) {
				conn_list[connfd].r_action.recv_callback(connfd);
			} 

			if (events[i].events & EPOLLOUT) {
				conn_list[connfd].send_callback(connfd);
			}
#endif
		}

	}
	
    return 0;
}


