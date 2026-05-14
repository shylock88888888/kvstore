#ifndef __KVS_DISPATCHER_H__
#define __KVS_DISPATCHER_H__

#include "engine.h"
#include "protocol.h"

int kvs_dispatch_command(const command_t *command,
                         const kvs_engine_t *default_engine,
                         char *response,
                         int response_size);

#endif
