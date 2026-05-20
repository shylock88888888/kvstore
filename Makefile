CC ?= gcc

BACKEND ?= reactor

SRC_DIR := src
INC_DIR := include
TEST_DIR := test
BIN_DIR := bin
OBJ_DIR := $(BIN_DIR)/obj

TARGET := $(BIN_DIR)/kvstore
TESTCASE := $(BIN_DIR)/testcase
BENCHMARK_CLIENT := $(BIN_DIR)/benchmark_client

COMMON_SRCS := \
	$(SRC_DIR)/kvstore.c \
	$(SRC_DIR)/error.c \
	$(SRC_DIR)/engine.c \
	$(SRC_DIR)/protocol.c \
	$(SRC_DIR)/session.c \
	$(SRC_DIR)/dispatcher.c \
	$(SRC_DIR)/kvs_array.c \
	$(SRC_DIR)/kvs_rbtree.c \
	$(SRC_DIR)/kvs_hash.c \
	$(SRC_DIR)/wal.c \
	$(SRC_DIR)/snapshot.c \
	$(SRC_DIR)/kvs_skiptable.c \
	$(SRC_DIR)/memloop.c

COMMON_OBJS := $(patsubst $(SRC_DIR)/%.c,$(OBJ_DIR)/%.o,$(COMMON_SRCS))

CPPFLAGS += -I$(INC_DIR) -Wall -Wextra -O2
CFLAGS +=
LDFLAGS +=
LDLIBS +=

ifeq ($(BACKEND),reactor)
NETWORK_SRCS := $(SRC_DIR)/reactor.c
CPPFLAGS += -DNETWORK_SELECT=NETWORK_REACTOR
endif

ifeq ($(BACKEND),proactor)
NETWORK_SRCS := $(SRC_DIR)/proactor.c
CPPFLAGS += -DNETWORK_SELECT=NETWORK_PROACTOR
LDLIBS += -luring
endif

ifeq ($(BACKEND),ntyco)
NETWORK_SRCS := $(SRC_DIR)/ntyco.c
CPPFLAGS += -DNETWORK_SELECT=NETWORK_NTYCO -I./NtyCo/core/
LDFLAGS += -L./NtyCo/
LDLIBS += -lntyco -lpthread -ldl
NEEDS_NTYCO := 1
endif

ifeq ($(strip $(NETWORK_SRCS)),)
$(error Unsupported BACKEND '$(BACKEND)'. Use BACKEND=reactor, BACKEND=proactor, or BACKEND=ntyco)
endif

NETWORK_OBJS := $(patsubst $(SRC_DIR)/%.c,$(OBJ_DIR)/%.o,$(NETWORK_SRCS))
OBJS := $(COMMON_OBJS) $(NETWORK_OBJS)

.PHONY: all server testcase benchmark clean backend-info ntyco-lib dirs check-env

all: check-env backend-info server testcase benchmark

check-env:
ifeq ($(OS),Windows_NT)
	$(error Native Windows/MinGW build is unsupported. Please build this project in Linux or WSL2)
endif

dirs:
	mkdir -p $(BIN_DIR) $(OBJ_DIR)

server: $(if $(NEEDS_NTYCO),ntyco-lib) $(TARGET)

backend-info:
	@echo Building KVStore with backend: $(BACKEND)

ntyco-lib:
	$(MAKE) -C NtyCo

$(TARGET): $(OBJS) | dirs
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(TESTCASE): $(TEST_DIR)/testcase.c | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $<

testcase: $(TESTCASE)

$(BENCHMARK_CLIENT): $(TEST_DIR)/benchmark_client.c | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $<

benchmark: $(BENCHMARK_CLIENT)

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c | dirs
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(OBJ_DIR)
	rm -f $(TARGET) $(TESTCASE) $(BENCHMARK_CLIENT) $(TARGET).exe $(TESTCASE).exe $(BENCHMARK_CLIENT).exe

