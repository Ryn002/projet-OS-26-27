#ifndef SERVEUR_H
#define SERVEUR_H

#include <stdbool.h>

typedef struct Cuisine Cuisine;

typedef enum {
    COMMANDE_OK,
    COMMANDE_EPUISEE,
    COMMANDE_INVALIDE
} ResultatCommande;

/* le serveur libère le texte du menu après envoi */
char *cuisine_menu(Cuisine *cuisine);
ResultatCommande cuisine_commander(Cuisine *cuisine, int id, int quantite);
bool cuisine_traiter_signaux(Cuisine *cuisine, int fd_signaux);

int lancer_serveur(Cuisine *cuisine, int fd_signaux);

#endif
