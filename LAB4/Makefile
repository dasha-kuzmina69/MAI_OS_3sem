CC = gcc
CFLAGS = -Wall -Wextra -O2 -fPIC

all: libimpl1.so libimpl2.so prog1 prog2

libimpl1.so: impl1.c contracts.h
	$(CC) $(CFLAGS) -shared -o $@ impl1.c -lm

libimpl2.so: impl2.c contracts.h
	$(CC) $(CFLAGS) -shared -o $@ impl2.c -lm

prog1: prog1.c contracts.h libimpl1.so
	$(CC) -Wall -Wextra -O2 -Wl,-rpath,'$$ORIGIN' -o $@ prog1.c -L. -limpl1 -lm

prog2: prog2.c contracts.h
	$(CC) -Wall -Wextra -O2 -o $@ prog2.c -ldl

clean:
	rm -f *.so prog1 prog2
