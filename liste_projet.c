#include "liste_projet.h"

#include <stdio.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>  // memcpy


bool liste_init(liste_t* liste, size_t taille_initiale) {
  if (taille_initiale == 0) taille_initiale = 10;
  if (taille_initiale > SIZE_MAX / 64 || taille_initiale > SIZE_MAX / sizeof(int)) return false;
  liste->taille_utilisee = 0;
  liste->element = (char*)malloc(taille_initiale * 64);
  liste->quantite = (int*)malloc(taille_initiale * sizeof(int));
  if (liste->quantite == NULL || liste->element == NULL) {
    free(liste->quantite);
    free(liste->element);
    liste->quantite = NULL;
    liste->element = NULL;
    liste->taille_allouee = 0;
    return false;
  }
  liste->taille_allouee = taille_initiale;
  return true;
}

bool liste_etendre(liste_t* liste) {
  if (liste->taille_utilisee < liste->taille_allouee) {
    return true;
  }

  if (liste->taille_allouee > SIZE_MAX / 128 ||
      liste->taille_allouee > SIZE_MAX / (2 * sizeof(int))) return false;
  // On alloue un nouvel espace mémoire deux fois plus grand
  int* new_quantite = (int*)malloc(2 * liste->taille_allouee * sizeof(int));
  char* new_element = (char*)malloc(2 * liste->taille_allouee * 64);

  if (new_quantite == NULL || new_element == NULL) { // test echec d'allocation des nouveaux
    free(new_quantite);
    free(new_element);
    return false;
  }

  // On met à jour la structure liste, on recopie les anciennes données dans les nouvelles
    memcpy(new_quantite, liste->quantite, liste->taille_allouee * sizeof(int));
    memcpy(new_element, liste->element, liste->taille_allouee * 64);

  // libération des pointeurs vers les anciennes adresses
  free(liste->quantite);
  free(liste->element);

  // assignation des pointeurs vers les nouvelles adresses
  liste->element = new_element;
  liste->quantite = new_quantite;
  liste->taille_allouee *= 2;


  return true;
}

int liste_ajouter(liste_t* liste, const char *new_ingredient, int unite) {  // ← const char*
  if (unite <= 0 || unite > INT_MAX / LOT_STOCK ||
      strlen(new_ingredient) == 0 || strlen(new_ingredient) >= 64 ||
      get_quantity(liste, new_ingredient) > INT_MAX - LOT_STOCK * unite) return -1;
  if (liste->taille_utilisee >= liste->taille_allouee) {
    if (!liste_etendre(liste)) {
      return -1 ;
    }
  }
  if ( get_element(liste,  new_ingredient , 0) == 0){
    // Copier la chaîne entière dans le buffer
    strncpy(liste->element + liste->taille_utilisee * 64, new_ingredient, 63);
    liste->element[liste->taille_utilisee * 64 + 63] = '\0';  // Null-terminate

    liste->quantite[liste->taille_utilisee] = LOT_STOCK * unite;
    ++liste->taille_utilisee;
    return 0;
  }
  else{
    for( size_t i = 0 ; i < liste->taille_utilisee ; i++){
        const char *nom = liste->element + i * 64;
        if (strcmp(nom , new_ingredient ) == 0 ) {
            liste->quantite[i]+= LOT_STOCK *unite ;

        }
    }
    return 0 ;


  }
}

int liste_afficher(liste_t*liste){
  for (size_t i = 0 ; i < liste->taille_utilisee ; i++){
    const char *nom = liste->element + i * 64;
    printf("%s %d\n" , nom , liste->quantite[i]) ;
  }
  return 0 ;
}

int get_quantity(liste_t*liste, const char *ingredient){
  for( size_t i = 0 ; i < liste->taille_utilisee ; i++){
    const char *nom = liste->element + i * 64;
    if (strcmp(nom , ingredient ) == 0 ) {
      return liste->quantite[i] ;

    }
  }
  return 0 ;
}

int get_element(liste_t*liste, const char *ingredient , int quantite_demandee) {
  if (quantite_demandee < 0) return -1;
  for( size_t i = 0 ; i < liste->taille_utilisee ; i++){
    const char *nom = liste->element + i * 64;
    if (strcmp(nom , ingredient ) == 0 ) {
      if ( quantite_demandee > 0 && liste->quantite[i] < quantite_demandee ){  // ← Add check
        printf("la quantite presente n'est pas suffisante\n") ;
        return -1 ;
      }
      else if (quantite_demandee > 0) {
        liste->quantite[i] -= quantite_demandee ;
      }
      return 1;  // Trouvé
    }
  }
  if (quantite_demandee > 0) {  // ← Only print if searching
    printf("%s n'est pas disponible\n" , ingredient) ;
  }
  return 0 ;  // Pas trouvé
}
