#include "session.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "kvstore.h"
#include "protocol.h"
#include "error.h"

/*
 * session 层承接三种网络后端的公共请求处理逻辑：
 * 负责从读缓冲区切出完整命令、处理 length-style value、按来源选择回放入口，
 * 并把成功写命令交给复制回调。网络后端只维护 fd 和 I/O 状态。
 */

#ifndef KVS_SNAPSHOT_INTERVAL_SECONDS
#define KVS_SNAPSHOT_INTERVAL_SECONDS 60
#endif

static time_t g_last_snapshot_time = 0;

int kvs_session_is_number_string(const char *s) {
	if (!s || !*s) return 0;

	while (*s) {
		if (!isdigit((unsigned char)*s)) return 0;
		s++;
	}

	return 1;
}

int kvs_session_is_length_command(const char *cmd) {
	return protocol_command_is_length_name(cmd);
}

int kvs_session_is_write_command_line(const char *buf, int len) {
	char name[16];
	int i = 0;

	if (!buf || len <= 0) return 0;

	while (i < len && buf[i] != ' ' && buf[i] != '\t' && buf[i] != '\r' && buf[i] != '\n') {
		if (i + 1 >= (int)sizeof(name)) return 0;
		name[i] = buf[i];
		i++;
	}
	if (i == 0) return 0;

	name[i] = '\0';
	return protocol_command_is_write(protocol_command_type(name));
}

static int append_response(kvs_session_t *session, int *resp_len, const char *local_resp, int one_len) {
	int copy_len = one_len;

	if (one_len <= 0) return 0;

	/*
	 * 单次 recv 可能包含多条命令，旧协议用 '|' 拼接多条响应，保持客户端兼容。
	 */
	if (*resp_len > 0 && *resp_len + 1 < KVS_MAX_LINE_LENGTH) {
		session->wbuffer[(*resp_len)++] = '|';
	}
	if (*resp_len + copy_len >= KVS_MAX_LINE_LENGTH) {
		copy_len = KVS_MAX_LINE_LENGTH - *resp_len - 1;
	}
	if (copy_len > 0) {
		memcpy(session->wbuffer + *resp_len, local_resp, (size_t)copy_len);
		*resp_len += copy_len;
		session->wbuffer[*resp_len] = '\0';
	}

	return 0;
}

static int is_successful_write_response(const char *header,
                                        int header_len,
                                        const char *local_resp,
                                        int one_len) {
	if (!kvs_session_is_write_command_line(header, header_len)) return 0;
	if (!local_resp || one_len < 4) return 0;

	return kvs_resp_is_ok(local_resp, one_len);
}

static int should_replicate_successful_write(kvs_session_t *session,
                                             const char *header,
                                             int header_len,
                                             const char *local_resp,
                                             int one_len) {
	if (!session->replicate_writes || !session->replicate) return 0;
	return is_successful_write_response(header, header_len, local_resp, one_len);
}

static void maybe_snapshot_after_write(int did_write, request_source_t source) {
	time_t now;

	/*
	 * 自动 Snapshot 只由客户端写触发。WAL/Snapshot/Replication 回放阶段不能再
	 * 触发 Snapshot，否则可能在恢复过程中截断 WAL 或写入中间状态。
	 */
	if (!did_write) return;
	if (source != REQUEST_FROM_CLIENT) return;

	now = time(NULL);
	if (now == (time_t)-1) return;

	if (g_last_snapshot_time == 0) {
		g_last_snapshot_time = now;
		return;
	}

	if (now - g_last_snapshot_time >= KVS_SNAPSHOT_INTERVAL_SECONDS) {
		if (snapshot_save("snapshot.db") == 0) {
			g_last_snapshot_time = now;
		} else {
			kvs_log_warn("snapshot", "自动 Snapshot 保存失败");
		}
	}
}

static int execute_line_command(kvs_session_t *session, char *header, int header_len, char *response) {
	switch (session->source) {
	case REQUEST_FROM_CLIENT:
		return session->handler(header, header_len, response);
	case REQUEST_FROM_WAL:
		return kvs_protocol_wal(header, header_len, response);
	case REQUEST_FROM_SNAPSHOT:
		return kvs_protocol_snapshot(header, header_len, response);
	case REQUEST_FROM_REPLICATION:
		return kvs_protocol_replication(header, header_len, response);
	default:
		return session->handler(header, header_len, response);
	}
}

