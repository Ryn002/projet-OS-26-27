// "header guards", cela sert a prévenir des problèmes d'includes multiples du même fichier
#ifndef _LISTE_DYNAMIQUE_H
#define _LISTE_DYNAMIQUE_H

#include <stdbool.h>
#include <stdlib.h>

#define LOT_STOCK 100

typedef struct {
  char* element ;  
  int* quantite;
  size_t taille_utilisee;
  size_t taille_allouee;
} liste_t;

/**
 * Initialise la liste dont le pointeur est donné en paramètre à la taille donnée.
 * @returns: true si tout s'est bien déroulé.
 **/
bool liste_init(liste_t* liste, size_t taille_initiale);


bool liste_etendre(liste_t* liste) ;


/**
 * Ajoute un entier à la fin de la liste.
 **/

int liste_ajouter(liste_t* liste, const char *new_ingredient, int unite) ;

/**
 * Fonction utilitaire qui affiche le contenu de la liste.
 **/
int liste_afficher(liste_t* liste);

int get_quantity(liste_t*liste, const char *ingredient) ;


int get_element(liste_t*liste, const char *ingredient , int quantite_demandee) ;

#endif  // _LISTE_DYNAMIQUE_H
