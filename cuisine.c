#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/wait.h>
#include <stdlib.h>




int main(void)
{
    
    char *chemin = NULL;
    size_t capacite = 0;

    printf("la cuisine prend les recettes");

    ssize_t longueur ;

    while ((longueur = getline(&chemin, &capacite, stdin)) != -1){ // le processus cuisine prend le chemin du fichier de chaque recette

        if (longueur > 0 && chemin[longueur - 1] == '\n') {
            chemin[longueur - 1] = '\0';
        }

        //fprintf(stderr, "Chemin reçu %s\n", chemin); // bien afficher aue la cuisine a reçu le chemin 
        FILE *recette = fopen(chemin, "r"); // la cuisine ouvre le fichier à travers son chemin
        if (recette == NULL) {
            perror("recette");
            continue ;
        }

        char *ingredient = NULL ;
        size_t capacite_ing = 0 ;

        ssize_t longueur_ing ;
        int count_csv = 0 ;
        while ((longueur_ing = getline(&ingredient, &capacite_ing, recette)) != -1){ // la cuisine prend le titre et chaque ingrédient de la recette
            
            if (count_csv == 0) {
                ingredient[longueur_ing-1] = '\0';
                printf ("%s",ingredient) ;
            } 
            else {
                for (int i = 0 ; i < longueur_ing ; ++i){
                    if ( ingredient[i] == ';') {
                        ingredient[i] = '\0';  
                        break ;
                    } 
                    
                }
                printf("%s",ingredient) ;
            } ;
            

            count_csv++ ;

            
         

                       
        } 
        free(ingredient);
        fclose(recette) ;
        printf("\n\n") ;
        fflush(stdout);

        
    }  
    free(chemin) ;
    
    
    return EXIT_SUCCESS;
}

bool liste_init(liste_t* liste, size_t taille_initiale) {
  liste->element = (char*)malloc(taille_initiale * sizeof(char));
  liste->quantite = (int*)malloc(taille_initiale * sizeof(int));
  if (liste->quantite == NULL) {
    liste->taile_allouee = 0;
    return false;
  }
  liste->taile_allouee = taille_initiale;
  return true;
}


