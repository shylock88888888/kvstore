


#include <stdio.h>
#include <stdlib.h>
#include <string.h>


#include "kvstore.h"
#if USE_RBTREE_NODE_POOL
static kvs_memloop_t *rbtree_node_pool = NULL;
static int rbtree_pool_on = 0;
#endif

/*
 * rbtree engine 维护有序 KV，红黑树旋转和 fixup 只负责平衡结构。
 * 模块对外仍遵循 set/get/del/mod/exist 的统一返回值约定。
 */

static int rbtree_foreach_node(kvs_rbtree_t *inst,
                               rbtree_node *node,
                               int (*cb)(const char *, const char *, const char *, void *),
                               void *ud);
static inline rbtree_node *rbtree_node_alloc(void);
static inline void rbtree_node_free(rbtree_node *n);




rbtree_node *rbtree_mini(rbtree *T, rbtree_node *x) {
	while (x->left != T->nil) {
		x = x->left;
	}
	return x;
}

rbtree_node *rbtree_maxi(rbtree *T, rbtree_node *x) {
	while (x->right != T->nil) {
		x = x->right;
	}
	return x;
}

rbtree_node *rbtree_successor(rbtree *T, rbtree_node *x) {
	rbtree_node *y = x->parent;

	if (x->right != T->nil) {
		return rbtree_mini(T, x->right);
	}

	while ((y != T->nil) && (x == y->right)) {
		x = y;
		y = y->parent;
	}
	return y;
}


void rbtree_left_rotate(rbtree *T, rbtree_node *x) {

	rbtree_node *y = x->right;

	x->right = y->left;
	if (y->left != T->nil) {
		y->left->parent = x;
	}

	y->parent = x->parent;
	if (x->parent == T->nil) {
		T->root = y;
	} else if (x == x->parent->left) {
		x->parent->left = y;
	} else {
		x->parent->right = y;
	}

	y->left = x;
	x->parent = y;
}


void rbtree_right_rotate(rbtree *T, rbtree_node *y) {

	rbtree_node *x = y->left;

	y->left = x->right;
	if (x->right != T->nil) {
		x->right->parent = y;
	}

	x->parent = y->parent;
	if (y->parent == T->nil) {
		T->root = x;
	} else if (y == y->parent->right) {
		y->parent->right = x;
	} else {
		y->parent->left = x;
	}

	x->right = y;
	y->parent = x;
}

void rbtree_insert_fixup(rbtree *T, rbtree_node *z) {

	/*
	 * 插入修复保持红黑树约束：根为黑色、红节点不能有红子节点、
	 * 任一路径黑高一致。这里沿用 CLRS 的三类情况处理。
	 */
	while (z->parent->color == RED) {
		if (z->parent == z->parent->parent->left) {
			rbtree_node *y = z->parent->parent->right;
			if (y->color == RED) {
				z->parent->color = BLACK;
				y->color = BLACK;
				z->parent->parent->color = RED;

				z = z->parent->parent;
			} else {

				if (z == z->parent->right) {
					z = z->parent;
					rbtree_left_rotate(T, z);
				}

				z->parent->color = BLACK;
				z->parent->parent->color = RED;
				rbtree_right_rotate(T, z->parent->parent);
			}
		}else {
			rbtree_node *y = z->parent->parent->left;
			if (y->color == RED) {
				z->parent->color = BLACK;
				y->color = BLACK;
				z->parent->parent->color = RED;

				z = z->parent->parent;
			} else {
				if (z == z->parent->left) {
					z = z->parent;
					rbtree_right_rotate(T, z);
				}

				z->parent->color = BLACK;
				z->parent->parent->color = RED;
				rbtree_left_rotate(T, z->parent->parent);
			}
		}
		
	}

	T->root->color = BLACK;
}


void rbtree_insert(rbtree *T, rbtree_node *z) {

	rbtree_node *y = T->nil;
	rbtree_node *x = T->root;

	while (x != T->nil) {
		y = x;
#if ENABLE_KEY_CHAR

		if (strcmp(z->key, x->key) < 0) {
			x = x->left;
		} else if (strcmp(z->key, x->key) > 0) {
			x = x->right;
		} else {
			return ;
		}

#else
		if (z->key < x->key) {
			x = x->left;
		} else if (z->key > x->key) {
			x = x->right;
		} else { // 已存在
			return ;
		}
#endif
	}

	z->parent = y;
	if (y == T->nil) {
		T->root = z;
#if ENABLE_KEY_CHAR
	} else if (strcmp(z->key, y->key) < 0) {
#else
	} else if (z->key < y->key) {
#endif
		y->left = z;
	} else {
		y->right = z;
	}

	z->left = T->nil;
	z->right = T->nil;
	z->color = RED;

	rbtree_insert_fixup(T, z);
}

