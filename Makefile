CC      := gcc
CFLAGS  := -std=gnu11 -Wall -Wextra -O2 -Icommon
BINDIR  := build
HOST    ?= 127.0.0.1
PORT    ?= 7000

COMMON_SRCS := $(wildcard common/*.c)
# 서버는 복싱 판정에 client/boxing의 심판(boxing_ref)과 박 시계(beat)를 그대로 쓴다 (화면·소리 코드는 넣지 않는다)
SERVER_SRCS := $(wildcard server/*.c) client/boxing/boxing_ref.c client/boxing/beat.c $(COMMON_SRCS)
BOXING_INC  := -Iclient/boxing -Iclient/render
CLIENT_SRCS := $(wildcard client/*.c client/render/*.c client/boxing/*.c) $(COMMON_SRCS)

SERVER_LIBS := -lpthread
CLIENT_LIBS := -lncursesw -lpthread -lasound

TARGETS :=
ifneq ($(wildcard server/*.c),)
TARGETS += $(BINDIR)/chessboxing-server
endif
# client/net_client.c에는 main이 없으므로 client/main.c가 있을 때만 클라이언트를 빌드한다
ifneq ($(wildcard client/main.c),)
TARGETS += $(BINDIR)/chessboxing
endif

.PHONY: all clean run-server run-client
.DEFAULT_GOAL := all

all: $(TARGETS)
ifeq ($(TARGETS),)
	@echo "No sources yet."
endif

$(BINDIR)/chessboxing-server: $(SERVER_SRCS)
	@mkdir -p $(BINDIR)
	$(CC) $(CFLAGS) $(BOXING_INC) -o $@ $^ $(SERVER_LIBS)

$(BINDIR)/chessboxing: $(CLIENT_SRCS)
	@mkdir -p $(BINDIR)
	$(CC) $(CFLAGS) $(BOXING_INC) -o $@ $^ $(CLIENT_LIBS)

run-server: $(BINDIR)/chessboxing-server
	./$(BINDIR)/chessboxing-server $(PORT)

run-client: $(BINDIR)/chessboxing
	./$(BINDIR)/chessboxing $(HOST) $(PORT)

clean:
	rm -rf $(BINDIR)
