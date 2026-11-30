CC = gcc
CFLAGS = -std=c11 -Wall -Wextra
SOURCES = cuisine.c liste_projet.c serveur.c

cuisine: $(SOURCES) liste_projet.h serveur.h Makefile
	$(CC) $(CFLAGS) -pthread -o $@ $(SOURCES)

commande: commande.c Makefile
	$(CC) $(CFLAGS) -o $@ commande.c