void rbtree_delete_fixup(rbtree *T, rbtree_node *x) {

	/*
	 * 删除黑节点可能破坏黑高，fixup 通过兄弟节点颜色和旋转把额外黑色
	 * 向上转移或消除。
	 */
	while ((x != T->root) && (x->color == BLACK)) {
		if (x == x->parent->left) {

			rbtree_node *w= x->parent->right;
			if (w->color == RED) {
				w->color = BLACK;
				x->parent->color = RED;

				rbtree_left_rotate(T, x->parent);
				w = x->parent->right;
			}

			if ((w->left->color == BLACK) && (w->right->color == BLACK)) {
				w->color = RED;
				x = x->parent;
			} else {

				if (w->right->color == BLACK) {
					w->left->color = BLACK;
					w->color = RED;
					rbtree_right_rotate(T, w);
					w = x->parent->right;
				}

				w->color = x->parent->color;
				x->parent->color = BLACK;
				w->right->color = BLACK;
				rbtree_left_rotate(T, x->parent);

				x = T->root;
			}

		} else {

			rbtree_node *w = x->parent->left;
			if (w->color == RED) {
				w->color = BLACK;
				x->parent->color = RED;
				rbtree_right_rotate(T, x->parent);
				w = x->parent->left;
			}

			if ((w->left->color == BLACK) && (w->right->color == BLACK)) {
				w->color = RED;
				x = x->parent;
			} else {

				if (w->left->color == BLACK) {
					w->right->color = BLACK;
					w->color = RED;
					rbtree_left_rotate(T, w);
					w = x->parent->left;
				}

				w->color = x->parent->color;
				x->parent->color = BLACK;
				w->left->color = BLACK;
				rbtree_right_rotate(T, x->parent);

				x = T->root;
			}

		}
	}

	x->color = BLACK;
}

rbtree_node *rbtree_delete(rbtree *T, rbtree_node *z) {

	rbtree_node *y = T->nil;
	rbtree_node *x = T->nil;

	if ((z->left == T->nil) || (z->right == T->nil)) {
		y = z;
	} else {
		y = rbtree_successor(T, z);
	}

	if (y->left != T->nil) {
		x = y->left;
	} else if (y->right != T->nil) {
		x = y->right;
	}

	x->parent = y->parent;
	if (y->parent == T->nil) {
		T->root = x;
	} else if (y == y->parent->left) {
		y->parent->left = x;
	} else {
		y->parent->right = x;
	}

	if (y != z) {
#if ENABLE_KEY_CHAR

		void *tmp = z->key;
		z->key = y->key;
		y->key = tmp;

		tmp = z->value;
		z->value= y->value;
		y->value = tmp;

#else
		z->key = y->key;
		z->value = y->value;
#endif
	}

	if (y->color == BLACK) {
		rbtree_delete_fixup(T, x);
	}

	return y;
}

rbtree_node *rbtree_search(rbtree *T, KEY_TYPE key) {

	rbtree_node *node = T->root;
	while (node != T->nil) {
#if ENABLE_KEY_CHAR

		if (strcmp(key, node->key) < 0) {
			node = node->left;
		} else if (strcmp(key, node->key) > 0) {
			node = node->right;
		} else {
			return node;
		}

#else
		if (key < node->key) {
			node = node->left;
		} else if (key > node->key) {
			node = node->right;
		} else {
			return node;
		}	
#endif
	}
	return T->nil;
}


void rbtree_traversal(rbtree *T, rbtree_node *node) {
	if (node != T->nil) {
		rbtree_traversal(T, node->left);
#if ENABLE_KEY_CHAR
		printf("key:%s, value:%s\n", node->key, (char *)node->value);
#else
		printf("key:%d, color:%d\n", node->key, node->color);
#endif
		rbtree_traversal(T, node->right);
	}
}


typedef struct _rbtree kvs_rbtree_t; 

kvs_rbtree_t global_rbtree;

int kvs_rbtree_create(kvs_rbtree_t *inst) {

	if (inst == NULL) return 1;

	inst->nil = (rbtree_node*)kvs_malloc(sizeof(rbtree_node));
	inst->nil->color = BLACK;
	inst->root = inst->nil;

	return 0;

}

void kvs_rbtree_destory(kvs_rbtree_t *inst) {

	if (inst == NULL) return ;

	while (inst->root != inst->nil) {
    rbtree_node *mini = rbtree_mini(inst, inst->root);
    rbtree_node *cur = rbtree_delete(inst, mini);

#if ENABLE_KEY_CHAR
    if (cur->key)   kvs_free(cur->key);
    if (cur->value) kvs_free(cur->value);
#endif
    rbtree_node_free(cur);
	}


	rbtree_node_free(inst->nil);


	return ;

}


