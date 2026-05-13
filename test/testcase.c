#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define TIME_SUB_MS(tv1, tv2) \
	(((tv1).tv_sec - (tv2).tv_sec) * 1000 + (((tv1).tv_usec - (tv2).tv_usec) / 1000))

typedef struct testcase_mode_s {
	int id;
	const char *name;
	const char *desc;
} testcase_mode_t;

static const testcase_mode_t g_modes[] = {
	{0, "rbtree-basic", "RBTree basic CRUD and exist checks"},
	{1, "rbtree-write-10k", "RBTree write-only throughput test with 10k keys"},
	{2, "array-basic", "Array basic CRUD and exist checks"},
	{3, "hash-multiline", "Hash multiline / long value protocol test"},
	{4, "array-extended", "Array extended insert coverage"},
	{5, "batch", "Batch command parsing test"},
	{6, "rbtree-bench-100k", "RBTree 100k set/get/del benchmark"},
	{7, "hash-basic", "Hash basic CRUD and exist checks"},
	{8, "skiplist-basic", "SkipList basic CRUD and exist checks"},
	{9, "all-basic", "Run array/rbtree/hash/skiplist basic suites in one shot"},
};

static int send_msg(int connfd, const char *msg, int length) {
	int sent = 0;
	while (sent < length) {
		int res = send(connfd, msg + sent, length - sent, 0);
		if (res < 0) {
			if (errno == EINTR) continue;
			perror("send");
			exit(1);
		}
		if (res == 0) break;
		sent += res;
	}
	return sent;
}

static char *recv_until_idle(int connfd, int timeout_ms) {
	size_t cap = 256;
	size_t len = 0;
	int saw_data = 0;
	char *buf = (char *)malloc(cap);
	if (!buf) return NULL;
	buf[0] = '\0';

	for (;;) {
		fd_set rfds;
		struct timeval tv;
		FD_ZERO(&rfds);
		FD_SET(connfd, &rfds);
		tv.tv_sec = timeout_ms / 1000;
		tv.tv_usec = (timeout_ms % 1000) * 1000;

		int ready = select(connfd + 1, &rfds, NULL, NULL, &tv);
		if (ready == 0) {
			if (saw_data) break;
			continue;
		}
		if (ready < 0) {
			if (errno == EINTR) continue;
			perror("select");
			free(buf);
			exit(1);
		}

		char chunk[256];
		int res = recv(connfd, chunk, sizeof(chunk), 0);
		if (res < 0) {
			if (errno == EINTR) continue;
			perror("recv");
			free(buf);
			exit(1);
		}
		if (res == 0) break;

		saw_data = 1;
		if (len + (size_t)res + 1 > cap) {
			while (len + (size_t)res + 1 > cap) cap *= 2;
			char *tmp = (char *)realloc(buf, cap);
			if (!tmp) {
				free(buf);
				return NULL;
			}
			buf = tmp;
		}

		memcpy(buf + len, chunk, (size_t)res);
		len += (size_t)res;
		buf[len] = '\0';
	}

	return buf;
}

static char *recv_expected(int connfd, const char *expected) {
	size_t expected_len = strlen(expected);
	size_t cap = expected_len > 0 ? expected_len + 1 : 256;
	size_t len = 0;
	char *buf = (char *)malloc(cap);
	if (!buf) return NULL;
	buf[0] = '\0';

	while (len < expected_len) {
		fd_set rfds;
		struct timeval tv;
		FD_ZERO(&rfds);
		FD_SET(connfd, &rfds);
		tv.tv_sec = 3;
		tv.tv_usec = 0;

		int ready = select(connfd + 1, &rfds, NULL, NULL, &tv);
		if (ready == 0) break;
		if (ready < 0) {
			if (errno == EINTR) continue;
			perror("select");
			free(buf);
			exit(1);
		}

		char chunk[256];
		int res = recv(connfd, chunk, sizeof(chunk), 0);
		if (res < 0) {
			if (errno == EINTR) continue;
			perror("recv");
			free(buf);
			exit(1);
		}
		if (res == 0) break;

		if (len + (size_t)res + 1 > cap) {
			while (len + (size_t)res + 1 > cap) cap *= 2;
			char *tmp = (char *)realloc(buf, cap);
			if (!tmp) {
				free(buf);
				return NULL;
			}
			buf = tmp;
		}

		memcpy(buf + len, chunk, (size_t)res);
		len += (size_t)res;
		buf[len] = '\0';

		if (strstr(buf, expected) != NULL) break;
	}

	return buf;
}

