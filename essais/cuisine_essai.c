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

void parent_afficher_liste(int write_fd, int read_fd, char *chemin);
void child_afficher_liste(int write_fd);

void parent_get_element(int write_fd, int read_fd, char *ingredient_demande , int quantite_demandee ) ;
void child_get_element( int read_fd , int write_fd) ;

void parent_get_quantity(int write_fd, int read_fd, char *ingredient_demande_q ) ;
void child_get_quantity( int read_fd , int write_fd) ;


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

        printf("la cuisine prend les recettes\n\n");

        ssize_t longueur ;

        while ((longueur = getline(&chemin, &capacite, stdin)) != -1){ // le processus cuisine prend le chemin du fichier de chaque recette

            if (longueur > 0 && chemin[longueur - 1] == '\n') {
                chemin[longueur - 1] = '\0';
            }

            //fprintf(stderr, "Chemin reçu %s\n", chemin); // bien afficher aue la cuisine a reçu le chemin 

            if (strcmp(chemin, "affiche le stock") == 0) {
                parent_afficher_liste(fd_pere_fils[1], fd_fils_pere[0], chemin);
                continue;
            }

            const char prefixe[] = "prend l'ingrédient ";
            if (strncmp(chemin, prefixe, sizeof prefixe - 1) == 0) {
                char ingredient_demande[64] = {0};
                int quantite_demandee;

                if (sscanf(chemin + sizeof prefixe - 1, " %63[^;];%d",
                    ingredient_demande, &quantite_demandee) == 2 &&
                    quantite_demandee > 0) {
                    parent_get_element(fd_pere_fils[1], fd_fils_pere[0], ingredient_demande, quantite_demandee);
                }
                continue ;
            }

            const char prefixe_q[] = "quantité de " ;
            if (strncmp(chemin, prefixe_q, sizeof prefixe_q - 1) == 0) {

                char ingredient_demande_q[64] = {0};

                if (sscanf(chemin, "quantité de %63[^\r\n]", ingredient_demande_q) == 1) {
                    printf("%s\n", ingredient_demande_q);
                    parent_get_quantity(fd_pere_fils[1], fd_fils_pere[0], ingredient_demande_q ) ;
    
                }

                continue;
            }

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
                // Supprimer le '\n' d'abord
                if (longueur_ing > 0 && ingredient[longueur_ing - 1] == '\n') {
                    ingredient[longueur_ing - 2] = '\0';
                    ingredient[longueur_ing - 1] = '\0';
                }
                
                // Vérifier si la ligne n'est pas vide
                if (strlen(ingredient) > 0) {
                    if (count_csv == 0) {
                        printf("%s\n", ingredient);
                    }  
                    else {
                        char element[64] = {0};      // String avant le ';'
                        int n_unite = 0;             // Int après le ';'
                        
                        sscanf(ingredient, "%63[^;];%d", element, &n_unite);

                        printf("Element: %s", element);      // Ex: "tomate"
                        printf("Numero unite: %d\n", n_unite); // Ex: 300

                        parent_add_element(fd_pere_fils[1], fd_fils_pere[0], element, n_unite);
                    } 
                    count_csv++;
                }
                

                        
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

        char commande;
        ssize_t lus;
       

        while ((lus = read(fd_pere_fils[0], &commande, 1)) == 1) {
            if (commande == 'A') {
                child_add_element(fd_pere_fils[0], fd_fils_pere[1]);
            } else if (commande == 'S') {
                child_afficher_liste(fd_fils_pere[1]);
            }else if (commande == 'P') {
                child_get_element(fd_pere_fils[0] ,fd_fils_pere[1]);
            }else if (commande == 'Q') {
                child_get_quantity(fd_pere_fils[0] ,fd_fils_pere[1]);
            } else   {
                continue ;
            }   
        }
        close(fd_fils_pere[1]);
        
    }

            
    
    
    return EXIT_SUCCESS;
}

void parent_get_quantity(int write_fd, int read_fd, char *ingredient_demande_q ){
    write(write_fd, "Q", 1) ;

    write(write_fd, ingredient_demande_q, 64); // envoyer l'ingredient

    
    printf("la cuisine demande la quantité de l'ingredient\n") ;
                    
                        
    // Lire la réponse
    int res;
    read(read_fd, &res, sizeof(int));
    
    
    printf("quantité de %s est %d\n", ingredient_demande_q, res);
    
   
    
    
   
}

void child_get_quantity( int read_fd , int write_fd) {
    char ingredient_demande_q[64];
    
    
    (read(read_fd, ingredient_demande_q, 64) > 0) ;
        
    
        
    int s = get_quantity(&ma_liste, ingredient_demande_q );
    write(write_fd, &s, sizeof(int));  // Envoyer la réponse
     
    
   
}



void parent_get_element(int write_fd, int read_fd, char *ingredient_demande , int quantite_demandee ){
    
    write(write_fd, "P", 1) ;

    write(write_fd, ingredient_demande, 64); // envoyer l'ingredient

    // 2. La quantité
    write(write_fd, &quantite_demandee, sizeof(int));
    
    printf("la cuisine demande de prendre l'ingredient\n") ;
                    
                        
    // Lire la réponse
    int res;
    read(read_fd, &res, sizeof(int));
    
    if (res == 1) {  
        printf("%d unités de %s prises avec succès!\n", quantite_demandee, ingredient_demande);
    }
     /*else  {
        printf("Erreur lors de la prise %s\n", ingredient_demande);
    }   */
}


void child_get_element( int read_fd , int write_fd) {
    char ingredient_demande[64];
    int quantite_demandee;
    
    (read(read_fd, ingredient_demande, 64) > 0) ;
        
    read(read_fd, &quantite_demandee, sizeof(int));
        
    int s = get_element(&ma_liste, ingredient_demande, quantite_demandee);
    write(write_fd, &s, sizeof(int));  // Envoyer la réponse
     
    
   
}




void parent_add_element(int write_fd, int read_fd, char *element, int n_unite) {

    write(write_fd, "A", 1) ;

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
    
    (read(read_fd, element, 64) > 0) ;
        
    read(read_fd, &n_unite, sizeof(int));
        
    int s = liste_ajouter(&ma_liste, element, n_unite);
    write(write_fd, &s, sizeof(int));  // Envoyer la réponse
     
    
}

void parent_afficher_liste(int write_fd, int read_fd, char *chemin){
    
    // Vérifier si c'est une commande spéciale
    write(write_fd, "S", 1);
    printf("La cuisine demande d'afficher le stock\n");
    fflush(stdout) ;
    
    int res;
    read(read_fd, &res, sizeof(int));
    if (res == 0) {
        printf("Liste affichée avec succès\n");
    }


}


void child_afficher_liste( int write_fd) {

    // Affichage demandé
    printf("\n=== STOCK ===\n");
    int res =  liste_afficher(&ma_liste);
    printf("===============\n");
    
    write(write_fd, &res, sizeof(int));
}


