



#ifndef __SERVER_H__
#define __SERVER_H__

#define BUFFER_LENGTH		65536

#define ENABLE_KVSTORE		1


/**
 * @brief Reactor 连接回调类型。
 * @param fd 触发事件的文件描述符。
 * @return 成功返回非负值，失败返回负值。
 */
typedef int (*RCALLBACK)(int fd);

/**
 * @brief 连接在复制协议中的角色。
 */
typedef enum {
    CONN_CLIENT = 0,
    CONN_SLAVE  = 1
} conn_type_t;

/**
 * @brief Reactor 后端的连接状态。
 *
 * 读写缓冲区由事件循环维护，业务处理只通过 kvs_request/kvs_response
 * 消费或填充缓冲区，避免网络后端直接依赖具体存储引擎。
 */
struct conn {
	int fd;

	char rbuffer[BUFFER_LENGTH];
	int rlength;

	char wbuffer[BUFFER_LENGTH];
	int wlength;
	int write_pending;

	RCALLBACK send_callback;

	union {
		RCALLBACK recv_callback;
		RCALLBACK accept_callback;
	} r_action;

	int status;
	conn_type_t type; 
};
#if ENABLE_KVSTORE
/**
 * @brief 处理连接读缓冲区中的 KV 请求。
 * @param c Reactor 连接对象。
 * @return 成功返回处理后的响应长度或 0，失败返回负值。
 */
int kvs_request(struct conn *c);

/**
 * @brief 在发送前处理连接写缓冲区。
 * @param c Reactor 连接对象。
 * @return 当前实现返回 0，保留给后续响应过滤或统计。
 */
int kvs_response(struct conn *c);
#endif
#endif


