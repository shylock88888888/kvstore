#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define BENCH_BUF_SIZE 1024

static long time_diff_us(struct timeval end, struct timeval begin) {
	return (end.tv_sec - begin.tv_sec) * 1000000L + (end.tv_usec - begin.tv_usec);
}

static int send_all(int fd, const char *buf, size_t len) {
	size_t sent = 0;

	while (sent < len) {
		ssize_t n = send(fd, buf + sent, len - sent, 0);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			return -1;
		}
		if (n == 0) {
			return -1;
		}
		sent += (size_t)n;
	}

	return 0;
}

static int recv_response(int fd, char *buf, size_t size) {
	size_t used = 0;

	if (!buf || size == 0) {
		return -1;
	}

	while (used + 1 < size) {
		char ch = '\0';
		ssize_t n = recv(fd, &ch, 1, 0);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			return -1;
		}
		if (n == 0) {
			break;
		}
		buf[used++] = ch;
		if (ch == '\n') {
			break;
		}
	}

	buf[used] = '\0';
	return used > 0 ? 0 : -1;
}

static int connect_server(const char *ip, int port) {
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in addr;

	if (fd < 0) {
		return -1;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons((unsigned short)port);
	if (inet_pton(AF_INET, ip, &addr.sin_addr) <= 0) {
		close(fd);
		return -1;
	}

	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
		close(fd);
		return -1;
	}

	return fd;
}

static int response_success(const char *mode, const char *resp) {
	if (!mode || !resp) {
		return 0;
	}

	if (strcmp(mode, "set") == 0) {
		return strstr(resp, "OK\r\n") != NULL || strstr(resp, "EXIST\r\n") != NULL;
	}

	if (strcmp(mode, "get") == 0) {
		return strstr(resp, "ERROR") == NULL && strstr(resp, "NO EXIST") == NULL && resp[0] != '\0';
	}

	return 0;
}

static void print_usage(const char *prog) {
	printf("用法：\n");
	printf("  %s <ip> <port> <set|get> <count>\n", prog);
	printf("示例：\n");
	printf("  %s 127.0.0.1 2000 set 10000\n", prog);
	printf("  %s 127.0.0.1 2000 get 10000\n", prog);
}

int main(int argc, char *argv[]) {
	const char *ip = NULL;
	const char *mode = NULL;
	int port = 0;
	int total = 0;
	int fd = -1;
	int success = 0;
	int failed = 0;
	struct timeval begin;
	struct timeval end;

	if (argc != 5) {
		print_usage(argv[0]);
		return 1;
	}

	ip = argv[1];
	port = atoi(argv[2]);
	mode = argv[3];
	total = atoi(argv[4]);

	if (port <= 0 || total <= 0 || (strcmp(mode, "set") != 0 && strcmp(mode, "get") != 0)) {
		print_usage(argv[0]);
		return 1;
	}

	fd = connect_server(ip, port);
	if (fd < 0) {
		perror("connect");
		return 1;
	}

	gettimeofday(&begin, NULL);

	for (int i = 0; i < total; i++) {
		char request[BENCH_BUF_SIZE];
		char response[BENCH_BUF_SIZE];
		int len = 0;

		if (strcmp(mode, "set") == 0) {
			len = snprintf(request, sizeof(request), "SET bench:%d value:%d\r\n", i, i);
		} else {
			len = snprintf(request, sizeof(request), "GET bench:%d\r\n", i);
		}

		if (len <= 0 || (size_t)len >= sizeof(request)) {
			failed++;
			continue;
		}

		if (send_all(fd, request, (size_t)len) != 0 || recv_response(fd, response, sizeof(response)) != 0) {
			failed++;
			continue;
		}

		if (response_success(mode, response)) {
			success++;
		} else {
			failed++;
		}
	}

	gettimeofday(&end, NULL);
	close(fd);

	long elapsed_us = time_diff_us(end, begin);
	double elapsed_ms = elapsed_us / 1000.0;
	double qps = elapsed_us > 0 ? (double)total * 1000000.0 / (double)elapsed_us : 0.0;
	double avg_latency_ms = total > 0 ? elapsed_ms / (double)total : 0.0;

	printf("mode=%s total=%d success=%d failed=%d elapsed_ms=%.3f qps=%.2f avg_latency_ms=%.6f\n",
	       mode,
	       total,
	       success,
	       failed,
	       elapsed_ms,
	       qps,
	       avg_latency_ms);

	return failed == 0 ? 0 : 2;
}