/* Convert "CMD1|CMD2|CMD3" to CRLF-separated wire format. */
static char *build_batch_message(const char *msg) {
	size_t len = strlen(msg);
	size_t cap = len + 3;
	size_t out = 0;
	char *buf = (char *)malloc(cap);
	if (!buf) return NULL;

	for (size_t i = 0; i < len; i++) {
		if (msg[i] == '|') {
			if (out + 2 >= cap) {
				cap *= 2;
				char *tmp = (char *)realloc(buf, cap);
				if (!tmp) {
					free(buf);
					return NULL;
				}
				buf = tmp;
			}
			buf[out++] = '\r';
			buf[out++] = '\n';
		} else {
			if (out + 1 >= cap) {
				cap *= 2;
				char *tmp = (char *)realloc(buf, cap);
				if (!tmp) {
					free(buf);
					return NULL;
				}
				buf = tmp;
			}
			buf[out++] = msg[i];
		}
	}

	if (out < 2 || buf[out - 2] != '\r' || buf[out - 1] != '\n') {
		if (out + 2 >= cap) {
			cap += 2;
			char *tmp = (char *)realloc(buf, cap);
			if (!tmp) {
				free(buf);
				return NULL;
			}
			buf = tmp;
		}
		buf[out++] = '\r';
		buf[out++] = '\n';
	}

	buf[out] = '\0';
	return buf;
}

static int is_length_cmd_token(const char *cmd) {
	if (!cmd) return 0;
	return strcmp(cmd, "SET") == 0 || strcmp(cmd, "RSET") == 0 ||
		   strcmp(cmd, "HSET") == 0 || strcmp(cmd, "SSET") == 0 ||
		   strcmp(cmd, "MOD") == 0 || strcmp(cmd, "RMOD") == 0 ||
		   strcmp(cmd, "HMOD") == 0 || strcmp(cmd, "SMOD") == 0;
}

/* Encode one logical command according to the server's length protocol rules. */
static char *build_wire_message(const char *msg) {
	if (!msg) return NULL;

	if (strchr(msg, '|') != NULL) {
		return build_batch_message(msg);
	}

	const char *p = msg;
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;

	char cmd[16] = {0};
	char key[128] = {0};
	size_t i = 0;

	while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
		if (i + 1 < sizeof(cmd)) cmd[i++] = *p;
		p++;
	}
	cmd[i] = '\0';
	while (*p == ' ' || *p == '\t') p++;

	i = 0;
	while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
		if (i + 1 < sizeof(key)) key[i++] = *p;
		p++;
	}
	key[i] = '\0';
	while (*p == ' ' || *p == '\t') p++;

	if (is_length_cmd_token(cmd) && key[0] != '\0') {
		const char *value = p;
		size_t vlen = strlen(value);
		while (vlen > 0 && (value[vlen - 1] == '\r' || value[vlen - 1] == '\n')) {
			vlen--;
		}

		int header_len = snprintf(NULL, 0, "%s %s %zu\r\n", cmd, key, vlen);
		if (header_len <= 0) return NULL;

		size_t total = (size_t)header_len + vlen;
		char *out = (char *)malloc(total + 1);
		if (!out) return NULL;

		snprintf(out, (size_t)header_len + 1, "%s %s %zu\r\n", cmd, key, vlen);
		memcpy(out + header_len, value, vlen);
		out[total] = '\0';
		return out;
	}

	return build_batch_message(msg);
}

static void run_case(int connfd, const char *msg, const char *expected, const char *case_name) {
	char *wire = build_wire_message(msg);
	if (!wire) {
		printf("==> FAILED -> %s, build message failed\n", case_name);
		exit(1);
	}

	send_msg(connfd, wire, (int)strlen(wire));
	free(wire);

	char *result = recv_expected(connfd, expected);
	if (!result) {
		printf("==> FAILED -> %s, recv failed\n", case_name);
		exit(1);
	}

	if (strcmp(result, expected) == 0) {
		printf("==> PASS -> %s    result -> %s", case_name, result);
	} else {
		printf("==> FAILED -> %s, '%s' != '%s'\n", case_name, result, expected);
		free(result);
		exit(1);
	}
	free(result);
}

static const char *normalize_exist_expected(const char *expected) {
	if (!expected) return NULL;
	if (strcmp(expected, "exist") == 0 || strcmp(expected, "EXIST") == 0) return "EXIST\r\n";
	if (strcmp(expected, "no-exist") == 0 || strcmp(expected, "noexist") == 0 ||
		strcmp(expected, "NO_EXIST") == 0 || strcmp(expected, "NO_EXIST") == 0 ||
		strcmp(expected, "NO EXIST") == 0) return "NO EXIST\r\n";
	return expected;
}

