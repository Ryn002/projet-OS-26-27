CC = gcc
CFLAGS = -std=c11 -Wall -Wextra
SOURCES = cuisine.c liste_projet.c gestion_cuisine.c serveur.c communication.c
HEADERS = liste_projet.h gestion_cuisine.h serveur.h communication.h

.PHONY: all clean test
all: cuisine commande

cuisine: $(SOURCES) $(HEADERS) Makefile
	$(CC) $(CFLAGS) -pthread -o $@ $(SOURCES)

commande: commande.c Makefile
	$(CC) $(CFLAGS) -o $@ commande.c

test:
	python3 tests/test_projet.py

clean:
	rm -f cuisine commande
