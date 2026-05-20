

#include "kvstore.h"


/*
 * array engine 使用固定大小数组保存 KV，适合最简单的功能验证路径。
 * 该模块只维护自身数据结构，不负责协议解析、WAL 或网络 I/O。
 */

kvs_array_t global_array = {0};

int kvs_array_create(kvs_array_t *inst) {

	if (!inst) return -1;
	if (inst->table) {
		printf("table has alloc\n");
		return -1;
	}	
	inst->table = kvs_malloc(KVS_ARRAY_SIZE * sizeof(kvs_array_item_t));
	if (!inst->table) {
		return -1;
	}
	memset(inst->table, 0, KVS_ARRAY_SIZE * sizeof(kvs_array_item_t));

	inst->total = 0;

	return 0;
}

void kvs_array_destory(kvs_array_t *inst) {

	if (!inst) return ;

	if (inst->table) {
		for (int i = 0; i < inst->total; i++) {
			if (inst->table[i].key) {
				kvs_free(inst->table[i].key);
			}
			if (inst->table[i].value) {
				kvs_free(inst->table[i].value);
			}
		}
		kvs_free(inst->table);
		inst->table = NULL;
	}

}


/*
 * 返回值：<0 表示错误；=0 表示成功；>0 表示已存在
 */

int kvs_array_set(kvs_array_t *inst, char *key, char *value) {

	if (inst == NULL || key == NULL || value == NULL) return -1;
	if (inst->total == KVS_ARRAY_SIZE) return -1;

	char *str = kvs_array_get(inst, key);
	if (str) {
		return 1;
	}

	char *kcopy = kvs_malloc(strlen(key) + 1);
	if (kcopy == NULL) return -2;
	memcpy(kcopy, key, strlen(key) + 1);

	char *kvalue = kvs_malloc(strlen(value) + 1);
	if (kvalue == NULL) {
		kvs_free(kcopy);
		return -2;
	}
	memcpy(kvalue, value, strlen(value) + 1);

	int i = 0;
	for (i = 0;i < inst->total;i ++) {
		if (inst->table[i].key == NULL) {
			
			inst->table[i].key = kcopy;
			inst->table[i].value = kvalue;
			inst->total ++;
			
			return 0;
		}
	}

	if (i == inst->total && i < KVS_ARRAY_SIZE) {

		inst->table[i].key = kcopy;
		inst->table[i].value = kvalue;
		inst->total ++;
	}

	return 0;
}

char* kvs_array_get(kvs_array_t *inst, char *key) {

	if (inst == NULL || key == NULL) return NULL;

	int i = 0;
	for (i = 0;i < inst->total;i ++) {
		if (inst->table[i].key == NULL) {
			continue;
		}

		if (strcmp(inst->table[i].key, key) == 0) {
			return inst->table[i].value;
		}
	}

	return NULL;
}


/*
 * 返回值：<0 表示错误；=0 表示成功；>0 表示不存在
 */

int kvs_array_del(kvs_array_t *inst, char *key) {

	if (inst == NULL || key == NULL) return -1;

	int i = 0;
	for (i = 0;i < inst->total;i ++) {

		if (inst->table[i].key && strcmp(inst->table[i].key, key) == 0) {

			int last = inst->total - 1;
			while (last >= 0 && inst->table[last].key == NULL) {
				last--;
			}
			if (last < 0) {
				return -1;
			}

			kvs_free(inst->table[i].key);
			kvs_free(inst->table[i].value);
			if (i != last) {
				inst->table[i] = inst->table[last];
			}
			inst->table[last].key = NULL;
			inst->table[last].value = NULL;
			inst->total--;

			return 0;
		}
	}

	return i;
}


/*
 * 返回值：<0 表示错误；=0 表示成功；>0 表示不存在
 */

int kvs_array_mod(kvs_array_t *inst, char *key, char *value) {

	if (inst == NULL || key == NULL || value == NULL) return -1;
// array 为空，返回一个非 0 值表示 key 不存在
	if (inst->total == 0) {
		return KVS_ARRAY_SIZE;
	}
	

	int i = 0;
	for (i = 0;i < inst->total;i ++) {

		if (inst->table[i].key == NULL) {
			continue;
		}

		if (strcmp(inst->table[i].key, key) == 0) {

			char *kvalue = kvs_malloc(strlen(value) + 1);
			if (kvalue == NULL) return -2;
			memcpy(kvalue, value, strlen(value) + 1);

			kvs_free(inst->table[i].value);
			inst->table[i].value = kvalue;

			return 0;
		}

	}

	return i;
}


/*
 * 返回值：0 表示存在；1 表示不存在
 */
int kvs_array_exist(kvs_array_t *inst, char *key) {

	if (!inst || !key) return -1;
	
	char *str = kvs_array_get(inst, key);
	if (!str) {
		return 1;
	}
	return 0;
}

int array_foreach(kvs_array_t *inst,kvs_foreach_cb cb, void *ud) {
    if (!cb) return -1;

    /*
     * dump 时使用 ASET，恢复时 dispatcher 能明确路由回 array engine。
     */
    for (int i = 0; i < inst->total; i++) {
        if (inst->table[i].key != NULL) {
            if (cb("ASET",
                   inst->table[i].key,
                   inst->table[i].value,
                   ud) != 0) {
                return -1;
            }
        }
    }
    return 0;
}
