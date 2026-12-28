CC = gcc
CFLAGS = -std=c99 -Wall -Wextra -O2 -I../src

# Baseline point solver for comparison.
test_physics: ../src/physics.c ../src/physics.h ../src/attract.h test_physics.c
	$(CC) $(CFLAGS) -o test_physics ../src/physics.c test_physics.c -lm

# Toribash replay runner: host-only research tool, see
# docs/toribash-alignment.md.
rpl_run: ../src/physics.c ../src/physics.h rpl_run.c
	$(CC) $(CFLAGS) -o rpl_run ../src/physics.c rpl_run.c -lm

test_fixed: ../src/physics.c ../src/physics.h test_fixed.c
	$(CC) $(CFLAGS) -o $@ ../src/physics.c test_fixed.c -lm

test_sequence: ../src/modes.h ../src/physics.c ../src/physics.h ../src/sequence.h ../src/replay.h test_sequence.c
	$(CC) $(CFLAGS) -o $@ ../src/physics.c test_sequence.c -lm

bake_attract: ../src/physics.c ../src/physics.h ../src/boxes.c ../src/boxes.h bake_attract.c
	$(CC) $(CFLAGS) -o $@ ../src/physics.c ../src/boxes.c bake_attract.c -lm

bake_film: ../src/physics.c ../src/physics.h ../src/boxes.c ../src/boxes.h ../src/target.h bake_film.c
	$(CC) $(CFLAGS) -o $@ ../src/physics.c ../src/boxes.c bake_film.c -lm

test_boxes: ../src/chord.h ../src/preview.h ../src/camera.h ../src/modes.h ../src/target.h ../src/sequence.h ../src/replay.h ../src/resim.h ../src/physics.c ../src/physics.h ../src/boxes.c ../src/boxes.h ../src/attract.h test_boxes.c
	$(CC) $(CFLAGS) -o $@ ../src/physics.c ../src/boxes.c test_boxes.c -lm

test_collide: ../src/collide.h ../src/modes.h ../src/target.h ../src/physics.c ../src/physics.h ../src/boxes.c ../src/boxes.h test_collide.c
	$(CC) $(CFLAGS) -o $@ ../src/physics.c ../src/boxes.c test_collide.c -lm

test_tables: ../src/boxes.c ../src/boxes.h ../src/rom_tables.h test_tables.c
	$(CC) $(CFLAGS) -DSB_TABLE_CHECK -o $@ ../src/physics.c ../src/boxes.c test_tables.c -lm

test_duel: ../src/duel.h ../src/bot_moves.h ../src/physics.c ../src/physics.h ../src/boxes.c ../src/boxes.h test_duel.c
	$(CC) $(CFLAGS) -o $@ ../src/physics.c ../src/boxes.c test_duel.c -lm

test: test_physics test_fixed test_sequence test_boxes test_collide test_tables test_duel
	./test_duel
	./test_tables
	./test_collide
	./test_boxes
	./test_sequence
	./test_fixed
	./test_physics

samples: rpl_run
	./rpl_run samples/decap-fragment.rpl
	./rpl_run samples/shovel.rpl
	./rpl_run samples/noobclap.rpl
	./rpl_run samples/basic-kick.rpl
	./rpl_run samples/suplex-opener.rpl

# Always rebuild so a previous optimized binary cannot bypass UBSan.
sanitize:
	$(MAKE) -B CFLAGS="$(CFLAGS) -g -DSB_CHECK_DIVS -fsanitize=undefined -fno-sanitize-recover=all" test samples

clean:
	rm -f test_physics test_fixed test_sequence test_boxes test_collide test_tables bake_attract rpl_run

.PHONY: test samples sanitize clean
