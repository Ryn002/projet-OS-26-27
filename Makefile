CC = gcc
CFLAGS = -std=c11 -Wall -Wextra
SOURCES = cuisine.c liste_projet.c

cuisine: $(SOURCES) liste_projet.h Makefile
	$(CC) $(CFLAGS) -o $@ $(SOURCES)
