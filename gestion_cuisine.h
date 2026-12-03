#ifndef GESTION_CUISINE_H
#define GESTION_CUISINE_H

#include "serveur.h"
#include <pthread.h>
#include <sys/types.h>

typedef struct {
    char nom[64];
    int quantite;
} Ingredient;

typedef struct {
    char *nom;
    Ingredient *ingredients;
    size_t nb_ingredients;
} Recette;

struct Cuisine {
    int vers_stock;
    int du_stock;
    int fd_arret;
    Recette *recettes;
    size_t nb_recettes;
    /* Protège à la fois le menu et chaque transaction complète avec le stock. */
    pthread_mutex_t mutex;
};

int lancer_cuisine(Cuisine *cuisine);
void *charger_recettes(void *argument);
ssize_t lire_chemin(Cuisine *cuisine, char *chemin, size_t capacite);
char *nettoyer(char *texte);
char *nom_du_fichier(const char *chemin);
bool recette_ajouter_ingredient(Recette *recette, char *nom, char *quantite);
bool cuisine_ajouter_recette(Cuisine *cuisine, Recette *recette);
void liberer_recette(Recette *recette);

/* Même protocole A/S/P/Q que gestion-stock. L'appelant détient le mutex. */
int parent_add_element(int write_fd, int read_fd, const char *element, int n_unite);
int parent_afficher_liste(int write_fd, int read_fd);
int parent_get_element(int write_fd, int read_fd, const char *ingredient, int quantite);
int parent_get_quantity(int write_fd, int read_fd, const char *ingredient);

#endif