static void run_exists_query(int connfd, const char *key, const char *expected) {
	char line[256];
	if (!key) {
		printf("invalid exists arguments\n");
		exit(1);
	}

	snprintf(line, sizeof(line), "EXIST %s", key);
	if (expected) {
		const char *normalized = normalize_exist_expected(expected);
		run_case(connfd, line, normalized, "EXISTS-CHECK");
		return;
	}

	char *wire = build_wire_message(line);
	if (!wire) {
		printf("==> FAILED -> EXISTS-QUERY, build message failed\n");
		exit(1);
	}
	send_msg(connfd, wire, (int)strlen(wire));
	free(wire);

	char *result = recv_until_idle(connfd, 1000);
	if (!result) {
		printf("==> FAILED -> EXISTS-QUERY, recv failed\n");
		exit(1);
	}
	printf("%s", result);
	free(result);
}

static void run_raw_query(int connfd, const char *command, const char *expected) {
	if (!command) {
		printf("invalid raw command\n");
		exit(1);
	}

	if (expected) {
		run_case(connfd, command, expected, "RAW-CHECK");
		return;
	}

	char *wire = build_wire_message(command);
	if (!wire) {
		printf("==> FAILED -> RAW-QUERY, build message failed\n");
		exit(1);
	}
	send_msg(connfd, wire, (int)strlen(wire));
	free(wire);

	char *result = recv_until_idle(connfd, 1000);
	if (!result) {
		printf("==> FAILED -> RAW-QUERY, recv failed\n");
		exit(1);
	}
	printf("%s", result);
	free(result);
}

static void run_basic_crud_suite(int connfd,
								 const char *prefix,
								 const char *suite_name,
								 const char *key,
								 const char *value1,
								 const char *value2) {
	char cmd[256];
	char expected[256];

	snprintf(cmd, sizeof(cmd), "%sSET %s %s", prefix, key, value1);
	run_case(connfd, cmd, "OK\r\n", suite_name);

	snprintf(cmd, sizeof(cmd), "%sGET %s", prefix, key);
	snprintf(expected, sizeof(expected), "%s\r\n", value1);
	run_case(connfd, cmd, expected, suite_name);

	snprintf(cmd, sizeof(cmd), "%sMOD %s %s", prefix, key, value2);
	run_case(connfd, cmd, "OK\r\n", suite_name);

	snprintf(cmd, sizeof(cmd), "%sGET %s", prefix, key);
	snprintf(expected, sizeof(expected), "%s\r\n", value2);
	run_case(connfd, cmd, expected, suite_name);

	snprintf(cmd, sizeof(cmd), "%sEXIST %s", prefix, key);
	run_case(connfd, cmd, "EXIST\r\n", suite_name);

	snprintf(cmd, sizeof(cmd), "%sDEL %s", prefix, key);
	run_case(connfd, cmd, "OK\r\n", suite_name);

	snprintf(cmd, sizeof(cmd), "%sGET %s", prefix, key);
	run_case(connfd, cmd, "NO EXIST\r\n", suite_name);

	snprintf(cmd, sizeof(cmd), "%sMOD %s %s", prefix, key, value1);
	run_case(connfd, cmd, "NO EXIST\r\n", suite_name);

	snprintf(cmd, sizeof(cmd), "%sEXIST %s", prefix, key);
	run_case(connfd, cmd, "NO EXIST\r\n", suite_name);
}

static void run_array_basic(int connfd) {
	run_basic_crud_suite(connfd, "", "ARRAY-BASIC", "Teacher", "King", "Darren");
}

static void run_rbtree_basic(int connfd) {
	run_basic_crud_suite(connfd, "R", "RBTREE-BASIC", "Teacher", "King", "Darren");
}

static void run_hash_basic(int connfd) {
	run_basic_crud_suite(connfd, "H", "HASH-BASIC", "Teacher", "King", "Darren");
}

static void run_skiplist_basic(int connfd) {
	run_basic_crud_suite(connfd, "S", "SKIPLIST-BASIC", "Teacher", "King", "Darren");
}