int kvs_rbtree_set(kvs_rbtree_t *inst, char *key, char *value) {

	if (!inst || !key || !value) return -1;
	if (rbtree_search(inst, key) != inst->nil) return 1;

	rbtree_node *node = rbtree_node_alloc();
	if (!node) return -2;
	memset(node, 0, sizeof(*node));

	node->key = kvs_malloc(strlen(key) + 1);
	if (!node->key) {
		rbtree_node_free(node);
		return -2;
	}
 	memset(node->key, 0, strlen(key) + 1);
	strcpy(node->key, key);
	
	node->value = kvs_malloc(strlen(value) + 1);
	if (!node->value) {
		kvs_free(node->key);
		rbtree_node_free(node);
		return -2;
	}
	memset(node->value, 0, strlen(value) + 1);
	strcpy(node->value, value);

	rbtree_insert(inst, node);

	return 0;
}


char* kvs_rbtree_get(kvs_rbtree_t *inst, char *key)  {

	if (!inst || !key) return NULL;
	rbtree_node *node = rbtree_search(inst, key);
	if (!node) return NULL; // 不存在
	if (node == inst->nil) return NULL;

	return node->value;
	
}

int kvs_rbtree_del(kvs_rbtree_t *inst, char *key) {

	if (!inst || !key) return -1;

	rbtree_node *node = rbtree_search(inst, key);
	if (!node || node == inst->nil) return 1; // 不存在
	
	rbtree_node *cur = rbtree_delete(inst, node);
#if ENABLE_KEY_CHAR
    if (cur->key)   kvs_free(cur->key);
    if (cur->value) kvs_free(cur->value);
#endif
	rbtree_node_free(cur);
	return 0;
}

int kvs_rbtree_mod(kvs_rbtree_t *inst, char *key, char *value) {

	if (!inst || !key || !value) return -1;

	rbtree_node *node = rbtree_search(inst, key);
	if (!node) return 1; // 不存在
	if (node == inst->nil) return 1;
	
	char *new_value = kvs_malloc(strlen(value) + 1);
	if (!new_value) return -2;
	
	memset(new_value, 0, strlen(value) + 1);
	strcpy(new_value, value);
	kvs_free(node->value);
	node->value = new_value;

	return 0;

}

int kvs_rbtree_exist(kvs_rbtree_t *inst, char *key) {

	if (!inst || !key) return -1;

	rbtree_node *node = rbtree_search(inst, key);
	if (!node) return 1; // 不存在
	if (node == inst->nil) return 1;

	return 0;
}


static int rbtree_foreach_node(kvs_rbtree_t *inst, 
                               rbtree_node *node,
                               int (*cb)(const char *, const char *, const char *, void *),
                               void *ud) {

    if (node == inst->nil) {
        return 0;
    }

    if (rbtree_foreach_node(inst, node->left, cb, ud) != 0) {
        return -1;
    }


#if ENABLE_KEY_CHAR
    /*
     * dump 时使用 RSET，恢复时 dispatcher 能明确路由回 rbtree engine。
     */
    if (cb("RSET", node->key, (char*)node->value, ud) != 0) {
        return -1;
    }
#else
    char buf[32];
    snprintf(buf, sizeof(buf), "%d", node->key);
    if (cb("RSET", buf, (char*)node->value, ud) != 0) {
        return -1;
    }
#endif
    if (rbtree_foreach_node(inst, node->right, cb, ud) != 0) {
        return -1;
    }

    return 0;
}
int rbtree_foreach(kvs_rbtree_t *inst,
                        int (*cb)(const char *cmd, const char *key, const char *value, void *ud),
                        void *ud) {

    if (!inst || !cb) return -1;

    return rbtree_foreach_node(inst, inst->root, cb, ud);
}





// 内存池
#if USE_RBTREE_NODE_POOL
int kvs_rbtree_pool_init(size_t prealloc) {
    rbtree_node_pool =
        kvs_memloop_create(sizeof(rbtree_node), prealloc);
    return rbtree_node_pool ? 0 : -1;
}

void kvs_rbtree_pool_destroy(void) {
    if (rbtree_node_pool) {
        kvs_memloop_dump("rbtree-node-pool", rbtree_node_pool);
        kvs_memloop_destroy(rbtree_node_pool);
        rbtree_node_pool = NULL;
    }
}

void kvs_rbtree_pool_enable(int on) {
    rbtree_pool_on = on;
}

int kvs_rbtree_pool_enabled(void) {
    return rbtree_pool_on;
}
#endif
static inline rbtree_node *rbtree_node_alloc(void) {
#if USE_RBTREE_NODE_POOL
    if (rbtree_pool_on && rbtree_node_pool) {
        return kvs_memloop_alloc(rbtree_node_pool);
    }
#endif
    return kvs_malloc(sizeof(rbtree_node));
}

static inline void rbtree_node_free(rbtree_node *n) {
#if USE_RBTREE_NODE_POOL
    if (rbtree_pool_on && rbtree_node_pool) {
        kvs_memloop_free(rbtree_node_pool, n);
        return;
    }
#endif
    kvs_free(n);
}
