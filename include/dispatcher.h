#ifndef __KVS_DISPATCHER_H__
#define __KVS_DISPATCHER_H__

#include "engine.h"
#include "protocol.h"

/**
 * @brief 命令来源。
 *
 * 来源用于区分客户端请求、WAL 回放、Snapshot 加载和复制流。当前 dispatcher
 * 执行语义一致，保留该字段是为了后续扩展不同来源的一致性策略。
 */
typedef enum request_source {
	REQUEST_FROM_CLIENT = 0,
	REQUEST_FROM_WAL,
	REQUEST_FROM_SNAPSHOT,
	REQUEST_FROM_REPLICATION
} request_source_t;

/**
 * @brief 执行已解析命令，并根据命令前缀选择目标 engine。
 * @param command protocol 层解析出的命令。
 * @param default_engine 无前缀命令使用的默认 engine。
 * @param response 输出协议响应。
 * @param response_size response 缓冲区长度。
 * @param source 命令来源。
 * @return 响应长度；参数非法或执行失败按现有协议返回错误响应或负值。
 */
int kvs_dispatch_command_from(const command_t *command,
                              const kvs_engine_t *default_engine,
                              char *response,
                              int response_size,
                              request_source_t source);

/**
 * @brief 以客户端请求来源执行命令。
 * @param command protocol 层解析出的命令。
 * @param default_engine 无前缀命令使用的默认 engine。
 * @param response 输出协议响应。
 * @param response_size response 缓冲区长度。
 * @return 响应长度；参数非法或执行失败按现有协议返回错误响应或负值。
 */
int kvs_dispatch_command(const command_t *command,
                         const kvs_engine_t *default_engine,
                         char *response,
                         int response_size);

#endif