/* Cover sequential insertions for the array engine. */
static void run_array_extended(int connfd) {
	static const char *keys[] = {
		"Student1", "Student2", "Student3", "Student4", "Student5",
		"Student6", "Student7", "Student8", "Student9", "Studenta",
		"Studentb", "Studentc", "Studentd", "Studente", "Studentf"
	};
	static const char *values[] = {
		"Shylock1", "Shylock2", "Shylock3", "Shylock4", "Shylock5",
		"Shylock6", "Shylock7", "Shyloc8k", "Shylock9", "Shylocka",
		"Shylockb", "Shylockc", "Shylocd", "Shylocke", "Shylockf"
	};

	char cmd[256];
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		snprintf(cmd, sizeof(cmd), "SET %s %s", keys[i], values[i]);
		run_case(connfd, cmd, "OK\r\n", "ARRAY-EXTENDED");
	}
}

static void run_hash_multiline(int connfd) {
	run_case(connfd, "HSET Student1 Shylock1\nClass2301\n", "OK\r\n", "HASH-MULTILINE-1");
	run_case(connfd, "HSET Student2 Shylock2中国人\n\r在地球活着\n\r", "OK\r\n", "HASH-MULTILINE-2");
	run_case(connfd, "HSET Student3 Shylock3\rClass2301\r", "OK\r\n", "HASH-MULTILINE-3");
	run_case(connfd,
			 "HSET Student4 Shylock4\n"
			 "This project supports snapshot and wal replay.\n"
			 "This case validates long values with embedded newlines.\n",
			 "OK\r\n",
			 "HASH-MULTILINE-LONG");
	run_case(connfd, "HGET Student4",
			 "Shylock4\nThis project supports snapshot and wal replay.\nThis case validates long values with embedded newlines.\n\r\n",
			 "HASH-MULTILINE-GET");
}

static void run_batch_test(int connfd) {
	run_case(connfd,
			 "SET BatchKey1 Value1|GET BatchKey1|DEL BatchKey1",
			 "OK\r\n|Value1\r\n|OK\r\n",
			 "BATCH-3CMD");
}

static void run_rbtree_write_10k(int connfd) {
	const int count = 10000;
	struct timeval tv_begin;
	struct timeval tv_end;
	gettimeofday(&tv_begin, NULL);

	for (int i = 0; i < count; i++) {
		char cmd[128];
		snprintf(cmd, sizeof(cmd), "RSET Teacher%d King%d", i, i);
		run_case(connfd, cmd, "OK\r\n", "RBTREE-WRITE-10K");
	}

	gettimeofday(&tv_end, NULL);
	int time_used = TIME_SUB_MS(tv_end, tv_begin);
	printf("rbtree testcase --> time_used: %d, qps: %d\n",
		   time_used,
		   time_used > 0 ? (count * 1000 / time_used) : 0);
}

static void run_array_bench_10k(int connfd) {
	const int count = 10000;
	struct timeval tv_begin;
	struct timeval tv_end;
	gettimeofday(&tv_begin, NULL);

	for (int i = 0; i < count; i++) {
		run_case(connfd, "SET Teacher King", "OK\r\n", "ARRAY-BENCH");
		run_case(connfd, "GET Teacher", "King\r\n", "ARRAY-BENCH");
		run_case(connfd, "MOD Teacher Darren", "OK\r\n", "ARRAY-BENCH");
		run_case(connfd, "GET Teacher", "Darren\r\n", "ARRAY-BENCH");
		run_case(connfd, "EXIST Teacher", "EXIST\r\n", "ARRAY-BENCH");
		run_case(connfd, "DEL Teacher", "OK\r\n", "ARRAY-BENCH");
		run_case(connfd, "GET Teacher", "NO EXIST\r\n", "ARRAY-BENCH");
		run_case(connfd, "MOD Teacher KING", "NO EXIST\r\n", "ARRAY-BENCH");
		run_case(connfd, "EXIST Teacher", "NO EXIST\r\n", "ARRAY-BENCH");
	}

	gettimeofday(&tv_end, NULL);
	int time_used = TIME_SUB_MS(tv_end, tv_begin);
	printf("array testcase --> time_used: %d, qps: %d\n",
		   time_used,
		   time_used > 0 ? (count * 9 * 1000 / time_used) : 0);
}

