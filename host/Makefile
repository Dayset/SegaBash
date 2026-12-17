CC = gcc
CFLAGS = -std=c99 -Wall -Wextra -O2 -I../src

# Physics core is shared with the ROM: single source in ../src.
test_physics: ../src/physics.c ../src/physics.h test_physics.c
	$(CC) $(CFLAGS) -o test_physics ../src/physics.c test_physics.c -lm

test: test_physics
	./test_physics

clean:
	rm -f test_physics

.PHONY: test clean