int kvs_session_process(kvs_session_t *session) {
	int offset = 0;
	int resp_len = 0;
	int did_write = 0;

	if (!session || !session->rbuffer || !session->rlength ||
	    !session->wbuffer || !session->wlength || !session->handler) {
		return -1;
	}

	while (offset < *session->rlength) {
		char *nl = NULL;
		int header_len = 0;
		char header[KVS_MAX_LINE_LENGTH];
		char header_copy[KVS_MAX_LINE_LENGTH];
		char *cmd = NULL;
		char *key = NULL;
		char *len_str = NULL;
		char *extra = NULL;

		while (offset < *session->rlength &&
		       (session->rbuffer[offset] == '\n' || session->rbuffer[offset] == '\r')) {
			offset++;
		}
		if (offset >= *session->rlength) break;

		/*
		 * 没有换行说明当前缓冲区里还不是完整命令，保留未消费数据等待下一次 I/O。
		 */
		nl = memchr(session->rbuffer + offset, '\n', (size_t)(*session->rlength - offset));
		if (!nl) break;

		header_len = (int)(nl - (session->rbuffer + offset));
		if (header_len > 0 && session->rbuffer[offset + header_len - 1] == '\r') {
			header_len--;
		}
		if (header_len <= 0) {
			offset = (int)(nl - session->rbuffer) + 1;
			continue;
		}

		if (header_len >= KVS_MAX_LINE_LENGTH) {
			header_len = KVS_MAX_LINE_LENGTH - 1;
		}
		memcpy(header, session->rbuffer + offset, (size_t)header_len);
		header[header_len] = '\0';

		/*
		 * RESETALL 只出现在复制全量同步流中，slave 先清空本地状态，再接收 master
		 * dump 出来的全量数据。
		 */
		if (!session->send_response && strcmp(header, "RESETALL") == 0) {
			if (kvs_reset_all_state() != 0) {
				return -1;
			}
			offset = (int)(nl - session->rbuffer) + 1;
			continue;
		}

		memcpy(header_copy, header, (size_t)header_len + 1);
		cmd = strtok(header_copy, " ");
		key = strtok(NULL, " ");
		len_str = strtok(NULL, " ");
		extra = strtok(NULL, " ");

		if (cmd && key && len_str && !extra &&
		    kvs_session_is_number_string(len_str) &&
		    kvs_session_is_length_command(cmd)) {
			int vlen = atoi(len_str);
			int value_start = (int)(nl - session->rbuffer) + 1;
			int raw_len = 0;
			char *value = NULL;

			/*
			 * length-style value 可能跨多次网络读取。数据未到齐时不能提前执行，
			 * 否则 WAL/复制中的 value 会被截断。
			 */
			if (value_start + vlen > *session->rlength) {
				break;
			}

			raw_len = value_start + vlen - offset;

			value = (char *)malloc((size_t)vlen + 1);
			if (!value) return -1;
			memcpy(value, session->rbuffer + value_start, (size_t)vlen);
			value[vlen] = '\0';

			char local_resp[KVS_MAX_LINE_LENGTH] = {0};
			int one_len = kvs_protocol_len_from(cmd, key, value, vlen, local_resp, session->source);
			if (session->send_response) {
				append_response(session, &resp_len, local_resp, one_len);
			}
			if (is_successful_write_response(header, header_len, local_resp, one_len)) {
				did_write = 1;
			}
			if (should_replicate_successful_write(session, header, header_len, local_resp, one_len)) {
				session->replicate(session->rbuffer + offset, raw_len, 0);
			}
			free(value);

			offset = value_start + vlen;
			while (offset < *session->rlength &&
			       (session->rbuffer[offset] == '\n' || session->rbuffer[offset] == '\r')) {
				offset++;
			}
			continue;
		}

		int raw_len = (int)(nl - (session->rbuffer + offset)) + 1;
		char local_resp[KVS_MAX_LINE_LENGTH] = {0};
		int one_len = execute_line_command(session, header, header_len, local_resp);
		if (session->send_response) {
			append_response(session, &resp_len, local_resp, one_len);
		}
		if (is_successful_write_response(header, header_len, local_resp, one_len)) {
			did_write = 1;
		}
		if (should_replicate_successful_write(session, header, header_len, local_resp, one_len)) {
			session->replicate(session->rbuffer + offset, raw_len, 0);
		}

		offset = (int)(nl - session->rbuffer) + 1;
	}

	if (offset > 0) {
		/*
		 * 只移除已经完整处理的字节；半包留在缓冲区头部，下一次 recv 后继续解析。
		 */
		int remain = *session->rlength - offset;
		if (remain > 0) {
			memmove(session->rbuffer, session->rbuffer + offset, (size_t)remain);
		}
		*session->rlength = remain;
	}

	*session->wlength = resp_len;
	maybe_snapshot_after_write(did_write, session->source);
	return resp_len;
}
