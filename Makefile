CC      = gcc
CFLAGS  = -g -Wall -Wextra -Werror -pedantic -Isrc
LDFLAGS = -lpthread -lm

SRC_DIR = src
OBJ_DIR = obj
BIN_DIR = bin

TARGETS = $(BIN_DIR)/sender \
          $(BIN_DIR)/receiver \
          $(BIN_DIR)/sender_newreno \
          $(BIN_DIR)/medium \
          $(BIN_DIR)/cubic

.PHONY: all clean

all: $(TARGETS)

$(BIN_DIR) $(OBJ_DIR):
	@mkdir -p $@

# Compilation des fichiers objets.
$(OBJ_DIR)/sender.o: $(SRC_DIR)/sender.c $(SRC_DIR)/segment.h $(SRC_DIR)/crc.h | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/receiver.o: $(SRC_DIR)/receiver.c $(SRC_DIR)/segment.h $(SRC_DIR)/crc.h | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/sender_newreno.o: $(SRC_DIR)/sender_newreno.c $(SRC_DIR)/segment.h $(SRC_DIR)/crc.h | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/medium.o: $(SRC_DIR)/medium.c $(SRC_DIR)/segment.h | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/cubic.o: $(SRC_DIR)/cubic.c $(SRC_DIR)/segment.h $(SRC_DIR)/crc.h | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/crc.o: $(SRC_DIR)/crc.c $(SRC_DIR)/crc.h | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

# Édition des liens des exécutables.
$(BIN_DIR)/sender: $(OBJ_DIR)/sender.o $(OBJ_DIR)/crc.o | $(BIN_DIR)
	$(CC) -o $@ $^ $(LDFLAGS)

$(BIN_DIR)/receiver: $(OBJ_DIR)/receiver.o $(OBJ_DIR)/crc.o | $(BIN_DIR)
	$(CC) -o $@ $^ $(LDFLAGS)

$(BIN_DIR)/sender_newreno: $(OBJ_DIR)/sender_newreno.o $(OBJ_DIR)/crc.o | $(BIN_DIR)
	$(CC) -o $@ $^ $(LDFLAGS)

$(BIN_DIR)/medium: $(OBJ_DIR)/medium.o | $(BIN_DIR)
	$(CC) -o $@ $^ $(LDFLAGS)

$(BIN_DIR)/cubic: $(OBJ_DIR)/cubic.o $(OBJ_DIR)/crc.o | $(BIN_DIR)
	$(CC) -o $@ $^ $(LDFLAGS)

clean:
	rm -rf $(OBJ_DIR) $(BIN_DIR)
