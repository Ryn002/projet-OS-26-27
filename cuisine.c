#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/wait.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include "liste_projet.h"





#define READ 0
#define WRITE 1

liste_t ma_liste ;
void parent_add_element(int write_fd, int read_fd, char *element, int n_unite);
void child_add_element(int read_fd, int write_fd);


int main(void){

    int fd_pere_fils[2], fd_fils_pere[2];  // Stocker deux bouts de pipe
    pipe(fd_pere_fils) ;
    pipe(fd_fils_pere) ;

    pid_t pid = fork();

    if (pid < 0){
        perror("le fork a échoué !");
        return -1 ;
    }
    else if(pid > 0) {
        close(fd_pere_fils[0]) ;
        close(fd_fils_pere[1]) ;
        
        char *chemin = NULL;
        size_t capacite = 0;

        printf("la cuisine prend les recettes\n");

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
                else{
                    char element[64] = {0};      // String avant le ';'
                    int n_unite = 0;             // Int après le ';'

                    sscanf(ingredient, "%63[^;];%d", element, &n_unite);

                    printf("Element: %s", element);      // Ex: "tomate"
                    printf("Numero unite: %d\n", n_unite); // Ex: 300

                    parent_add_element(fd_pere_fils[1], fd_fils_pere[0],element, n_unite) ;
                   
                } 

                count_csv++ ; 

                        
            } 
            free(ingredient);
            fclose(recette) ;
            printf("\n\n") ;
            fflush(stdout);

            
        }  
        free(chemin) ;
        close(fd_pere_fils[1]);
        waitpid(pid, NULL, 0 ) ;
    }
    else{
        
        liste_init(&ma_liste, 10);
        close(fd_pere_fils[1]) ;
        close(fd_fils_pere[0]) ;
        child_add_element(fd_pere_fils[0], fd_fils_pere[1]) ;

    }
    
    
    
    return EXIT_SUCCESS;
}


void parent_add_element(int write_fd, int read_fd, char *element, int n_unite) {

    write(write_fd, element, 64); // envoyer l'ingredient

    // 2. La quantité
    write(write_fd, &n_unite, sizeof(int));
    
    printf("l'ingredient et son unite sont envoyés par la cuisine\n") ;
                    
                        
    // Lire la réponse
    int res;
    read(read_fd, &res, sizeof(int));
    
    if (res == 0) {  
        printf("Ingrédient %s ajouté avec succès!\n", element);
    } else {
    printf("Erreur lors de l'ajout de %s\n", element);
    }
}

void child_add_element(int read_fd, int write_fd) {
    char element[64];
    int n_unite;
    
    while (read(read_fd, element, 64) > 0) {  //  Boucle !
        read(read_fd, &n_unite, sizeof(int));
        
        int s = liste_ajouter(&ma_liste, element, n_unite);
        write(write_fd, &s, sizeof(int));  // Envoyer la réponse
    }
    close(write_fd); 
}