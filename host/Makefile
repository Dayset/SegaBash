CC = gcc
CFLAGS = -std=c99 -Wall -Wextra -O2

test_physics: physics.c physics.h test_physics.c
	$(CC) $(CFLAGS) -o test_physics physics.c test_physics.c -lm

test: test_physics
	./test_physics

clean:
	rm -f test_physics

.PHONY: test clean