static void run_rbtree_bench_100k(int connfd) {
	const int total = 100000;
	struct timeval tv_begin;
	struct timeval tv_end;
	gettimeofday(&tv_begin, NULL);

	for (int i = 0; i < total; i++) {
		char cmd[128];
		snprintf(cmd, sizeof(cmd), "RSET key%d value%d", i, i);
		run_case(connfd, cmd, "OK\r\n", "RBTREE-BENCH-SET");
	}

	for (int i = 0; i < total; i++) {
		char cmd[128];
		char expected[128];
		snprintf(cmd, sizeof(cmd), "RGET key%d", i);
		snprintf(expected, sizeof(expected), "value%d\r\n", i);
		run_case(connfd, cmd, expected, "RBTREE-BENCH-GET");
	}

	for (int i = 0; i < total; i++) {
		char cmd[128];
		snprintf(cmd, sizeof(cmd), "RDEL key%d", i);
		run_case(connfd, cmd, "OK\r\n", "RBTREE-BENCH-DEL");
	}

	gettimeofday(&tv_end, NULL);
	int time_used = TIME_SUB_MS(tv_end, tv_begin);
	int total_ops = total * 3;
	printf("[RBTree Test] ops=%d time=%d ms QPS=%d\n",
		   total_ops,
		   time_used,
		   time_used > 0 ? (total_ops * 1000 / time_used) : 0);
}

static int connect_tcpserver(const char *ip, unsigned short port) {
	int connfd = socket(AF_INET, SOCK_STREAM, 0);
	if (connfd < 0) {
		perror("socket");
		return -1;
	}

	struct sockaddr_in server_addr;
	memset(&server_addr, 0, sizeof(server_addr));
	server_addr.sin_family = AF_INET;
	server_addr.sin_addr.s_addr = inet_addr(ip);
	server_addr.sin_port = htons(port);

	if (connect(connfd, (struct sockaddr *)&server_addr, sizeof(server_addr)) != 0) {
		perror("connect");
		close(connfd);
		return -1;
	}

	return connfd;
}

static void print_usage(const char *prog) {
	printf("Usage:\n");
	printf("  %s <ip> <port> <mode>\n", prog);
	printf("  %s <ip> <port> exists <key> [exist|no-exist]\n", prog);
	printf("  %s <ip> <port> raw <command> [expected]\n", prog);
	printf("Modes:\n");
	for (size_t i = 0; i < sizeof(g_modes) / sizeof(g_modes[0]); i++) {
		printf("  %d | %-18s %s\n", g_modes[i].id, g_modes[i].name, g_modes[i].desc);
	}
}

static int parse_mode(const char *arg) {
	if (!arg) return -1;

	for (size_t i = 0; i < sizeof(g_modes) / sizeof(g_modes[0]); i++) {
		char idbuf[16];
		snprintf(idbuf, sizeof(idbuf), "%d", g_modes[i].id);
		if (strcmp(arg, idbuf) == 0 || strcmp(arg, g_modes[i].name) == 0) {
			return g_modes[i].id;
		}
	}

	return -1;
}

static void run_mode(int connfd, int mode) {
	printf("testcase is start\n");

	switch (mode) {
	case 0:
		run_rbtree_basic(connfd);
		break;
	case 1:
		run_rbtree_write_10k(connfd);
		break;
	case 2:
		run_array_bench_10k(connfd);
		break;
	case 3:
		run_hash_multiline(connfd);
		break;
	case 4:
		run_array_extended(connfd);
		break;
	case 5:
		run_batch_test(connfd);
		break;
	case 6:
		run_rbtree_bench_100k(connfd);
		break;
	case 7:
		run_hash_basic(connfd);
		break;
	case 8:
		run_skiplist_basic(connfd);
		break;
	case 9:
		run_array_basic(connfd);
		run_rbtree_basic(connfd);
		run_hash_basic(connfd);
		run_skiplist_basic(connfd);
		break;
	default:
		print_usage("testcase");
		exit(1);
	}
}

int main(int argc, char *argv[]) {
	if (argc < 4) {
		print_usage(argv[0]);
		return 1;
	}

	const char *ip = argv[1];
	int port = atoi(argv[2]);
	int connfd = connect_tcpserver(ip, (unsigned short)port);
	if (connfd < 0) {
		return 1;
	}

	if (strcmp(argv[3], "exists") == 0) {
		if (argc != 5 && argc != 6) {
			print_usage(argv[0]);
			close(connfd);
			return 1;
		}
		run_exists_query(connfd, argv[4], argc == 6 ? argv[5] : NULL);
		close(connfd);
		return 0;
	}

	if (strcmp(argv[3], "raw") == 0) {
		if (argc != 5 && argc != 6) {
			print_usage(argv[0]);
			close(connfd);
			return 1;
		}
		run_raw_query(connfd, argv[4], argc == 6 ? argv[5] : NULL);
		close(connfd);
		return 0;
	}

	int mode = parse_mode(argv[3]);
	if (port <= 0 || mode < 0) {
		print_usage(argv[0]);
		close(connfd);
		return 1;
	}

	run_mode(connfd, mode);
	close(connfd);
	return 0;
}
